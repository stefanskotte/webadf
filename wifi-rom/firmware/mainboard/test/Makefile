# Host tests for the main board's pure parts (plain C, no pico-sdk). `make` builds every test_*.c into its own
# binary and runs them all. Run: make -C wifi-rom/firmware/mainboard/test
SRC := ../src
ADAPTER := ../../adapter/src
FLOPPY := ../../../../wifi-floppy/firmware/src
CFLAGS := -DMENU_CONFIG_NO_FLASH -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Wno-unused-parameter -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
          -I$(SRC) -I$(ADAPTER) -I$(FLOPPY)
TESTS := $(patsubst %.c,%,$(wildcard test_*.c))
COMMON := $(SRC)/rom_report.c $(SRC)/fw_version.c
DEPS := $(SRC)/rom_report.h $(SRC)/adapter_link.h
# test_jobs: the job runner against a fake link (the test defines link_*), with the floppy's sha256 and JSON
# scanner and the adapter's crc32 and menu_config.c (the boot menu's one blob encoder, without its flash) compiled in
# place, as the firmware does.
JOBS := $(SRC)/rom_jobs.c $(SRC)/link_retry.c $(SRC)/link_frames.c $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c $(FLOPPY)/sha256.c $(FLOPPY)/json_scan.c

test: $(TESTS) xip-check
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

