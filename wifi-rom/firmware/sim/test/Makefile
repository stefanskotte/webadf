# Host tests for the adapter's firmware (plain C, no pico-sdk). `make` builds every test_*.c into its own
# binary and runs them all; a new test file needs no Makefile change.
SRC := ../../adapter/src
CFLAGS := -std=c11 -Wall -Wextra -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -I../include -I$(SRC)
TESTS := $(patsubst %.c,%,$(wildcard test_*.c))
COMMON := harness.c flash_host.c $(SRC)/rom_store.c $(SRC)/crc32.c
DEPS := harness.h flash_host.h $(wildcard ../include/*/*.h) $(SRC)/rom_store.h $(SRC)/rom_bus.h $(SRC)/crc32.h

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

test_%: test_%.c $(COMMON) $(DEPS)
	$(CC) $(CFLAGS) -o $@ $< $(COMMON)

clean:
	rm -rf $(TESTS) *.dSYM

.PHONY: test clean
