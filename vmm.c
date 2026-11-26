#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define ADDRESS_MASK       0xFFFF
#define OFFSET_BITS        8
#define OFFSET_MASK        0xFF
#define PAGE_MASK          0xFF

#define PAGE_SIZE          256
#define NUM_PAGES          256
#define FRAME_SIZE         PAGE_SIZE
#define NUM_FRAMES         256
#define SMALL_NUM_FRAMES   128
#define TLB_SIZE           16
#define BACKING_STORE_SIZE (NUM_PAGES * PAGE_SIZE)

#define BACKING_STORE_FILE "BACKING_STORE.bin"
#define LINE_BUFFER_SIZE   64
#define EMPTY              (-1)

typedef enum { POLICY_FIFO, POLICY_LRU } Policy;

#define DEFAULT_TLB_POLICY   POLICY_FIFO
#define DEFAULT_PAGE_POLICY  POLICY_FIFO
#define DEFAULT_NUM_FRAMES   NUM_FRAMES

static int page_table[NUM_PAGES];
static signed char physical_memory[NUM_FRAMES][FRAME_SIZE];

static int           frame_to_page[NUM_FRAMES];
static unsigned long frame_last_used[NUM_FRAMES];

typedef struct {
    int           page;
    int           frame;
    unsigned long last_used;
} TLBEntry;

static TLBEntry tlb[TLB_SIZE];
static int tlb_used = 0;
static int tlb_fifo_next = 0;

static int num_frames      = DEFAULT_NUM_FRAMES;
static int next_free_frame = 0;
static int frame_fifo_next = 0;

static Policy tlb_policy  = DEFAULT_TLB_POLICY;
static Policy page_policy = DEFAULT_PAGE_POLICY;

static unsigned long clock_tick = 0;

static int total_addresses = 0;
static int page_faults     = 0;
static int tlb_hits        = 0;

static const char *policy_name(Policy p)
{
    return (p == POLICY_FIFO) ? "FIFO" : "LRU";
}

static void print_usage(const char *prog)
{
    fprintf(stderr,
            "Usage: %s <address file> [--tlb=fifo|lru] [--frames=256|128] "
            "[--replace=fifo|lru]\n"
            "  --tlb=...      TLB replacement policy       (default: FIFO)\n"
            "  --frames=...   number of physical frames    (default: 256)\n"
            "  --replace=...  page replacement policy      (default: FIFO,\n"
            "                 only used when frames=128)\n",
            prog);
}

static void init_tables(void)
{
    for (int p = 0; p < NUM_PAGES; p++)
        page_table[p] = EMPTY;
    for (int f = 0; f < NUM_FRAMES; f++) {
        frame_to_page[f]   = EMPTY;
        frame_last_used[f] = 0;
    }
    for (int i = 0; i < TLB_SIZE; i++) {
        tlb[i].page      = EMPTY;
        tlb[i].frame     = EMPTY;
        tlb[i].last_used = 0;
    }
}

static int tlb_lookup(int page)
{
    for (int i = 0; i < tlb_used; i++) {
        if (tlb[i].page == page) {
            tlb[i].last_used = clock_tick;
            return tlb[i].frame;
        }
    }
    return EMPTY;
}

static void tlb_insert(int page, int frame)
{
    int slot = EMPTY;

    for (int i = 0; i < tlb_used; i++) {
        if (tlb[i].page == EMPTY) {
            slot = i;
            break;
        }
    }

    if (slot == EMPTY && tlb_used < TLB_SIZE)
        slot = tlb_used++;

    if (slot == EMPTY) {
        if (tlb_policy == POLICY_FIFO) {
            slot = tlb_fifo_next;
            tlb_fifo_next = (tlb_fifo_next + 1) % TLB_SIZE;
        } else {
            slot = 0;
            for (int i = 1; i < TLB_SIZE; i++)
                if (tlb[i].last_used < tlb[slot].last_used)
                    slot = i;
        }
    }

    tlb[slot].page      = page;
    tlb[slot].frame     = frame;
    tlb[slot].last_used = clock_tick;
}

static void tlb_invalidate(int page)
{
    for (int i = 0; i < tlb_used; i++)
        if (tlb[i].page == page)
            tlb[i].page = EMPTY;
}

static int select_frame(void)
{
    if (next_free_frame < num_frames)
        return next_free_frame++;

    int victim;
    if (page_policy == POLICY_FIFO) {
        victim = frame_fifo_next;
        frame_fifo_next = (frame_fifo_next + 1) % num_frames;
    } else {
        victim = 0;
        for (int f = 1; f < num_frames; f++)
            if (frame_last_used[f] < frame_last_used[victim])
                victim = f;
    }

    int old_page = frame_to_page[victim];
    if (old_page != EMPTY) {
        page_table[old_page] = EMPTY;
        tlb_invalidate(old_page);
    }
    return victim;
}

static int load_page(FILE *backing_store, int page, int frame)
{
    if (fseek(backing_store, (long)page * PAGE_SIZE, SEEK_SET) != 0) {
        perror("fseek on " BACKING_STORE_FILE);
        return -1;
    }
    if (fread(physical_memory[frame], sizeof(signed char), PAGE_SIZE,
              backing_store) != PAGE_SIZE) {
        fprintf(stderr, "Error: could not read page %d from %s\n",
                page, BACKING_STORE_FILE);
        return -1;
    }
    page_table[page]     = frame;
    frame_to_page[frame] = page;
    return 0;
}

