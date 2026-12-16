#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Settings in NVS ("desk"): wifi.ssid, wifi.pass, bridge.host, bridge.token, and optionally
 * bridge.tls ("local": our CA, default; "public": CA bundle, e.g. behind a tunnel) and bridge.port.
 * Set over the UART console with lines ">key=value"; ">reboot" restarts. */
bool provision_get(const char *key, char *out, size_t n);
/* 0 when value is acceptable for key, -1 otherwise (unknown key, length, charset, CR/LF).
 * NVS is not encrypted: that needs flash encryption, whose eFuses are irreversible. */
int provision_validate(const char *key, const char *value);
/* Validated write to NVS; false when invalid or the write failed. */
bool provision_set(const char *key, const char *value);
bool provision_ready(void);
void provision_console_start(void);
