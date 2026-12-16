#pragma once
#include <stdbool.h>

#include "cJSON.h"
#include "lvgl.h"

void ui_settings_open(void);
void ui_settings_close(void);
bool ui_settings_visible(void);
void ui_settings_idle(void); /* nobody touched it for 2 min: close (unless joining) */
void ui_settings_open_wifi(void); /* dev aid (">ui wifi") and deep link */
void ui_settings_scan(const cJSON *msg);         /* {"t":"_scan"} from net_wifi_scan */
void ui_settings_wifi(bool ok, const char *ssid); /* {"t":"_wifi"} from net_wifi_join */
