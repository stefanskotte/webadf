// Host stand-in (test_net_setting): the barrier net_setting.c puts between a seqlock's generation and its fields.
#pragma once
#define __dmb() __sync_synchronize()
