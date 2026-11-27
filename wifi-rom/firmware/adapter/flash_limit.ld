/* Added to romserve's link (CMakeLists.txt) beside the SDK's script: the firmware must end below the boot menu's
   config sectors (ROM_MENU_A in src/rom_store.h, 0xFC000 from the start of flash = 0x100FC000 through XIP), or
   flashing it would overwrite the menu config and the settings above it. */
ASSERT(__flash_binary_end <= 0x100FC000, "romserve reaches ROM_MENU_A (0xFC000): the firmware would overwrite the boot menu config and settings")
