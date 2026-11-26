# Makefile for the Virtual Memory Manager
#   make        - build ./vmm
#   make run    - run with the default configuration (256 frames, FIFO TLB)
#   make test   - run every configuration and check it against correct.txt
#   make clean  - remove the program and test output

CC      = gcc
CFLAGS  = -Wall -Wextra
TARGET  = vmm
INPUT   = addresses.txt
EXPECT  = correct.txt
OUTDIR  = test_output

# Keeps only the per-address lines (drops the statistics at the end).
LINES   = grep '^Virtual address'
# Keeps only "logical value" from each line (ignores the physical address).
VALUES  = awk '/^Virtual address/ {print $$3, $$8}'

.PHONY: all run test clean

all: $(TARGET)

$(TARGET): vmm.c
	$(CC) $(CFLAGS) -o $(TARGET) vmm.c

run: $(TARGET)
	./$(TARGET) $(INPUT)

test: $(TARGET)
	@mkdir -p $(OUTDIR)
	@tr -d '\r' < $(EXPECT) > $(OUTDIR)/expected_lines.txt
	@$(VALUES) $(OUTDIR)/expected_lines.txt > $(OUTDIR)/expected_values.txt
	@fail=0; \
	for opts in "--tlb=fifo" "--tlb=lru"; do \
	  name=256$$(echo $$opts | tr -d ' -='); \
	  ./$(TARGET) $(INPUT) --frames=256 $$opts > $(OUTDIR)/$$name.txt || fail=1; \
	  if $(LINES) $(OUTDIR)/$$name.txt | diff -q $(OUTDIR)/expected_lines.txt - > /dev/null; \
	  then echo "PASS  256 frames $$opts : full output matches $(EXPECT)"; \
	  else echo "FAIL  256 frames $$opts : output differs from $(EXPECT)"; fail=1; fi; \
	  grep -E 'Fault Rate|Hit Rate' $(OUTDIR)/$$name.txt | sed 's/^/        /'; \
	done; \
	for opts in "--replace=fifo --tlb=fifo" "--replace=fifo --tlb=lru" \
	            "--replace=lru --tlb=fifo"  "--replace=lru --tlb=lru"; do \
	  name=128$$(echo $$opts | tr -d ' -='); \
	  ./$(TARGET) $(INPUT) --frames=128 $$opts > $(OUTDIR)/$$name.txt || fail=1; \
	  if $(VALUES) $(OUTDIR)/$$name.txt | diff -q $(OUTDIR)/expected_values.txt - > /dev/null; \
	  then echo "PASS  128 frames $$opts : all values match $(EXPECT)"; \
	  else echo "FAIL  128 frames $$opts : values differ from $(EXPECT)"; fail=1; fi; \
	  grep -E 'Fault Rate|Hit Rate' $(OUTDIR)/$$name.txt | sed 's/^/        /'; \
	done; \
	for rep in fifo lru; do \
	  ./$(TARGET) test_eviction.txt --frames=128 --replace=$$rep > $(OUTDIR)/eviction_$$rep.txt || fail=1; \
	  if $(VALUES) $(OUTDIR)/eviction_$$rep.txt | diff -q test_eviction_expected_values.txt - > /dev/null; \
	  then echo "PASS  eviction test ($$rep) : evicted page correctly removed from TLB"; \
	  else echo "FAIL  eviction test ($$rep)"; fail=1; fi; \
	done; \
	if [ $$fail -eq 0 ]; then echo "ALL TESTS PASSED"; else echo "SOME TESTS FAILED"; exit 1; fi

clean:
	rm -f $(TARGET) $(TARGET).exe
	rm -rf $(OUTDIR)