static int translate(FILE *backing_store, int logical,
                     int *physical, signed char *value)
{
    int page   = (logical >> OFFSET_BITS) & PAGE_MASK;
    int offset = logical & OFFSET_MASK;

    clock_tick++;

    int frame = tlb_lookup(page);
    if (frame != EMPTY) {
        tlb_hits++;
    } else {
        frame = page_table[page];
        if (frame == EMPTY) {
            page_faults++;
            frame = select_frame();
            if (load_page(backing_store, page, frame) != 0)
                return -1;
        }
        tlb_insert(page, frame);
    }

    frame_last_used[frame] = clock_tick;

    *physical = frame * FRAME_SIZE + offset;
    *value    = physical_memory[frame][offset];
    return 0;
}

static const char *parse_args(int argc, char *argv[])
{
    const char *infile = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if      (strcmp(a, "--tlb=fifo") == 0)     tlb_policy  = POLICY_FIFO;
        else if (strcmp(a, "--tlb=lru") == 0)      tlb_policy  = POLICY_LRU;
        else if (strcmp(a, "--frames=256") == 0)   num_frames  = NUM_FRAMES;
        else if (strcmp(a, "--frames=128") == 0)   num_frames  = SMALL_NUM_FRAMES;
        else if (strcmp(a, "--replace=fifo") == 0) page_policy = POLICY_FIFO;
        else if (strcmp(a, "--replace=lru") == 0)  page_policy = POLICY_LRU;
        else if (a[0] == '-') {
            fprintf(stderr, "Error: unknown option '%s'\n", a);
            return NULL;
        } else if (infile == NULL) {
            infile = a;
        } else {
            fprintf(stderr, "Error: more than one address file given\n");
            return NULL;
        }
    }
    if (infile == NULL)
        fprintf(stderr, "Error: no address file given\n");
    return infile;
}

static FILE *open_backing_store(void)
{
    FILE *bs = fopen(BACKING_STORE_FILE, "rb");
    if (bs == NULL) {
        perror("Error opening " BACKING_STORE_FILE);
        return NULL;
    }
    if (fseek(bs, 0, SEEK_END) != 0) {
        perror("fseek on " BACKING_STORE_FILE);
        fclose(bs);
        return NULL;
    }
    long size = ftell(bs);
    if (size != BACKING_STORE_SIZE) {
        fprintf(stderr, "Error: %s is %ld bytes, expected %d\n",
                BACKING_STORE_FILE, size, BACKING_STORE_SIZE);
        fclose(bs);
        return NULL;
    }
    return bs;
}

int main(int argc, char *argv[])
{
    const char *infile = parse_args(argc, argv);
    if (infile == NULL) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    FILE *addresses = fopen(infile, "r");
    if (addresses == NULL) {
        fprintf(stderr, "Error opening %s: %s\n", infile, strerror(errno));
        return EXIT_FAILURE;
    }

    FILE *backing_store = open_backing_store();
    if (backing_store == NULL) {
        fclose(addresses);
        return EXIT_FAILURE;
    }

    init_tables();

    char line[LINE_BUFFER_SIZE];
    int line_no = 0;
    int status  = EXIT_SUCCESS;

    while (fgets(line, sizeof line, addresses) != NULL) {
        line_no++;

        char *end;
        errno = 0;
        long raw = strtol(line, &end, 10);
        if (end == line) {
            if (strspn(line, " \t\r\n") == strlen(line))
                continue;
            fprintf(stderr, "Error: line %d of %s is not a number: %s",
                    line_no, infile, line);
            status = EXIT_FAILURE;
            break;
        }
        if (errno == ERANGE) {
            fprintf(stderr, "Error: line %d of %s is out of range\n",
                    line_no, infile);
            status = EXIT_FAILURE;
            break;
        }

        int logical = (int)((unsigned long)raw & ADDRESS_MASK);

        int physical;
        signed char value;
        if (translate(backing_store, logical, &physical, &value) != 0) {
            status = EXIT_FAILURE;
            break;
        }
        total_addresses++;

        printf("Virtual address: %d Physical address: %d Value: %d\n",
               logical, physical, value);
    }

    if (status == EXIT_SUCCESS && ferror(addresses)) {
        fprintf(stderr, "Error reading %s\n", infile);
        status = EXIT_FAILURE;
    }

    if (status == EXIT_SUCCESS) {
        double fault_rate = total_addresses ? (double)page_faults / total_addresses : 0.0;
        double hit_rate   = total_addresses ? (double)tlb_hits    / total_addresses : 0.0;

        printf("Configuration: %d frames, page replacement = %s, TLB replacement = %s\n",
               num_frames, policy_name(page_policy), policy_name(tlb_policy));
        printf("Number of Translated Addresses = %d\n", total_addresses);
        printf("Page Faults = %d\n", page_faults);
        printf("Page Fault Rate = %.3f\n", fault_rate);
        printf("TLB Hits = %d\n", tlb_hits);
        printf("TLB Hit Rate = %.3f\n", hit_rate);
    }

    fclose(addresses);
    fclose(backing_store);
    return status;
}
