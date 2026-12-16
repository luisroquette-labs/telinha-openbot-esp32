#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avatar_cache.h"
#include "backoff.h"
#include "anim_cache.h"
#include "ui_layout.h"
#include "power.h"
#include "fw_version.h"
#include "reqset.h"
#include "drafts.h"
#include "wifi_switch.h"
#include "../main/avatar_cache.c"
#include "../main/backoff.c"
#include "../main/anim_cache.c"
#include "../main/ui_layout.c"
#include "../main/power.c"
#include "../main/fw_version.c"
#include "../main/reqset.c"
#include "../main/drafts.c"
#include "../main/timeutil.c"
#include "../main/wifi_switch.c"

static int fail(const char *what)
{
    fprintf(stderr, "FAIL: %s\n", what);
    return 1;
}

static int cache_lru(void)
{
    char sha[16];
    uint8_t px[AVATAR_BYTES];
    avatar_cache_reset();
    for (int i = 0; i < AVATAR_CACHE_SLOTS; i++) {
        snprintf(sha, sizeof sha, "%08x", i);
        memset(px, i, sizeof px);
        if (avatar_cache_put(sha, px, sizeof px) != 0) return fail("put");
    }
    if (!avatar_cache_get("00000000")) return fail("first present");      /* refreshes slot 0 */
    snprintf(sha, sizeof sha, "%08x", 999);
    if (avatar_cache_put(sha, px, sizeof px) != 0) return fail("put 49");
    if (avatar_cache_get("00000001")) return fail("oldest (1) not evicted");
    if (!avatar_cache_get("00000000")) return fail("refreshed (0) evicted");
    const avatar_t *a = avatar_cache_get("000003e7");
    if (!a || a->dsc.header.w != AVATAR_PX || a->dsc.data_size != AVATAR_BYTES) return fail("dsc");
    if (avatar_cache_put("short", px, sizeof px - 1) == 0) return fail("bad size accepted");
    return 0;
}

static int cache_replace_same_sha(void)
{
    uint8_t px[AVATAR_BYTES];
    avatar_cache_reset();
    memset(px, 1, sizeof px);
    avatar_cache_put("aaaaaaaa", px, sizeof px);
    memset(px, 2, sizeof px);
    avatar_cache_put("aaaaaaaa", px, sizeof px);
    const avatar_t *a = avatar_cache_get("aaaaaaaa");
    return a && a->px[0] == 2 && avatar_cache_count() == 1 ? 0 : fail("replace");
}

static int backoff(void)
{
    const uint32_t want[] = {1000, 2000, 4000, 8000, 15000, 15000};
    uint32_t v = 0;
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        v = backoff_next_ms(v);
        if (v != want[i]) return fail("sequence");
    }
    return 0;
}

static int anim_lru(void)
{
    static uint8_t strip[ANIM_BYTES];
    anim_cache_reset();
    for (int i = 0; i <= ANIM_CACHE_SLOTS; i++) {
        char sha[9];
        snprintf(sha, sizeof sha, "%08x", i);
        memset(strip, i, sizeof strip);
        if (anim_cache_put(sha, "notify", strip, sizeof strip) != 0) return fail("put");
    }
    if (anim_cache_get("00000000", "notify")) return fail("oldest not evicted");
    const anim_t *a = anim_cache_get("0000000a", "notify");
    if (!a || a->frames[0].header.w != ANIM_PX || a->frames[9].data != a->px + 9 * ANIM_FRAME_BYTES) return fail("frames");
    if (a->srcs[3] != &a->frames[3]) return fail("srcs");
    if (anim_cache_get("0000000a", "thinking")) return fail("state is part of key");
    if (anim_cache_put("short", "notify", strip, sizeof strip) == 0) return fail("bad sha accepted");
    if (anim_cache_put("0000000b", "notify", strip, sizeof strip - 1) == 0) return fail("bad size accepted");
    return 0;
}

static int evicted;
static void on_evict(const char *sha, const char *state)
{
    (void)sha;
    (void)state;
    evicted++;
}

