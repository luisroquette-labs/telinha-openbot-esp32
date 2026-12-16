#pragma once
#include <stdbool.h>
#include <stdint.h>

/* FRAME_TTL_MS of send retries + the bridge's 5 s OpenBot call + margin: giving up sooner
 * shows "Não funcionou" for a reply that arrives, and the retry reaches the agent twice. */
#define SHEET_ACK_TIMEOUT_MS 12000
/* A queued action older than this is dropped unsent: by then the sheet offered "try again",
 * and a late send would make the agent get it twice. */
#define FRAME_TTL_MS 4000

/* True once SHEET_ACK_TIMEOUT_MS passed since `started_ms` (wrap-safe on uint32 ms). */
bool sheet_ack_expired(uint32_t started_ms, uint32_t now_ms);

/* "agora", "há N min", "há N h", "há N d" (pt-BR); empty when created is 0. */
#include <stddef.h>
void age_label(int64_t now, int64_t created, char *out, size_t n);

bool frame_stale(uint32_t queued_ms, uint32_t now_ms);
