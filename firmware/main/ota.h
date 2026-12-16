#pragma once
#include <stdbool.h>

/* Call once at boot: a freshly updated image that gets no snapshot within VERIFY_WINDOW_US (5 min) rolls back. */
void ota_boot_check(void);
/* First snapshot received: this image works, keep it. */
void ota_mark_good(void);
/* Snapshot offered firmware: download and install it when newer than the running one. */
void ota_offer(const char *version, const char *sha256);
/* LVGL task, about once a second: whether the Desk may download and reboot now. */
void ota_set_quiet(bool quiet);