static int anim_pin(void)
{
    static uint8_t strip[ANIM_BYTES];
    anim_cache_reset();
    for (int i = 0; i < ANIM_CACHE_SLOTS; i++) {
        char sha[9];
        snprintf(sha, sizeof sha, "%08x", i);
        memset(strip, i, sizeof strip);
        anim_cache_put(sha, "notify", strip, sizeof strip);
        anim_cache_pin(sha, "notify", true);
    }
    memset(strip, 0xEE, sizeof strip);
    if (anim_cache_put("0000ffff", "notify", strip, sizeof strip) != -2) return fail("all pinned must refuse");
    const anim_t *a = anim_cache_get("00000000", "notify");
    if (!a || a->px[0] != 0) return fail("pinned slot overwritten");
    anim_cache_pin("00000000", "notify", false);
    if (anim_cache_put("0000ffff", "notify", strip, sizeof strip) != 0) return fail("unpinned slot reusable");
    return 0;
}

static int avatar_pin(void)
{
    uint8_t px[AVATAR_BYTES];
    avatar_cache_reset();
    for (int i = 0; i < AVATAR_CACHE_SLOTS; i++) {
        char sha[9];
        snprintf(sha, sizeof sha, "%08x", i);
        avatar_cache_put(sha, px, sizeof px);
        avatar_cache_pin(sha, true);
    }
    return avatar_cache_put("0000ffff", px, sizeof px) == -2 ? 0 : fail("avatar all pinned must refuse");
}

static int evict_cb(void)
{
    static uint8_t strip[ANIM_BYTES];
    uint8_t px[AVATAR_BYTES];
    anim_cache_reset();
    avatar_cache_reset();
    evicted = 0;
    anim_cache_on_evict(on_evict);
    avatar_cache_on_evict(on_evict);
    for (int i = 0; i <= ANIM_CACHE_SLOTS; i++) {
        char sha[9];
        snprintf(sha, sizeof sha, "%08x", i);
        anim_cache_put(sha, "notify", strip, sizeof strip);
    }
    for (int i = 0; i <= AVATAR_CACHE_SLOTS; i++) {
        char sha[9];
        snprintf(sha, sizeof sha, "%08x", i);
        avatar_cache_put(sha, px, sizeof px);
    }
    return evicted == 2 ? 0 : fail("one eviction per cache");
}

static int layout(void)
{
    if (ui_layout_for(0) != UI_CALM) return fail("calm");
    if (ui_layout_for(1) != UI_ONE_COL || ui_layout_for(4) != UI_ONE_COL) return fail("one col");
    if (ui_layout_for(5) != UI_TWO_COL || ui_layout_for(12) != UI_TWO_COL) return fail("two col");
    if (ui_cards_per_col(0) != 0 || ui_cards_per_col(3) != 3) return fail("per col 1");
    if (ui_cards_per_col(5) != 3 || ui_cards_per_col(6) != 3 || ui_cards_per_col(7) != 4) return fail("per col 2");
    return 0;
}

static int power(void)
{
    const int64_t day = 1764633600; /* 2025-12-02 00:00 UTC */
    int64_t utc = day + 2 * 3600;   /* 23:00 local (-03:00) the day before */
    if (power_tick(utc + DESK_TZ_OFFSET_S, 0, 1, true, true) != POWER_NIGHT) return fail("night 23:00");
    if (power_tick(day + 12 * 3600 + DESK_TZ_OFFSET_S, 0, 1, true, true) != POWER_ON) return fail("day 09:00");
    if (power_tick(day + 12 * 3600 + DESK_TZ_OFFSET_S, 600, 0, true, true) != POWER_OFF) return fail("idle off");
    if (power_tick(day + 12 * 3600 + DESK_TZ_OFFSET_S, 599, 0, true, true) != POWER_ON) return fail("not yet idle");
    if (power_tick(day + 12 * 3600 + DESK_TZ_OFFSET_S, 9999, 2, true, true) != POWER_ON) return fail("items keep on");
    if (power_tick(day + 10 * 3600 + DESK_TZ_OFFSET_S, 0, 1, true, true) != POWER_ON) return fail("07:00 is day");
    if (power_tick(day + 9 * 3600 + 59 * 60 + DESK_TZ_OFFSET_S, 0, 1, true, true) != POWER_NIGHT) return fail("06:59 night");
    /* at night an unread reply must not keep the room lit until morning */
    if (power_tick(day + 5 * 3600 + DESK_TZ_OFFSET_S, POWER_IDLE_S, 2, true, true) != POWER_OFF) return fail("night idle: off");
    if (power_tick(day + 5 * 3600 + DESK_TZ_OFFSET_S, 30, 2, true, true) != POWER_NIGHT) return fail("night, just woken");
    if (power_tick(day + 15 * 3600 + DESK_TZ_OFFSET_S, POWER_IDLE_S, 2, true, true) != POWER_ON) return fail("day: items keep on");
    /* the night palette toggle does not decide whether the room sleeps */
    if (power_tick(day + 5 * 3600 + DESK_TZ_OFFSET_S, POWER_IDLE_S, 2, false, true) != POWER_OFF) return fail("no palette: still sleeps");
    if (power_tick(day + 5 * 3600 + DESK_TZ_OFFSET_S, 30, 2, false, true) != POWER_ON) return fail("no palette: awake is ON");
    return 0;
}

