# Virtual Memory Manager

An Operating Systems assignment based on the programming project **"Designing a Virtual Memory Manager"** from Silberschatz, Galvin & Gagne, *Operating System Concepts*.

The program simulates what the CPU's MMU and the operating system do on every memory access. It reads logical addresses from a file and translates each one to a physical address using a **TLB** and a **page table**. Missing pages are loaded on demand from a simulated disk (`BACKING_STORE.bin`), and the program prints the signed byte stored at each physical address.

---

## 1. Project overview

| Parameter | Value |
|---|---|
| Logical address space | 2^16 = 65,536 bytes |
| Logical address format | 8-bit page number + 8-bit offset |
| Page size / frame size | 2^8 = 256 bytes |
| Page-table entries | 256 |
| TLB entries | 16 |
| Physical frames | 256 (default) or 128 (page-replacement mode) |
| Physical memory | 256 × 256 = 65,536 bytes (or 128 × 256 = 32,768 bytes) |
| Byte values | read as `signed char` (−128 … 127) |

**Files**

| File | Purpose |
|---|---|
| `vmm.c` | The virtual memory manager (all source code) |
| `Makefile` | `make`, `make run`, `make test`, `make clean` |
| `addresses.txt` | 1,000 logical addresses (official input) |
| `BACKING_STORE.bin` | 65,536-byte "disk", read as a random-access binary file |
| `correct.txt` | Expected output for the 256-frame version (official) |
| `test_eviction.txt` | Extra test (written for this project) that forces an evicted page to still be in the TLB |
| `test_eviction_expected_values.txt` | Expected values for that test, read directly from `BACKING_STORE.bin` |
| `run.py` | Python implementation and CLI runner for cross-platform execution |
| `index.html` | Interactive web-based visual MMU simulator and hardware inspector |

`addresses.txt`, `BACKING_STORE.bin` and `correct.txt` are the official files from the textbook repository (`greggagne/osc10e`, folder `ch10`).

---

## 2. How address translation works

For every address in the input file:

1. **Mask** the 32-bit integer to its rightmost 16 bits: `logical = raw & 0xFFFF`.
2. **Split** it: `page = (logical >> 8) & 0xFF`, `offset = logical & 0xFF`.
3. **Check the TLB.** On a hit, the frame number comes straight from the TLB.
4. **On a TLB miss, check the page table.** If `page_table[page] != -1`, the page is already in memory.
5. **On a page fault** (`page_table[page] == -1`): pick a frame (the next free one, or a victim if memory is full). Then `fseek` to `page × 256` in `BACKING_STORE.bin`, `fread` 256 bytes into that frame, and update the page table.
6. **After any TLB miss**, insert `page → frame` into the TLB.
7. **Compute** `physical = frame × 256 + offset` and read `physical_memory[frame][offset]` as a signed byte.

### Fully worked example: logical address 30198 (3rd line of `addresses.txt`)

```
30198 in binary (16 bits) = 0111 0101 | 1111 0110
                            \_ page _/   \offset/
page   = 0111 0101 = 117          (30198 >> 8   = 30198 / 256 = 117, remainder 246)
offset = 1111 0110 = 246          (30198 & 0xFF = 246)
```

- **TLB:** empty of page 117 → **TLB miss**.
- **Page table:** `page_table[117] == -1` → **page fault**.
- Two pages (66 and 244) were already loaded into frames 0 and 1, so the next free frame is **frame 2**.
- `fseek(backing_store, 117 × 256 = 29952, SEEK_SET)`, then `fread` 256 bytes into `physical_memory[2]`.
- Update: `page_table[117] = 2`, and insert (117 → 2) into the TLB.
- **Physical address** = 2 × 256 + 246 = **758**.
- **Value** = `physical_memory[2][246]` = byte 30198 of `BACKING_STORE.bin` = **29**.

Output: `Virtual address: 30198 Physical address: 758 Value: 29`, which matches line 3 of `correct.txt`.

