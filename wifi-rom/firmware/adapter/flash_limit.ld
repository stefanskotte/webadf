/* Added to romserve's link (CMakeLists.txt) beside the SDK's script. The firmware runs from an A/B slot of the
   partition table (partitions.json, src/fw_slot.h): 480 KB each, the last 4 KB of which stage an update's first sector
   while it is written (FW_IMAGE_MAX = 0x77000). The image is linked at 0x10000000 (the boot ROM maps the booted slot
   there), so it must end at 0x10077000 or below: then it fits either slot with room for the stage, and an install into
   slot A (0x8000) can never reach slot B, nor the boot menu's config and the settings at 0xFC000. */
ASSERT(__flash_binary_end <= 0x10077000, "romserve is larger than FW_IMAGE_MAX (476 KB): it would not fit an A/B slot with its stage sector")
