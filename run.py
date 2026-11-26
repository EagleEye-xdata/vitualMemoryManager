import sys

PAGE_SIZE = 256
NUM_PAGES = 256
FRAME_SIZE = 256
NUM_FRAMES = 256
SMALL_NUM_FRAMES = 128
TLB_SIZE = 16
EMPTY = -1

def run_vmm(infile, num_frames=256, tlb_policy='FIFO', page_policy='FIFO'):
    page_table = [EMPTY] * NUM_PAGES
    physical_memory = bytearray(num_frames * FRAME_SIZE)
    frame_to_page = [EMPTY] * num_frames
    frame_last_used = [0] * num_frames

    tlb = [[EMPTY, EMPTY, 0] for _ in range(TLB_SIZE)]
    tlb_used = 0
    tlb_fifo_next = 0

    next_free_frame = 0
    frame_fifo_next = 0
    clock_tick = 0

    total_addresses = 0
    page_faults = 0
    tlb_hits = 0

    def tlb_lookup(page):
        for i in range(tlb_used):
            if tlb[i][0] == page:
                tlb[i][2] = clock_tick
                return tlb[i][1]
        return EMPTY

    def tlb_insert(page, frame):
        nonlocal tlb_used, tlb_fifo_next
        slot = EMPTY
        for i in range(tlb_used):
            if tlb[i][0] == EMPTY:
                slot = i
                break
        if slot == EMPTY and tlb_used < TLB_SIZE:
            slot = tlb_used
            tlb_used += 1
        if slot == EMPTY:
            if tlb_policy == 'FIFO':
                slot = tlb_fifo_next
                tlb_fifo_next = (tlb_fifo_next + 1) % TLB_SIZE
            else:
                slot = 0
                for i in range(1, TLB_SIZE):
                    if tlb[i][2] < tlb[slot][2]:
                        slot = i
        tlb[slot][0] = page
        tlb[slot][1] = frame
        tlb[slot][2] = clock_tick

    def tlb_invalidate(page):
        for i in range(tlb_used):
            if tlb[i][0] == page:
                tlb[i][0] = EMPTY

    def select_frame():
        nonlocal next_free_frame, frame_fifo_next
        if next_free_frame < num_frames:
            f = next_free_frame
            next_free_frame += 1
            return f
        if page_policy == 'FIFO':
            victim = frame_fifo_next
            frame_fifo_next = (frame_fifo_next + 1) % num_frames
        else:
            victim = 0
            for f in range(1, num_frames):
                if frame_last_used[f] < frame_last_used[victim]:
                    victim = f
        old_page = frame_to_page[victim]
        if old_page != EMPTY:
            page_table[old_page] = EMPTY
            tlb_invalidate(old_page)
        return victim

    with open('BACKING_STORE.bin', 'rb') as bs, open(infile, 'r') as addrs:
        for line in addrs:
            line = line.strip()
            if not line:
                continue
            raw = int(line)
            logical = raw & 0xFFFF
            page = (logical >> 8) & 0xFF
            offset = logical & 0xFF

            clock_tick += 1

            frame = tlb_lookup(page)
            if frame != EMPTY:
                tlb_hits += 1
            else:
                frame = page_table[page]
                if frame == EMPTY:
                    page_faults += 1
                    frame = select_frame()
                    bs.seek(page * PAGE_SIZE)
                    chunk = bs.read(PAGE_SIZE)
                    physical_memory[frame*FRAME_SIZE : (frame+1)*FRAME_SIZE] = chunk
                    page_table[page] = frame
                    frame_to_page[frame] = page
                tlb_insert(page, frame)

            frame_last_used[frame] = clock_tick
            physical = frame * FRAME_SIZE + offset
            val_byte = physical_memory[physical]
            signed_val = val_byte if val_byte < 128 else val_byte - 256
            total_addresses += 1
            print(f"Virtual address: {logical} Physical address: {physical} Value: {signed_val}")

        fault_rate = page_faults / total_addresses if total_addresses else 0.0
        hit_rate = tlb_hits / total_addresses if total_addresses else 0.0

        print(f"Configuration: {num_frames} frames, page replacement = {page_policy}, TLB replacement = {tlb_policy}")
        print(f"Number of Translated Addresses = {total_addresses}")
        print(f"Page Faults = {page_faults}")
        print(f"Page Fault Rate = {fault_rate:.3f}")
        print(f"TLB Hits = {tlb_hits}")
        print(f"TLB Hit Rate = {hit_rate:.3f}")

if __name__ == '__main__':
    infile = 'addresses.txt'
    frames = 256
    tlb_pol = 'FIFO'
    page_pol = 'FIFO'

    for arg in sys.argv[1:]:
        if arg.startswith('--frames='):
            frames = int(arg.split('=')[1])
        elif arg.startswith('--tlb='):
            tlb_pol = arg.split('=')[1].upper()
        elif arg.startswith('--replace='):
            page_pol = arg.split('=')[1].upper()
        elif not arg.startswith('-'):
            infile = arg

    run_vmm(infile, num_frames=frames, tlb_policy=tlb_pol, page_policy=page_pol)
