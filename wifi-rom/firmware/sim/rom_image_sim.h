#pragma once
// The firmware's printf goes through the model, labelled with its adapter.
int wifirom_sim_printf(const char *fmt, ...);
// The model has no A/B firmware slots (fw_slot.c isn't built into it): the link's FW_* answer "unknown command" and
// HELLO reports no slot, as an unpartitioned adapter's do.
#define LINK_NO_FW 1
