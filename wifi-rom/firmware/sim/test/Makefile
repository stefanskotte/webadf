# Host tests for the adapter's firmware (plain C, no pico-sdk). `make` builds every test_*.c into its own
# binary and runs them all; a new test file needs no Makefile change.
SRC := ../../adapter/src
CFLAGS := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -I../include -I$(SRC)
TESTS := $(patsubst %.c,%,$(wildcard test_*.c))
COMMON := harness.c flash_host.c $(SRC)/rom_store.c $(SRC)/crc32.c $(SRC)/menu_config.c
DEPS := harness.h flash_host.h $(wildcard ../include/*/*.h) $(SRC)/rom_store.h $(SRC)/menu_config.h $(SRC)/rom_bus.h $(SRC)/crc32.h

# The renderer's fixtures for webadf's TypeScript port (menu_fixtures.c): checked in, and checked current by `make test`.
FIXTURE := ../../../../src/lib/rom/__fixtures__/menu-render.json

test: $(TESTS) menu_config_pure.o menu_fixtures
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done
	@echo "== menu_fixtures"; ./menu_fixtures --check $(FIXTURE)

test_%: test_%.c $(COMMON) $(DEPS)
	$(CC) $(CFLAGS) -o $@ $< $(COMMON)

# The boot menu's program protocol (menu_run.c) through romswitch.c's trap and hand-over, with a C model of menu.S
# and of the banner's keys; and the link (link.c, on stand-ins for DMA/SPI/GPIO: linkstub/) answering meanwhile.
MENU_RUN_SRC := $(SRC)/romswitch.c $(SRC)/rom_image.c $(SRC)/topaz.c $(SRC)/menu_run.c $(SRC)/menu_model.c $(SRC)/menu_render.c $(SRC)/netspike.c $(SRC)/romnet.c $(SRC)/link.c
test_menu_run: test_menu_run.c $(COMMON) $(DEPS) $(MENU_RUN_SRC) $(wildcard $(SRC)/*.h) $(wildcard linkstub/*.h linkstub/*/*.h linkstub/*/*/*.h)
	$(CC) $(CFLAGS) -Ilinkstub -DWIFIROM_SIM -o $@ $< $(COMMON) $(MENU_RUN_SRC) $(SRC)/fw_slot.c $(SRC)/fw_sha256.c

# romnet's transport spike (netspike.c, through romswitch.c's trap and hand-over and link.c's RESTART 0xfb), with a C
# model of banner/netspike.S as the 68000; and the checker alone against read streams with faults put in.
test_netspike: test_netspike.c $(COMMON) $(DEPS) $(MENU_RUN_SRC) $(wildcard $(SRC)/*.h) $(wildcard linkstub/*.h linkstub/*/*.h linkstub/*/*/*.h)
	$(CC) $(CFLAGS) -Ilinkstub -DWIFIROM_SIM -o $@ $< $(COMMON) $(MENU_RUN_SRC) $(SRC)/fw_slot.c $(SRC)/fw_sha256.c

# The link's streaming self-test end to end: the main board's side (mainboard/src/link_stream.c) driving link.c's
# LINKTEST on the same stand-ins, with faults put in between.
MB := ../../mainboard/src
RN := ../../romnet
test_linkspeed: test_linkspeed.c $(COMMON) $(DEPS) $(MENU_RUN_SRC) $(MB)/link_stream.c $(MB)/link_stream.h $(MB)/adapter_link.h $(wildcard $(SRC)/*.h) $(wildcard linkstub/*.h linkstub/*/*.h linkstub/*/*/*.h)
	$(CC) $(CFLAGS) -Ilinkstub -I$(MB) -DWIFIROM_SIM -o $@ $< $(COMMON) $(MENU_RUN_SRC) $(MB)/link_stream.c $(SRC)/fw_slot.c $(SRC)/fw_sha256.c

# romnet phase 3: the knock watch (on an emulator of the words pioasm makes of rom_knock: when the adapter's build has
# made rom_bus.pio.h, its words must be the test's), the session, link.c's NET.
PIOH := ../../adapter/build/rom_bus.pio.h
test_romnet: test_romnet.c $(MB)/net_echo.c $(MB)/net_echo.h $(MB)/net_nat.c $(MB)/net_nat.h $(MB)/tcp_watch.c $(MB)/tcp_watch.h $(RN)/rn_stream.c $(RN)/rn_stream.h $(RN)/rn_client.c $(RN)/rn_client.h $(COMMON) $(DEPS) $(MENU_RUN_SRC) $(wildcard $(SRC)/*.h) $(wildcard linkstub/*.h linkstub/*/*.h linkstub/*/*/*.h)
	@if [ -f $(PIOH) ]; then \
	  want=$$(awk '/rom_knock_program_instructions/,/};/' $(PIOH) | grep -o '0x[0-9a-f]\{4\}' | tr '\n' ' '); \
	  have=$$(awk '/KNOCK\[\] =/,/};/' test_romnet.c | grep -o '0x[0-9a-f]\{4\}' | tr '\n' ' '); \
	  [ "$$want" = "$$have" ] || { echo "test_romnet.c's KNOCK[] is not rom_bus.pio's rom_knock: $$want"; exit 1; }; fi
	$(CC) $(CFLAGS) -Ilinkstub -I$(MB) -I$(RN) -DWIFIROM_SIM -o $@ $< $(COMMON) $(MENU_RUN_SRC) $(MB)/net_echo.c $(MB)/net_nat.c $(MB)/tcp_watch.c $(RN)/rn_stream.c $(RN)/rn_client.c $(SRC)/fw_slot.c $(SRC)/fw_sha256.c

