#pragma once
#include <stdbool.h>

/* True when cand is a strictly newer "x.y.z" than cur; malformed versions never are. */
bool fw_version_newer(const char *cur, const char *cand);
#include <stdint.h>

/* An installed update may reboot the Desk only when nobody is using it: untouched for a
 * minute (or the screen is off) and not typing or waiting for an ack. */
bool ota_can_restart(uint32_t idle_ms, bool busy, bool screen_off);