static int fw_version_cases(void)
{
    if (!fw_version_newer("0.1.0", "0.2.0")) return fail("0.1.0 < 0.2.0");
    if (!fw_version_newer("0.9.9", "0.10.0")) return fail("0.10.0 > 0.9.9");
    if (fw_version_newer("0.10.0", "0.9.9")) return fail("older");
    if (fw_version_newer("1.2.3", "1.2.3")) return fail("equal");
    if (fw_version_newer("1.2.3", "1.2")) return fail("malformed cand");
    if (fw_version_newer("1.2.3", "1.2.x")) return fail("malformed x");
    if (fw_version_newer("abc", "9.9.9")) return fail("malformed cur");
    if (fw_version_newer("1.2.3", "1.2.3.4")) return fail("trailing");
    /* an installed update rebooted the Desk under the user's finger */
    if (ota_can_restart(5000, false, false)) return fail("touched 5 s ago: wait");
    if (!ota_can_restart(60000, false, false)) return fail("idle 60 s: restart");
    if (ota_can_restart(600000, true, false)) return fail("typing or waiting for an ack: wait");
    if (!ota_can_restart(0, false, true)) return fail("screen off: restart now");
    if (ota_can_restart(0, true, true)) return fail("busy beats screen off");
    return 0;
}

static int panel_cases(void)
{
    /* the owner drags the divider: the chat keeps 224..512 px, snapped to 8 px, saved in 8 px units */
    if (ui_panel_x_for(768) != 768) return fail("default stays");
    if (ui_panel_x_for(100) != 1024 - 512) return fail("chat at most 512 px");
    if (ui_panel_x_for(1000) != 1024 - 224) return fail("chat at least 224 px");
    if (ui_panel_x_for(700) != 696 && ui_panel_x_for(700) != 704) return fail("snapped to 8");
    if (ui_panel_x_for(701) % 8) return fail("always a multiple of 8");
    if (ui_panel_x_from_units(32) != 768) return fail("32 units = 256 px chat");
    if (ui_panel_units(ui_panel_x_from_units(40)) != 40) return fail("round trip");
    if (ui_panel_x_from_units(0) != 768 || ui_panel_x_from_units(255) != 1024 - 512) return fail("bad saved value is clamped");
    return 0;
}

static int reqset_cases(void)
{
    /* forgotten slots were never reused, so after a day de-duplication stopped */
    static reqset_t r;
    char k[16];
    for (int round = 0; round < 50; round++) {
        for (int i = 0; i < REQSET_MAX; i++) {
            snprintf(k, sizeof k, "%04d", round * REQSET_MAX + i);
            if (!reqset_once(&r, k, "")) return fail("new key asks");
            if (reqset_once(&r, k, "")) return fail("same key asks once");
            reqset_forget(&r, k, "");
        }
    }
    if (!reqset_once(&r, "a", "wink") || reqset_once(&r, "a", "wink")) return fail("dedup after many forgets");
    if (!reqset_once(&r, "a", "")) return fail("state is part of the key");
    reqset_clear(&r);
    if (!reqset_once(&r, "a", "wink")) return fail("clear");
    return 0;
}