**A TLB hit example:** line 64 is 58554 (page 228). It causes a page fault and is loaded into frame 60. The very next address, 58584, is also page 228 (offset 216). It is found in the TLB, so neither the page table nor the disk is touched. Physical address = 60 × 256 + 216 = **15576**.

---

## 3. Data structures

| Structure | Declaration | Meaning |
|---|---|---|
| Page table | `int page_table[NUM_PAGES]` | `page_table[p]` = frame holding page `p`, or `-1` (`EMPTY`) if not in memory. All entries start at −1. |
| Physical memory | `signed char physical_memory[NUM_FRAMES][FRAME_SIZE]` | 256 frames × 256 bytes. Signed, so values are −128…127. |
| TLB | `TLBEntry tlb[TLB_SIZE]` with `{page, frame, last_used}` | 16 cached page→frame mappings. `page == -1` marks an invalid slot. |
| Reverse map | `int frame_to_page[NUM_FRAMES]` | Which page lives in each frame, needed to update the page table on eviction. |
| Frame timestamps | `unsigned long frame_last_used[NUM_FRAMES]` | Last access time of each frame (for LRU page replacement). |
| Logical clock | `unsigned long clock_tick` | Goes up by 1 per translated address and is used as the "time" for LRU. |

All sizes are `#define` constants (`PAGE_SIZE`, `NUM_PAGES`, `FRAME_SIZE`, `NUM_FRAMES`, `SMALL_NUM_FRAMES`, `TLB_SIZE`, `BACKING_STORE_SIZE`, …).

---

## 4. Replacement policies

### TLB replacement (when all 16 entries are in use)

- **FIFO (default):** a circular index `tlb_fifo_next` points at the oldest entry. That entry is replaced and the index moves on: `(i + 1) % 16`.
- **LRU** (`--tlb=lru`): each TLB hit updates the entry's `last_used`, and the entry with the smallest `last_used` is replaced.

The default is set by `#define DEFAULT_TLB_POLICY POLICY_FIFO`.

### Page replacement (only with `--frames=128`)

With 256 frames, all 256 pages fit, so memory never fills and no page is ever evicted. With 128 frames, memory is half the size of the virtual address space, so a victim must be chosen once all frames are used:

- **FIFO (default):** frames are filled in order 0, 1, 2, …, so evicting them in the same circular order (`frame_fifo_next`) always removes the page that was loaded longest ago.
- **LRU** (`--replace=lru`): evict the frame with the smallest `frame_last_used`, i.e. the page accessed longest ago.

**On every eviction**, the victim page is:
1. invalidated in the page table (`page_table[old_page] = -1`), and
2. removed from the TLB (`tlb_invalidate(old_page)`).

Without step 2, a later access to the evicted page could hit a stale TLB entry and read whatever page now occupies that frame. `test_eviction.txt` builds exactly that situation. The program passes it, and a deliberately broken build without `tlb_invalidate` fails it (FIFO page-replacement case).

---

## 5. How to compile and run

```bash
gcc -Wall -Wextra -o vmm vmm.c      # compiles with zero warnings
./vmm addresses.txt                 # default: 256 frames, TLB FIFO
```

Options (any order, after or before the file name):

```bash
./vmm addresses.txt --tlb=lru                         # LRU TLB replacement
./vmm addresses.txt --frames=128                      # 128 frames, FIFO page replacement
./vmm addresses.txt --frames=128 --replace=lru        # 128 frames, LRU page replacement
./vmm addresses.txt --frames=128 --replace=lru --tlb=lru
```

`BACKING_STORE.bin` must be in the current directory.

### Makefile

| Target | What it does |
|---|---|
| `make` / `make all` | Builds `vmm` with `gcc -Wall -Wextra` |
| `make run` | Runs `./vmm addresses.txt` (default configuration) |
| `make test` | Runs all 6 configurations plus the eviction test and checks them (see below) |
| `make clean` | Removes `vmm` and the `test_output/` folder |