# The A500 rev 3/5 socket: a17_copy and rom_addr on a PIO emulator, their words checked as rom_knock's are.
test_rev5: test_rev5.c
	@if [ -f $(PIOH) ]; then for p in rom_addr:ADDR a17_copy:REV5; do \
	  want=$$(awk "/$${p%%:*}_program_instructions/,/};/" $(PIOH) | grep -o '0x[0-9a-f]\{4\}' | tr '\n' ' '); \
	  have=$$(awk "/ $${p##*:}\[\] =/,/};/" test_rev5.c | grep -o '0x[0-9a-f]\{4\}' | tr '\n' ' '); \
	  [ "$$want" = "$$have" ] || { echo "test_rev5.c's $${p##*:}[] is not rom_bus.pio's $${p%%:*}: $$want"; exit 1; }; done; fi
	$(CC) $(CFLAGS) -o $@ $<

# The adapter's own firmware update (fw_slot.c, link.c's FW_*), on the same stand-ins as test_menu_run.
test_fw: test_fw.c $(COMMON) $(DEPS) $(MENU_RUN_SRC) $(SRC)/fw_slot.c $(SRC)/fw_slot.h $(SRC)/fw_sha256.c $(SRC)/fw_sha256.h $(wildcard $(SRC)/*.h) $(wildcard linkstub/*.h linkstub/*/*.h linkstub/*/*/*.h)
	$(CC) $(CFLAGS) -Ilinkstub -DWIFIROM_SIM -o $@ $< $(COMMON) $(MENU_RUN_SRC) $(SRC)/fw_slot.c $(SRC)/fw_sha256.c

# The boot menu's model: pure logic, on top of the config and the store's names.
test_menu_model: test_menu_model.c $(COMMON) $(DEPS) $(SRC)/menu_model.c $(SRC)/menu_model.h $(SRC)/menu_geometry.h $(SRC)/rom_step.h $(SRC)/rom_listed.h
	$(CC) $(CFLAGS) -o $@ $< $(COMMON) $(SRC)/menu_model.c

# The boot menu's renderer, on top of the model; topaz_fixture.h builds a Topaz in memory.
test_menu_render: test_menu_render.c $(COMMON) $(DEPS) $(SRC)/menu_model.c $(SRC)/menu_model.h $(SRC)/menu_render.c $(SRC)/menu_render.h $(SRC)/menu_font8.h $(SRC)/topaz.c $(SRC)/topaz.h topaz_fixture.h $(SRC)/menu_geometry.h $(SRC)/rom_step.h $(SRC)/rom_listed.h
	$(CC) $(CFLAGS) -o $@ $< $(COMMON) $(SRC)/menu_model.c $(SRC)/menu_render.c $(SRC)/topaz.c

# A look at the screen: `make menu_png && ./menu_png menu.ppm` (add `topaz` for the font read from a generated image).
menu_png: menu_png.c $(COMMON) $(DEPS) $(SRC)/menu_model.c $(SRC)/menu_render.c $(SRC)/topaz.c $(SRC)/menu_font8.h topaz_fixture.h
	$(CC) $(CFLAGS) -o $@ $< $(COMMON) $(SRC)/menu_model.c $(SRC)/menu_render.c $(SRC)/topaz.c

# The renderer as fixtures (menu_fixtures.c): `make fixtures` writes them again after a change to the look.
menu_fixtures: menu_fixtures.c $(COMMON) $(DEPS) $(SRC)/menu_model.c $(SRC)/menu_model.h $(SRC)/menu_render.c $(SRC)/menu_render.h $(SRC)/menu_font8.h $(SRC)/menu_geometry.h
	$(CC) $(CFLAGS) -o $@ $< $(COMMON) $(SRC)/menu_model.c $(SRC)/menu_render.c $(SRC)/topaz.c

fixtures: menu_fixtures
	mkdir -p $(dir $(FIXTURE))
	./menu_fixtures $(FIXTURE)

# The main board builds menu_config.c too, without the adapter's flash: it must compile with no SDK headers at all.
menu_config_pure.o: $(SRC)/menu_config.c $(SRC)/menu_config.h $(SRC)/crc32.h
	$(CC) -std=c11 -Wall -Wextra -Werror -DMENU_CONFIG_NO_FLASH -I$(SRC) -c -o $@ $<

clean:
	rm -rf $(TESTS) menu_png menu_fixtures *.dSYM menu_config_pure.o

.PHONY: test clean fixtures

# romnet.device's pace (rn_link.h is all code: the test must be rebuilt with it)
test_rn_link: $(RN)/rn_link.h