static int drafts_cases(void)
{
    /* drafts lost across agents, a sent text back as a draft,
     * a failed send lost after switching agents */
    static drafts_t s;
    bool failed;
    char gone[DRAFTS_MAX][64];
    drafts_put(&s, "A", "meio texto A");
    drafts_put(&s, "B", "texto B");
    if (strcmp(drafts_get(&s, "A", 0, &failed), "meio texto A") || failed) return fail("A kept beside B");
    drafts_put(&s, "B", "");
    if (drafts_get(&s, "B", 0, &failed)) return fail("empty forgets B only");
    if (!drafts_get(&s, "A", 0, &failed)) return fail("A still there");
    drafts_sent(&s, "A", "enviado", 1000);
    if (drafts_get(&s, "A", 1000, &failed)) return fail("a reply on its way is not a draft");
    drafts_put(&s, "A", "enviado"); /* panel closed while sending */
    if (!drafts_any(&s, 1000)) return fail("in flight still counts (a reboot would lose it)");
    if (drafts_acked(&s, "A", true, 2000) || drafts_get(&s, "A", 2000, &failed)) return fail("ok forgets it");
    drafts_sent(&s, "A", "falhou", 3000);
    if (!drafts_acked(&s, "A", false, 4000)) return fail("failure reported");
    if (strcmp(drafts_get(&s, "A", 4000, &failed), "falhou") || !failed) return fail("failure brings it back");
    drafts_put(&s, "A", "falhou"); /* closing the panel unchanged keeps the mark */
    if (!drafts_get(&s, "A", 4000, &failed) || !failed) return fail("unchanged text stays marked failed");
    drafts_put(&s, "A", "falhou editado");
    if (drafts_get(&s, "A", 4000, &failed) && failed) return fail("editing clears the failure mark");
    /* new text typed for an agent whose earlier reply is still on its way is a new draft */
    drafts_sent(&s, "D", "primeira", 5000);
    drafts_put(&s, "D", "");
    drafts_put(&s, "D", "primeira");
    if (drafts_get(&s, "D", 5000, &failed)) return fail("same text or empty: still on its way");
    drafts_put(&s, "D", "segunda");
    if (strcmp(drafts_get(&s, "D", 5000, &failed), "segunda") || failed) return fail("new text kept as a draft");
    /* the first reply's failure is still news, and the newer text stays the draft */
    if (!drafts_acked(&s, "D", false, 6000)) return fail("an earlier reply's failure is reported over a newer draft");
    if (strcmp(drafts_get(&s, "D", 6000, &failed), "segunda") || failed) return fail("the newer text stays the draft");
    drafts_sent(&s, "E", "primeira", 7000);
    drafts_put(&s, "E", "segunda");
    if (drafts_tick(&s, 7000 + SHEET_ACK_TIMEOUT_MS, gone) != 1 || strcmp(gone[0], "E")) return fail("its expiry too");
    drafts_sent(&s, "C", "sem ack", 10000);
    if (drafts_get(&s, "C", 10000 + SHEET_ACK_TIMEOUT_MS - 1, &failed)) return fail("still waiting");
    if (strcmp(drafts_get(&s, "C", 10000 + SHEET_ACK_TIMEOUT_MS, &failed), "sem ack") || !failed)
        return fail("no ack in time: back as failed draft");
    if (drafts_acked(&s, "C", true, 30000) || drafts_get(&s, "C", 30000, &failed)) return fail("late ok forgets it");
    /* an expired reply or a failed quick reply is announced even with no panel open */
    static drafts_t q;
    drafts_sent(&q, "T", "digitado", 0);
    drafts_quick_sent(&q, "Q", 0);
    drafts_put(&q, "Q", "rascunho de Q");
    if (drafts_tick(&q, SHEET_ACK_TIMEOUT_MS - 1, gone)) return fail("nothing expired yet");
    if (drafts_tick(&q, SHEET_ACK_TIMEOUT_MS, gone) != 2) return fail("both expired, announced once");
    if (drafts_tick(&q, SHEET_ACK_TIMEOUT_MS + 1, gone)) return fail("never twice");
    if (strcmp(drafts_get(&q, "Q", 0, &failed), "rascunho de Q") || failed) return fail("quick send keeps Q's draft");
    drafts_quick_sent(&q, "Q", 50000);
    if (!drafts_acked(&q, "Q", false, 51000)) return fail("a failed quick reply is news");
    if (strcmp(drafts_get(&q, "Q", 51000, &failed), "rascunho de Q") || failed) return fail("and still keeps the draft");
    drafts_quick_sent(&q, "Q", 60000);
    if (drafts_acked(&q, "Q", true, 61000) || !drafts_get(&q, "Q", 61000, &failed)) return fail("ok quick: draft stays");
    /* a quick reply sent beside a failed typed draft is matched to itself */
    drafts_sent(&q, "M", "falhou antes", 70000);
    drafts_acked(&q, "M", false, 71000);
    drafts_quick_sent(&q, "M", 72000);
    if (!drafts_acked(&q, "M", false, 73000)) return fail("the quick reply's failure is news");
    if (drafts_tick(&q, 72000 + SHEET_ACK_TIMEOUT_MS, gone)) return fail("and is not reported again by expiry");
    drafts_quick_sent(&q, "M", 80000);
    drafts_acked(&q, "M", true, 81000);
    if (!drafts_get(&q, "M", 81000, &failed) || !failed) return fail("its ok keeps the undelivered draft");
    char longtxt[1601];
    memset(longtxt, 'a', 1200);
    memcpy(longtxt + 1200, "\xc3\xa7\xc3\xa3", 4);
    longtxt[1204] = 0;
    drafts_put(&q, "L", longtxt);
    if (strcmp(drafts_get(&q, "L", 0, &failed), longtxt)) return fail("400 characters of UTF-8 fit");
    static drafts_t f;
    drafts_sent(&f, "S", "voando", 0);
    for (int i = 0; i < DRAFTS_MAX + 2; i++) {
        char a[8], t[8];
        snprintf(a, sizeof a, "a%d", i);
        snprintf(t, sizeof t, "t%d", i);
        drafts_put(&f, a, t);
    }
    if (drafts_get(&f, "a0", 0, &failed)) return fail("oldest draft evicted");
    if (!drafts_get(&f, "a5", 0, &failed)) return fail("newest kept");
    if (drafts_acked(&f, "S", false, 1) == false) return fail("a reply on its way is never evicted");
    static drafts_t g;
    drafts_quick_sent(&g, "S", 0);
    for (int i = 0; i < DRAFTS_MAX + 2; i++) {
        char a[8];
        snprintf(a, sizeof a, "b%d", i);
        drafts_put(&g, a, "x");
    }
    if (!drafts_acked(&g, "S", false, 1)) return fail("a quick reply on its way is never evicted");
    return 0;
}