`make test` checks:
- **256 frames** (TLB FIFO and LRU): the per-address lines must match `correct.txt` **exactly**.
- **128 frames** (4 combinations): physical addresses are expected to differ, so only the **logical address and value** of every line are compared with `correct.txt`.
- **Eviction test** (FIFO and LRU page replacement): the values must match `test_eviction_expected_values.txt`.

`correct.txt` contains only the 1,000 per-address lines, so the statistics printed at the end are not part of the comparison.

### Error handling

The program prints an error and exits with status 1 for: wrong or missing arguments, unknown options, a missing address file, a missing `BACKING_STORE.bin`, a `BACKING_STORE.bin` that is not exactly 65,536 bytes, a failed `fseek`/`fread`, or a non-numeric line in the address file. Blank lines are skipped.

---

## 6. Sample output

```
$ ./vmm addresses.txt
Virtual address: 16916 Physical address: 20 Value: 0
Virtual address: 62493 Physical address: 285 Value: 0
Virtual address: 30198 Physical address: 758 Value: 29
Virtual address: 53683 Physical address: 947 Value: 108
Virtual address: 40185 Physical address: 1273 Value: 0
...
Virtual address: 12107 Physical address: 2635 Value: -46
Configuration: 256 frames, page replacement = FIFO, TLB replacement = FIFO
Number of Translated Addresses = 1000
Page Faults = 244
Page Fault Rate = 0.244
TLB Hits = 54
TLB Hit Rate = 0.054
```

---

## 7. Results

All runs use the official `addresses.txt` (1,000 addresses).

| Frames | Page replacement | TLB policy | Page faults | Page-fault rate | TLB hits | TLB hit rate | Check against `correct.txt` |
|---|---|---|---|---|---|---|---|
| 256 | – (never needed) | FIFO (default) | 244 | 0.244 | 54 | 0.054 | Full output identical (0 mismatches) |
| 256 | – (never needed) | LRU | 244 | 0.244 | 55 | 0.055 | Full output identical (0 mismatches) |
| 128 | FIFO | FIFO | 538 | 0.538 | 54 | 0.054 | All 1,000 values match; 751 physical addresses differ |
| 128 | FIFO | LRU | 538 | 0.538 | 55 | 0.055 | All 1,000 values match; 751 physical addresses differ |
| 128 | LRU | FIFO | 539 | 0.539 | 54 | 0.054 | All 1,000 values match; 745 physical addresses differ |
| 128 | LRU | LRU | 539 | 0.539 | 55 | 0.055 | All 1,000 values match; 745 physical addresses differ |

**Observations**

- **244 page faults with 256 frames** means 244 distinct pages are referenced. Each faults exactly once (a compulsory miss) and is never evicted.
- **Halving memory to 128 frames more than doubles the faults** (244 → 538), because pages are evicted and later faulted in again.
- **The TLB hit rate is low (about 5%)** because the addresses in `addresses.txt` are random: there is very little locality of reference for a 16-entry TLB to exploit. LRU beats FIFO by only one hit.
- **LRU page replacement is no better than FIFO here** (539 vs 538). LRU only helps when recently used pages are likely to be used again, which random addresses don't provide. A real program with loops and locality would show a clearer advantage for LRU.
- The TLB policy does not change the page-fault count and vice versa, because the TLB only caches mappings. It never decides what is in memory.

---

## 8. Interactive Web UI & Python Runner

### Web Simulator (`index.html`)
An interactive, standalone visual simulator is provided in `index.html`:
- Live 16-bit address decomposition into page number and offset bits.
- Visual flow animation across TLB, Page Table, Disk, and RAM.
- Interactive RAM frame map and live TLB cache inspector.
- Real-time statistics counters and translation log.
- Supports stepping, play/pause, custom address translations, and policy switching.

To launch in browser:
```powershell
start index.html
```

### Python Runner (`run.py`)
To run the exact same VMM simulation via Python:
```powershell
python run.py addresses.txt
python run.py addresses.txt --frames=128 --replace=lru --tlb=lru
```

