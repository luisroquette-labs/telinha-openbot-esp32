#pragma once
#include <stdbool.h>

typedef struct {
    char ssid[33], pass[65];
} wifi_creds_t;

/* Try new credentials; save them only once they connect. On failure reconnect with the old
 * pair, so a typo on the Desk never strands it offline. */
bool wifi_switch(const wifi_creds_t *next, const wifi_creds_t *old, bool (*connect)(const wifi_creds_t *),
                 void (*save)(const wifi_creds_t *));
