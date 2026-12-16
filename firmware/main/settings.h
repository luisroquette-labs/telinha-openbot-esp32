#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Desk-only preferences in NVS ("desk" namespace): ui.night (night palette), ui.sleep (screen
 * off when idle). They never change OpenBot's own settings. */
void settings_load(void); /* in app_main, before the UI */
bool settings_get(const char *key, bool dflt);
/* RAM copies of NVS strings for the UI (loaded at boot; the UI never reads flash). */
const char *settings_text(const char *key); /* "wifi.ssid", "bridge.host" */
void settings_set_text(const char *key, const char *value); /* RAM only: NVS is written by its owner */
void settings_set(const char *key, bool value);
uint8_t settings_get_u8(const char *key, uint8_t dflt);
void settings_set_u8(const char *key, uint8_t value); /* same NVS path as settings_set */
