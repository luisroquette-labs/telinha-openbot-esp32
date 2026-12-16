#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void (*on_text)(const char *json, size_t len);
    void (*on_binary)(const uint8_t *data, size_t len);
    void (*on_link)(bool connected);
} net_handlers_t;

/* Wi-Fi STA + WSS to the bridge (wss://<bridge.host>:8765/, local CA, bearer).
 * Reconnects with backoff_next_ms(); sends {"t":"hello"} on each connect. */
void net_start(const net_handlers_t *h);
/* Queue a JSON frame for the net task (copy; safe from any task). False when the
 * link is down or the queue is full: the caller shows "Não funcionou". */
bool net_enqueue_json(const char *json);
/* Same, for avatar/strip requests: their own queue, always sent after the owner's actions. */
bool net_enqueue_background(const char *json);
/* Wi-Fi from the Desk's settings. Results arrive through on_text as {"t":"_scan","aps":[...]}
 * and {"t":"_wifi","ok":bool,"ssid":...}; a failed join keeps the old network. */
void net_wifi_scan(void);
void net_wifi_join(const char *ssid, const char *pass);
