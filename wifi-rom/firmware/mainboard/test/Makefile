# Host tests for the main board's pure parts (plain C, no pico-sdk). `make` builds every test_*.c into its own
# binary and runs them all. Run: make -C wifi-rom/firmware/mainboard/test
SRC := ../src
ADAPTER := ../../adapter/src
FLOPPY := ../../../../wifi-floppy/firmware/src
CFLAGS := -DMENU_CONFIG_NO_FLASH -std=c11 -Wall -Wextra -Wno-unused-parameter -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
          -I$(SRC) -I$(ADAPTER) -I$(FLOPPY)
TESTS := $(patsubst %.c,%,$(wildcard test_*.c))
COMMON := $(SRC)/rom_report.c $(SRC)/fw_version.c
DEPS := $(SRC)/rom_report.h $(SRC)/adapter_link.h
# test_jobs: the job runner against a fake link (the test defines link_*), with the floppy's sha256 and JSON
# scanner and the adapter's crc32 and menu_config.c (the boot menu's one blob encoder, without its flash) compiled in
# place, as the firmware does.
JOBS := $(SRC)/rom_jobs.c $(SRC)/link_frames.c $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c $(FLOPPY)/sha256.c $(FLOPPY)/json_scan.c

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

test_jobs: test_jobs.c $(COMMON) $(JOBS) $(DEPS) $(SRC)/rom_jobs.h $(SRC)/link_frames.h
	$(CC) $(CFLAGS) -o $@ $< $(COMMON) $(JOBS)

# test_console: the console's commands against a fake link (the test defines link_*), pico/time.h stood in.
test_console: test_console.c $(SRC)/rom_console.c $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c $(SRC)/fw_version.c $(SRC)/rom_console.h $(SRC)/adapter_link.h include/pico/time.h
	$(CC) $(CFLAGS) -Iinclude -o $@ $< $(SRC)/rom_console.c $(SRC)/fw_version.c $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c

test_patience: test_patience.c $(SRC)/join_patience.c $(SRC)/join_patience.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/join_patience.c

# test_link_retry: the BUSY retry policy against a fake adapter.
# ... and the add/boot upload's frames through it (link_frames.c's loop, as adapter_link.c's send_waiting drives it).
test_link_retry: test_link_retry.c $(SRC)/link_retry.c $(SRC)/link_retry.h $(SRC)/adapter_link.h $(SRC)/link_frames.c $(SRC)/link_frames.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/link_retry.c $(SRC)/link_frames.c $(ADAPTER)/crc32.c

test_fwver: test_fwver.c $(SRC)/fw_version.c $(SRC)/fw_version.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/fw_version.c

test_%: test_%.c $(COMMON) $(DEPS)
	$(CC) $(CFLAGS) -o $@ $< $(COMMON)

clean:
	rm -rf $(TESTS) *.dSYM

.PHONY: test clean
