#pragma once
// The firmware's printf goes through the model, labelled with its adapter.
int wifirom_sim_printf(const char *fmt, ...);
