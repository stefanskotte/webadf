#pragma once
typedef struct stdio_driver { void (*out_chars)(const char *buf, int len); } stdio_driver_t;