# Flash read at XIP_BASE faults from a partitioned (A/B) boot past the running partition: the stores' sectors are
# read at XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE (bench 6af5bcd8, 939892eb: core1 hard-faulted, the console dead).
xip-check:
	@! grep -nE "XIP_BASE[[:space:]]*\+" $(SRC)/*.c ../../../../wifi-floppy/firmware/src/*.c \
	  || { echo "FAIL: XIP_BASE + an offset above: use XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE"; exit 1; }
.PHONY: xip-check

test_jobs: test_jobs.c $(COMMON) $(JOBS) $(DEPS) $(SRC)/rom_jobs.h $(SRC)/link_frames.h
	$(CC) $(CFLAGS) -o $@ $< $(COMMON) $(JOBS)

# test_console: the console's commands against a fake link (the test defines link_*), pico/time.h stood in.
test_console: test_console.c $(SRC)/net_setting.c $(SRC)/rom_console.c $(SRC)/net_echo.c $(SRC)/romnet_router.h $(SRC)/net_nat.h $(SRC)/link_stream.c $(SRC)/link_stream.h $(ADAPTER)/link_test.h $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c $(SRC)/fw_version.c $(SRC)/rom_console.h $(SRC)/adapter_link.h include/pico/time.h
	$(CC) $(CFLAGS) -Iinclude -DNET_SETTING_HOST -o $@ $< $(SRC)/net_setting.c $(SRC)/rom_console.c $(SRC)/net_echo.c $(SRC)/link_stream.c $(SRC)/fw_version.c $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c

# test_netecho: romnet's echo endpoint (net_echo.c) against a C model of the adapter's NET POLL, with faults.
test_netecho: test_netecho.c $(SRC)/net_echo.c $(SRC)/net_echo.h $(ADAPTER)/romnet_proto.h $(ADAPTER)/crc32.c
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/net_echo.c $(ADAPTER)/crc32.c

# test_nat: romnet phase 4's NAPT (net_nat.c) against packet fixtures.
test_nat: test_nat.c $(SRC)/net_nat.c $(SRC)/net_nat.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/net_nat.c

# test_clock: the link's SCK policy (link_clock.c): fast after a proto-8 HELLO, the fallback, the override.
test_clock: test_clock.c $(SRC)/link_clock.c $(SRC)/link_clock.h $(SRC)/link_status.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/link_clock.c

test_patience: test_patience.c $(SRC)/join_patience.c $(SRC)/join_patience.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/join_patience.c

# test_link_retry: the BUSY retry policy against a fake adapter.
# ... and the add/boot upload's frames through it (link_frames.c's loop, as adapter_link.c's send_waiting drives it).
test_link_retry: test_link_retry.c $(SRC)/link_retry.c $(SRC)/link_retry.h $(SRC)/adapter_link.h $(SRC)/link_frames.c $(SRC)/link_frames.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/link_retry.c $(SRC)/link_frames.c $(ADAPTER)/crc32.c

# test_fw: the main board's own update (rom_fw.c) on the floppy's updater, compiled in place (fw_offer, fw_verify,
# fw_update, fw_stage, fw_apply; the vendored Monocypher for the signatures, built once without the warnings).
MONO := $(FLOPPY)/vendor/monocypher
FWSRC := $(SRC)/rom_fw.c $(FLOPPY)/fw_offer.c $(FLOPPY)/fw_verify.c $(FLOPPY)/fw_update.c $(FLOPPY)/fw_stage.c \
         $(FLOPPY)/fw_apply.c $(FLOPPY)/fw_trial.c $(FLOPPY)/sha256.c $(FLOPPY)/json_scan.c $(ADAPTER)/crc32.c
mono.o: $(MONO)/monocypher.c
	$(CC) -std=c11 -O1 -w -c -o $@ $<
mono-ed25519.o: $(MONO)/monocypher-ed25519.c
	$(CC) -std=c11 -O1 -w -I$(MONO) -c -o $@ $<
test_fw: test_fw.c $(FWSRC) $(SRC)/rom_fw.h mono.o mono-ed25519.o
	$(CC) $(CFLAGS) -I$(MONO) -o $@ $< $(FWSRC) mono.o mono-ed25519.o

# test_adapter_update: the adapters' own firmware update against a fake adapter (the test's), with the link frames, the
# version parse, the report (its adapterFwState) and the floppy's sha256 (the fake adapter's FW_END check).
AU := $(SRC)/adapter_update.c $(SRC)/link_retry.c $(SRC)/link_frames.c $(SRC)/fw_version.c $(SRC)/rom_report.c $(ADAPTER)/crc32.c $(FLOPPY)/sha256.c
test_adapter_update: test_adapter_update.c $(AU) $(SRC)/adapter_update.h $(DEPS) $(SRC)/link_frames.h
	$(CC) $(CFLAGS) -o $@ $< $(AU)

# test_xfer: Transfer over romnet's HTTPS half (rom_xfer_ops.c) on rom_client.c, against the floppy's fake transport,
# with the floppy's HTTP framing and JSON scanner compiled in place.
FLOPPY_TEST := ../../../../wifi-floppy/firmware/test
test_xfer: test_xfer.c $(SRC)/rom_xfer_ops.c $(SRC)/rom_xfer_ops.h $(SRC)/rom_client.c $(SRC)/rom_client.h $(COMMON) $(DEPS) $(FLOPPY)/http.c $(FLOPPY)/json_scan.c $(FLOPPY_TEST)/transport_fake.c
	$(CC) $(CFLAGS) -I$(FLOPPY_TEST) -o $@ $< $(SRC)/rom_xfer_ops.c $(SRC)/rom_client.c $(COMMON) $(FLOPPY)/http.c $(FLOPPY)/json_scan.c $(FLOPPY_TEST)/transport_fake.c

# test_xfer_prefetch: the floppy's engine with this board's HTTPS half end to end (the prefetch on the main board's path).
test_xfer_prefetch: test_xfer_prefetch.c $(SRC)/rom_xfer_ops.c $(SRC)/rom_client.c $(COMMON) $(DEPS) $(FLOPPY)/amiga_send.c $(FLOPPY)/amiga_req.c $(FLOPPY)/http.c $(FLOPPY)/json_scan.c $(FLOPPY_TEST)/transport_fake.c
	$(CC) $(CFLAGS) -I$(FLOPPY_TEST) -o $@ $< $(SRC)/rom_xfer_ops.c $(SRC)/rom_client.c $(COMMON) $(FLOPPY)/amiga_send.c $(FLOPPY)/amiga_req.c $(FLOPPY)/http.c $(FLOPPY)/json_scan.c $(FLOPPY_TEST)/transport_fake.c

# test_host: rom_host.c's runs as the poll loops drive them, with the job runner, the adapter update, the report and
# the frames compiled in place; the link, the network, rom_xfer and the log stood in (test_host.c), pico/time.h's sleeps
# on the test's clock (include_host).
HOST := $(SRC)/rom_host.c $(SRC)/rom_jobs.c $(SRC)/adapter_update.c $(SRC)/link_retry.c $(SRC)/link_frames.c \
        $(SRC)/fw_version.c $(SRC)/rom_report.c $(ADAPTER)/crc32.c $(ADAPTER)/menu_config.c $(FLOPPY)/sha256.c \
        $(FLOPPY)/json_scan.c
test_host: test_host.c $(HOST) $(SRC)/rom_host.h $(SRC)/rom_jobs.h $(SRC)/adapter_update.h $(DEPS) include_host/pico/time.h
	$(CC) $(CFLAGS) -Iinclude_host -o $@ $< $(HOST)

# test_link_x: adapter_link.c's non-blocking exchange compiled in place on the SDK's stand-ins (include_link) against a
# fake adapter that keeps the adapter's link rules (a deferred NET POLL, a slow command, an answer answered late).
LINKX := $(SRC)/adapter_link.c $(SRC)/link_clock.c $(SRC)/link_retry.c $(SRC)/link_frames.c $(ADAPTER)/crc32.c
test_link_x: test_link_x.c $(LINKX) $(SRC)/adapter_link.h include_link/sdk_fake.h
	$(CC) $(CFLAGS) -Iinclude_link -o $@ $< $(LINKX)

# test_net_setting: net_setting.c's device half (the record in flash, net_setting_service) on a flash in memory.
test_net_setting: test_net_setting.c $(SRC)/net_setting.c $(SRC)/net_setting.h include_ns/ns_fake.h include_ns/ns_window.h include_ns/hardware/sync.h
	$(CC) $(CFLAGS) -Iinclude_ns "-DNET_SETTING_TEST_WINDOW=ns_window" "-DNET_SETTING_TEST_TORN=ns_torn" -include include_ns/ns_window.h -o $@ $< $(SRC)/net_setting.c

test_fwver: test_fwver.c $(SRC)/fw_version.c $(SRC)/fw_version.h
	$(CC) $(CFLAGS) -o $@ $< $(SRC)/fw_version.c

test_%: test_%.c $(COMMON) $(DEPS)
	$(CC) $(CFLAGS) -o $@ $< $(COMMON)

clean:
	rm -rf $(TESTS) *.dSYM *.o

.PHONY: test clean

# test_stream_e2e: romnet's file channel end to end: the engine and this board's stream ops, rn_stream.c both sides,
# Transfer's core (tools/receive/core) on its test disk.
RN := ../../romnet
RXC := ../../../../tools/receive/core
test_stream_e2e: test_stream_e2e.c $(SRC)/rom_stream.c $(SRC)/rom_stream.h $(RN)/rn_stream.c $(RN)/rn_stream.h $(SRC)/rom_xfer_ops.c $(SRC)/rom_client.c $(COMMON) $(DEPS) $(FLOPPY)/amiga_send.c $(FLOPPY)/amiga_rxring.c $(FLOPPY)/amiga_req.c $(FLOPPY)/http.c $(FLOPPY)/json_scan.c $(FLOPPY_TEST)/transport_fake.c $(RXC)/rx_proto.c
	$(CC) $(CFLAGS) -I$(FLOPPY_TEST) -I$(RN) -I$(RXC) -I$(RXC)/../test -Wno-unused-function -Wno-deprecated-declarations -o $@ $< $(SRC)/rom_stream.c $(RN)/rn_stream.c $(SRC)/rom_xfer_ops.c $(SRC)/rom_client.c $(COMMON) $(FLOPPY)/amiga_send.c $(FLOPPY)/amiga_rxring.c $(FLOPPY)/amiga_req.c $(FLOPPY)/http.c $(FLOPPY)/json_scan.c $(FLOPPY_TEST)/transport_fake.c $(RXC)/rx_proto.c $(RXC)/rx_crc.c $(RXC)/rx_names.c

# test_swd: the adapter rescue over SWD -- the wire against a clock-level fake SWD target, the RP2350 layer and the
# install against a model of the chip (its debug registers, boot ROM table and flash functions), the automatic gate.
SWD := $(SRC)/swd_wire.c $(SRC)/swd_rp2350.c $(SRC)/adapter_rescue.c
test_swd: test_swd.c $(SWD) $(SRC)/swd_wire.h $(SRC)/swd_rp2350.h $(SRC)/adapter_rescue.h
	$(CC) $(CFLAGS) -o $@ $< $(SWD)
