# Host tests for the adapter's image store (plain C, no pico-sdk). `make` builds and runs them.
SRC := ../../adapter/src
CFLAGS := -std=c11 -Wall -Wextra -g -O1 -I../include -I$(SRC)

test: test_store
	./test_store

test_store: test_store.c flash_host.c flash_host.h $(SRC)/rom_store.c $(SRC)/crc32.c
	$(CC) $(CFLAGS) -o $@ test_store.c flash_host.c $(SRC)/rom_store.c $(SRC)/crc32.c

clean:
	rm -f test_store
	rm -rf test_store.dSYM

.PHONY: test clean
