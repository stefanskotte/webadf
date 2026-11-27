# Host tests for the main board's pure parts (plain C, no pico-sdk). `make` builds every test_*.c into its own
# binary and runs them all. Run: make -C wifi-rom/firmware/mainboard/test
SRC := ../src
CFLAGS := -std=c11 -Wall -Wextra -Wno-unused-parameter -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -I$(SRC)
TESTS := $(patsubst %.c,%,$(wildcard test_*.c))
COMMON := $(SRC)/rom_report.c
DEPS := $(SRC)/rom_report.h $(SRC)/adapter_link.h

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

test_%: test_%.c $(COMMON) $(DEPS)
	$(CC) $(CFLAGS) -o $@ $< $(COMMON)

clean:
	rm -rf $(TESTS) *.dSYM

.PHONY: test clean