static const char *s_good_pass;
static wifi_creds_t s_saved;
static int s_connects;
static bool fake_connect(const wifi_creds_t *c) { s_connects++; return !strcmp(c->pass, s_good_pass); }
static void fake_save(const wifi_creds_t *c) { s_saved = *c; }

static int wifi_cases(void)
{
    wifi_creds_t old = {"Escritorio", "senha-antiga"}, typo = {"Celular", "errada123"}, ok = {"Celular", "certa1234"};
    s_saved = old;
    s_good_pass = "certa1234";
    if (wifi_switch(&typo, &old, fake_connect, fake_save)) return fail("wrong password accepted");
    if (strcmp(s_saved.ssid, "Escritorio") || s_connects != 2) return fail("old pair not kept/reconnected");
    s_good_pass = "certa1234";
    if (!wifi_switch(&ok, &old, fake_connect, fake_save) || strcmp(s_saved.ssid, "Celular")) return fail("good pair not saved");
    return 0;
}

static int power_settings(void)
{
    const int64_t night = 1764633600 + 2 * 3600 + DESK_TZ_OFFSET_S; /* 23:00 local */
    if (power_tick(night, 0, 1, false, true) != POWER_ON) return fail("night palette off");
    if (power_tick(night, 9999, 0, true, false) != POWER_NIGHT) return fail("sleep off keeps screen on");
    return 0;
}

int main(int argc, char **argv)
{
    const char *t = argc > 1 ? argv[1] : "";
    if (!strcmp(t, "lru")) return cache_lru();
    if (!strcmp(t, "replace")) return cache_replace_same_sha();
    if (!strcmp(t, "backoff")) return backoff();
    if (!strcmp(t, "layout")) return layout();
    if (!strcmp(t, "panel_width")) return panel_cases();
    if (!strcmp(t, "power")) return power();
    if (!strcmp(t, "fw_version")) return fw_version_cases();
    if (!strcmp(t, "reqset")) return reqset_cases();
    if (!strcmp(t, "drafts")) return drafts_cases();
    if (!strcmp(t, "wifi")) return wifi_cases();
    if (!strcmp(t, "power_settings")) return power_settings();
    if (!strcmp(t, "anim")) return anim_lru();
    if (!strcmp(t, "anim_pin")) return anim_pin();
    if (!strcmp(t, "avatar_pin")) return avatar_pin();
    if (!strcmp(t, "evict_cb")) return evict_cb();
    return 3;
}
