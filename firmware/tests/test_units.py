"""Host tests for the firmware's pure units (run: python3 -m unittest discover -s tests)."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CJSON = ROOT / "managed_components/espressif__cjson/cJSON"
CC = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
      "-I", str(ROOT / "tests/fakes"), "-I", str(ROOT / "main")]


def build(harness, out, extra=()):
    r = subprocess.run([*CC, *extra, str(ROOT / "tests" / harness), "-o", str(out)], capture_output=True, text=True)
    if r.returncode:
        raise AssertionError(r.stderr)


class Units(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.exio = Path(cls.tmp.name) / "exio"
        cls.units = Path(cls.tmp.name) / "units"
        build("exio_harness.c", cls.exio)
        build("units_harness.c", cls.units)
        if not (CJSON / "cJSON.c").exists():
            raise AssertionError("cJSON source missing: run idf.py build once (fetches managed_components)")
        cls.ws = Path(cls.tmp.name) / "ws"
        build("ws_harness.c", cls.ws)
        cls.inbox = Path(cls.tmp.name) / "inbox"
        build("inbox_harness.c", cls.inbox)
        cls.model = Path(cls.tmp.name) / "model"
        build("model_harness.c", cls.model, ["-I", str(CJSON), str(CJSON / "cJSON.c")])

    def run_case(self, binary, name):
        r = subprocess.run([str(binary), name], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_exio_init_writes_mode_then_idle(self):
        self.run_case(self.exio, "init")

    def test_exio_backlight_on_is_0x5E(self):
        self.run_case(self.exio, "backlight")

    def test_exio_usb_can_sel_never_set(self):
        self.run_case(self.exio, "usbsel")

    def test_exio_touch_reset_pulses_bit1(self):
        self.run_case(self.exio, "touchreset")

    def test_avatar_cache_lru(self):
        self.run_case(self.units, "lru")

    def test_avatar_cache_replace_same_sha(self):
        self.run_case(self.units, "replace")

    def test_anim_cache_lru_and_frames(self):
        self.run_case(self.units, "anim")

    def test_ws_reconnect_backoff(self):
        self.run_case(self.units, "backoff")

    def test_model_parse_valid(self):
        self.run_case(self.model, "valid")

    def test_model_caps_and_orders(self):
        self.run_case(self.model, "caps")

    def test_model_rejects_missing_t(self):
        self.run_case(self.model, "rejects")

    def test_utf8_preview_kept_valid(self):
        self.run_case(self.model, "utf8")

    def test_inbox_snapshot_latest_wins(self):
        self.run_case(self.inbox, "")

    def test_ws_text_single_frame(self):
        self.run_case(self.ws, "text")

    def test_ws_binary_three_fragments(self):
        self.run_case(self.ws, "frag")

    def test_ws_continuation_never_resets(self):
        self.run_case(self.ws, "cont")

    def test_ws_oversize_dropped_then_recovers(self):
        self.run_case(self.ws, "oversize")

    def test_ack_expiry(self):
        self.run_case(self.ws, "ack")

    def test_anim_pin_never_evicted(self):
        self.run_case(self.units, "anim_pin")

    def test_avatar_pin_never_evicted(self):
        self.run_case(self.units, "avatar_pin")

    def test_evict_callback_fires(self):
        self.run_case(self.units, "evict_cb")

    def test_age_label_cases(self):
        self.run_case(self.ws, "age")

    def test_dismiss_set_keeps_last_16(self):
        self.run_case(self.ws, "idset")

    def test_model_parses_status(self):
        self.run_case(self.model, "status")

    def test_fonts_have_fallback_and_ranges(self):
        import glob, re
        files = glob.glob(os.path.join(ROOT, "main", "fonts", "inter_*.c"))
        self.assertEqual(len(files), 8)
        for f in files:
            src = open(f, encoding="utf-8").read()
            self.assertTrue(".fallback = &lv_font_montserrat_20" in src, f"{f} lacks fallback")
            ranges = [(int(s), int(s) + int(n)) for s, n in
                      re.findall(r"\.range_start = (\d+), \.range_length = (\d+)", src)]
            for cp in (0x2014, 0x00E7, 0x2193):
                self.assertTrue(any(a <= cp < b for a, b in ranges), f"{f} lacks U+{cp:04X}")

    def test_ptbr_keyboard_layers(self):
        kb = Path(self.tmp.name) / "kb"
        build("kb_harness.c", kb)
        r = subprocess.run([str(kb)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def _prov(self, case):
        b = Path(self.tmp.name) / "prov"
        if not b.exists():
            build("provision_harness.c", b)
        self.run_case(b, case)

    def test_validate_rejects_crlf(self):
        self._prov("crlf")

    def test_validate_ssid_33(self):
        self._prov("ssid33")

    def test_validate_token_charset(self):
        self._prov("token")

    def test_validate_ok(self):
        self._prov("ok")

    def test_layout_mode(self):
        self.run_case(self.units, "layout")

    def test_power_cases(self):
        self.run_case(self.units, "power")

    def test_validate_tls_values(self):
        self._prov("tls")

    def test_fw_version_cases(self):
        self.run_case(self.units, "fw_version")

    def test_ota_confirm_runs_off_the_psram_stack(self):
        # ota_mark_good() wrote otadata from the LVGL task (stack in PSRAM) ->
        # assert s_task_stack_is_sane_when_cache_frozen, and every update rolled back.
        import re
        src = (ROOT / "main" / "ota.c").read_text()
        body = src[src.index("void ota_mark_good(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertNotIn("esp_ota_mark_app_valid_cancel_rollback", body)
        self.assertRegex(src, r"static void confirm_cb\(void \*arg\)\s*\{[^}]*esp_ota_mark_app_valid_cancel_rollback")

    def test_frame_stale_before_ack_timeout(self):
        self.run_case(self.ws, "stale")

    def test_review_fixes_in_source(self):
        net = (ROOT / "main" / "net.c").read_text()
        self.assertIn("frame_stale(", net)            # finding 1: stale frames dropped
        self.assertIn("drain_out()", net)             # finding 1: queue cleared on link down
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        for fn in ("on_quick", "on_decide", "on_option"):  # finding 2: no double send while waiting
            body = sheet[sheet.index(f"static void {fn}(lv_event_t *e)"):]
            self.assertIn("if (s_waiting) return;", body[:body.index("\n}\n")], fn)
        ota = (ROOT / "main" / "ota.c").read_text()
        self.assertIn("#define VERIFY_WINDOW_US (300LL", ota)  # finding 4: outage-tolerant window
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertIn("void ui_render_failed(", ui)   # finding 5: lost renders can be asked again

    def test_ota_fetches_from_firmware_port(self):
        # the websocket port aborts large HTTP responses after 10 s: firmware lives on 8767
        self.assertIn('"8767"', (ROOT / "main" / "ota.c").read_text())

    def test_ota_download_resumes(self):
        # an internet download dropped at 1.46/1.65 MB (errno 128) and started over
        src = (ROOT / "main" / "ota.c").read_text()
        self.assertIn('"Range"', src)
        self.assertIn("OTA_ATTEMPTS", src)

    def test_ota_streams_to_flash(self):
        # REGRESSION: the image went into a 1.6 MB PSRAM buffer that needed a 2.1 MB free
        # block; once the mascot caches filled (largest block 966 KB) every update failed forever
        src = (ROOT / "main" / "ota.c").read_text()
        dl = src[src.index("static bool download("):]
        dl = dl[:dl.index("\n}\n")]
        self.assertNotIn("heap_caps_malloc(len", dl)
        self.assertNotIn("heap_caps_get_largest_free_block", dl)
        loop = dl[dl.index("esp_http_client_read("):]
        self.assertIn("esp_ota_write(", loop[:400])                                       # written as received
        self.assertIn("psa_hash_update(", loop[:400])                                     # hashed as received
        self.assertIn("esp_ota_abort(", dl)                                               # a bad image never boots

    def test_view_hash_ignores_rev(self):
        self.run_case(self.model, "view_hash")

    def test_real_openbot_ids_fit(self):
        self.run_case(self.model, "real_ids")

    def test_chat_parse(self):
        self.run_case(self.model, "chat_parse")

    def test_panel_follows_items(self):
        self.run_case(self.model, "panel")

    def test_finished_notice(self):
        self.run_case(self.model, "finished")

    def test_wifi_wrong_password_keeps_old(self):
        self.run_case(self.units, "wifi")

    def test_night_and_sleep_settings(self):
        self.run_case(self.units, "power_settings")

    def test_flash_access_stays_off_psram_stacks(self):
        # NVS touches flash with the cache frozen: never from a PSRAM-stack task (LVGL, *WithCaps)
        net = (ROOT / "main" / "net.c").read_text()
        self.assertNotRegex(net, r"xTaskCreateWithCaps\(wifi_ops_task")
        st = (ROOT / "main" / "settings.c").read_text()
        body = st[st.index("void settings_set("):]
        body = body[:body.index("\n}\n")]
        self.assertNotIn("nvs_set_u8", body)  # writes happen in the esp_timer callback
        self.assertIn("void settings_load(void)", st)

    def test_wifi_config_applied_after_disconnect(self):
        # set_config during a connect attempt was refused and the
        # wrong password stayed, so returning to the old network failed (reason 15 forever)
        net = (ROOT / "main" / "net.c").read_text()
        body = net[net.index("static bool wifi_connect_with("):]
        body = body[:body.index("\n}\n")]
        self.assertLess(body.index("esp_wifi_disconnect()"), body.index("esp_wifi_set_config("))

    def test_v2_review_fixes(self):
        ui_settings = (ROOT / "main" / "ui_settings.c").read_text()
        self.assertNotIn("provision_get(", ui_settings)            # 1: no NVS read on the LVGL task
        net = (ROOT / "main" / "net.c").read_text()
        scan = net[net.index("static void wifi_scan_post("):]
        scan = scan[:scan.index("\n}\n")]
        self.assertIn("esp_timer_stop(s_reconnect)", scan)        # 2: scan works while offline
        self.assertIn("on_pass_tap", ui_settings)                  # 3: keyboard reopens on the field
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertIn("ui_sheet_busy()", ui)                       # 4: no panel rebuild mid-typing
        self.assertIn("ui_sheet_rebind(", ui)                      # 5: panel face follows its agent

    def test_crash_evidence_survives_reboot(self):
        # the Desk rebooted on the first taps of the day and nothing was left to read
        parts = (ROOT / "partitions.csv").read_text()
        self.assertRegex(parts, r"coredump,\s*data,\s*coredump,")
        cfg = (ROOT / "sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y", cfg)
        self.assertNotIn("DATA_FORMAT_ELF", cfg)   # not a Kconfig symbol in IDF 6.0
        self.assertNotIn("CHECKSUM_SHA256", cfg)
        diag = (ROOT / "main" / "diag.c").read_text()
        body = diag[diag.index("void diag_boot(void)"):]
        body = body[:body.index("\n}\n")]
        # a dump stays in flash: only a crash reset may report it, and it is erased once kept
        self.assertLess(body.index("ESP_RST_PANIC"), body.index("esp_core_dump_get_summary("))
        self.assertLess(body.index("esp_core_dump_get_summary("), body.index("esp_core_dump_image_erase()"))
        self.assertIn("corrupted", body)
        self.assertIn("ESP_RST_BROWNOUT", body)    # a power dip leaves no dump: name it
        self.assertIn("nvs_set_str", body)         # the reason survives the next reboots
        self.assertIn("diag_boot();", (ROOT / "main" / "main.c").read_text())
        ui = (ROOT / "main" / "ui_settings.c").read_text()
        self.assertIn("diag_last()", ui)           # readable on the Desk without a cable

    def test_drafts_per_agent_and_in_flight(self):
        self.run_case(self.units, "drafts")

    def test_last_crash_can_be_cleared(self):
        st = (ROOT / "main" / "ui_settings.c").read_text()
        self.assertIn('row(g, "Última queda", "Limpar", on_clear_crash, NULL)', st)       # the owner clears it on screen
        diag = (ROOT / "main" / "diag.c").read_text()
        dc = diag[diag.index("void diag_clear(void)"):]
        dc = dc[:dc.index("\n}\n")]
        self.assertIn("esp_timer_start_once", dc)                                       # flash only from the timer task
        self.assertNotIn("nvs_", dc)

    def test_panel_width_clamp_and_snap(self):
        self.run_case(self.units, "panel_width")

    def test_resizable_panel_in_source(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        self.assertIn("LV_EVENT_PRESSING", sheet)                                       # the divider follows the finger
        self.assertIn('settings_set_u8("ui.panel"', sheet)                               # and the width is kept
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertNotIn("#define PANEL_X 768", ui)                                      # the list follows the panel
        self.assertIn("void ui_panel_moved(void)", ui)
        rf = sheet[sheet.index("void ui_sheet_reflow(void)"):]
        self.assertIn("s_waiting", rf[:rf.index("\n}\n")])                               # no rebuild while a send waits
        aw = sheet[sheet.index("static void ack_watch("):]
        self.assertIn("s_reflow_pending", aw[:aw.index("\n}\n")])
        pm = ui[ui.index("void ui_panel_moved(void)"):]
        self.assertIn("s_boot_gear", pm[:pm.index("\n}\n")])
        nt = ui[ui.index("static void notice(const char *msg, uint32_t color)\n{"):]
        nt = nt[:nt.index("\n}\n")]
        self.assertGreater(nt.index("lv_obj_set_style_max_width(s_notice"), nt.index("    }\n"))  # widths follow the panel
        st = (ROOT / "main" / "settings.c").read_text()
        self.assertIn('"ui.panel"', st)

    def test_hello_reports_memory_and_panel_slides(self):
        net = (ROOT / "main" / "net.c").read_text()
        hc = net[net.index("case WEBSOCKET_EVENT_CONNECTED"):net.index("case WEBSOCKET_EVENT_DISCONNECTED")]
        self.assertIn("MALLOC_CAP_SPIRAM", hc)                                          # sizing the mascots needs real numbers
        self.assertIn("esp_reset_reason()", hc)
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        show = sheet[sheet.index("void ui_sheet_show("):]
        self.assertIn("slide_in(", show[:show.index("\n}\n")])                          # the panel slides in

    def test_gfx2_mascots(self):
        # RGB565A8 (3 bytes/px, lossless on the 565 renders) and 16 frames at 75 ms
        ah = (ROOT / "main" / "anim_cache.h").read_text()
        self.assertIn("#define ANIM_FRAMES 16", ah)
        self.assertIn("#define ANIM_FRAME_BYTES (ANIM_PX * ANIM_PX * 3)", ah)
        for f in ("anim_cache.c", "avatar_cache.c"):
            self.assertIn("LV_COLOR_FORMAT_RGB565A8", (ROOT / "main" / f).read_text(), f)
        self.assertIn("#define AVATAR_BYTES (AVATAR_PX * AVATAR_PX * 3)", (ROOT / "main" / "avatar_cache.h").read_text())
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertNotIn("ANIM_FRAMES * 120", ui)
        net = (ROOT / "main" / "net.c").read_text()
        self.assertIn('\\"gfx\\":2', net)                                                  # asks the bridge for this format

    def test_mascot_winks_when_a_reply_is_sent(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        ack = sheet[sheet.index("void ui_sheet_ack("):]
        ack = ack[:ack.index("\n}\n")]
        self.assertLess(ack.index('"Enviado."'), ack.index("ui_sheet_face_wink()"))     # a small thanks from the agent
        ui = (ROOT / "main" / "ui.c").read_text()
        fw = ui[ui.index("void ui_sheet_face_wink(void)"):]
        self.assertIn("play_wink(&s_sheet_face)", fw[:fw.index("\n}\n")])

    def test_ota_quiet_counts_only_real_touches(self):
        # REGRESSION: a new item wakes the screen with lv_display_trigger_activity(); counting that as
        # use kept a busy crew's Desk "in use" forever, so the update never installed
        main = (ROOT / "main" / "main.c").read_text()
        qt = main[main.index("static void quiet_tick("):]
        qt = qt[:qt.index("\n}\n")]
        self.assertNotIn("lv_display_get_inactive_time", qt)
        self.assertIn("board_touch_idle_ms()", qt)
        board = (ROOT / "main" / "board.c").read_text()
        tr = board[board.index("static void touch_read("):]
        self.assertIn("s_last_touch = lv_tick_get()", tr[:tr.index("\n}\n")])
        ui = (ROOT / "main" / "ui.c").read_text()
        pt = ui[ui.index("static void power_timer("):]
        pt = pt[:pt.index("\n}\n")]
        self.assertIn("board_touch_idle_ms() >= 60000) ui_sheet_keyboard_away()", pt)   # same stream kept them open
        self.assertIn("board_touch_idle_ms() >= 120000) ui_settings_idle()", pt)

    def test_playful_mascots(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        def body(sig):
            b = ui[ui.index(sig):]
            return b[:b.index("\n}\n")]
        self.assertIn("hop(f->box, 0)", body("static void face_tapped("))                 # a tap: wink and a jump
        render = body("void ui_render(")
        self.assertIn("celebrate()", render)                                              # inbox reaches zero
        self.assertIn("prev_open > 0 && open_items() == 0", render)
        self.assertIn("wave()", body("static void celebrate("))
        self.assertIn("hop(s_faces[i].box", body("static void wave("))
        rs = body("static const char *rest_state(")
        self.assertIn('"asleep"', rs)                                                     # night: they sleep
        self.assertIn("s_n_asleep >= MAX_ASLEEP) return \"\"", rs)       # capped: strip memory stays free for the night OTA
        self.assertIn("rest_state(a)", ui)
        pt = body("static void power_timer(")
        self.assertIn("ui_invalidate()", pt[pt.index("s_power = p;"):])                  # night flips the faces

    def test_confetti_welcome_and_arrival_hops(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        def body(sig):
            b = ui[ui.index(sig):]
            return b[:b.index("\n}\n")]
        self.assertIn("confetti()", body("static void celebrate("))                       # inbox zero: confetti too
        conf = body("static void confetti(")
        self.assertIn("lv_layer_top()", conf)
        self.assertIn("lv_obj_delete_async", ui[ui.index("static void confetti_done("):])  # pieces never pile up
        pt = body("static void power_timer(")
        self.assertIn("wave()", pt)                                                       # a touch wakes the crew
        self.assertIn("board_touch_idle_ms() < 3000", pt)
        self.assertIn("hop(f->box, 300)", ui)                                             # a new item's agent jumps

    def test_alive_mascots(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        def body(sig):
            b = ui[ui.index(sig):]
            return b[:b.index("\n}\n")]
        alive = body("static void alive_tick(")
        self.assertIn("s_power != POWER_ON", alive)                                       # never at night or off
        self.assertIn("board_touch_idle_ms()", alive)                                     # not while you use it
        self.assertIn("play_wink(", alive)
        self.assertIn("lv_timer_create(alive_tick", ui)
        self.assertIn("lv_obj_set_style_transform_rotation", ui[ui.index("static void spin_r("):][:120])
        self.assertIn("spin_r", body("static void spin("))
        self.assertIn("lv_anim_set_completed_cb(&a, spin_done)", body("static void spin("))  # no lasting transform layer
        self.assertIn('anim_cache_get(f->agent->avatar, "wink")', alive)                 # no strip churn
        self.assertIn("LV_EVENT_LONG_PRESSED", ui)                                        # long press: a spin

    def test_daily_score_shake_and_good_morning(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        def body(sig):
            b = ui[ui.index(sig):]
            return b[:b.index("\n}\n")]
        sent = body("void ui_sent(bool ok)")
        self.assertIn("confetti()", sent)                                                 # a milestone celebrates
        self.assertIn("shake(", sent)                                                     # a failure: no, no
        sh = body("static void shake(")
        self.assertIn("lv_anim_set_values(&a, 0, 6)", sh)                                 # REGRESSION: no 6 px jump
        self.assertIn("lv_anim_set_completed_cb(&a, shake_done)", sh)                     # and back on center
        self.assertIn("local_day()", sent)                                                # the score restarts daily
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        ack = sheet[sheet.index("void ui_sheet_ack("):]
        ack = ack[:ack.index("\n}\n")]
        self.assertLess(ack.index("if (!mine) return;"), ack.index("ui_sent(ok)"))       # only this panel's sends
        pt = body("static void power_timer(")
        self.assertIn('"Bom dia!"', pt)

    def test_request_set_reuses_slots(self):
        self.run_case(self.units, "reqset")

    def test_untitled_folder_is_not_a_section(self):
        self.run_case(self.model, "unfiled")

    def test_pending_total_parsed(self):
        self.run_case(self.model, "total")
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertIn("s_model.pending_total", ui)                                       # the header counts past the 8 shown

    def test_truncated_questions_flagged(self):
        self.run_case(self.model, "truncated")

    def test_review_r20_fixes_in_source(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        bt = sheet[sheet.index("static lv_obj_t *button("):]
        bt = bt[:bt.index("\n}\n")]
        self.assertIn("LV_LABEL_LONG_MODE_WRAP", bt)                                     # long options wrap, never clipped
        self.assertIn("lv_obj_set_style_min_height(b, BTN_H", bt)
        nt = sheet[sheet.index("s_note = label(card"):]
        self.assertIn("LV_LABEL_LONG_MODE_WRAP", nt[:300])                               # warnings wrap in the 256 px panel
        self.assertNotIn("Pruned to the ids", (ROOT / "main" / "idset.h").read_text())   # comments match the code
        self.assertNotIn("within 60 s", (ROOT / "main" / "ota.h").read_text())

    def test_review_r19_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        for fn in ("row_clicked", "pinned_clicked"):
            b = ui[ui.index(f"static void {fn}("):]
            self.assertIn("tapped_item_for(", b[:b.index("\n}\n")], fn)               # a tap reaches a set-aside item
        rr = ui[ui.index("void ui_render(const desk_model_t *m)"):]
        self.assertIn("].created < prev_now", rr[:rr.index("memcpy(s_seen")])           # old items are not "new"
        self.assertIn("int64_t prev_now = first ? 0 : s_model.now;", rr)
        self.assertNotIn("ui_dismiss_prune(", rr)                                       # "Mais tarde" survives a gap
        net = (ROOT / "main" / "net.c").read_text()
        eq = net[net.index("static bool enqueue("):]
        self.assertIn("s_taps", eq[:eq.index("\n}\n")])                                 # taps have their own queue, in order
        self.assertNotIn("xQueueSendToFront(", net)
        nt = net[net.index("static void net_task(void *arg)"):]
        self.assertLess(nt.index("xQueueReceive(s_taps"), nt.index("xQueueReceive(s_out"))  # drained first
        self.assertIn("lv_tick_get() - NOTIFY_MS", rr[:rr.index("memcpy(s_seen")])        # an old item is already past notify
        self.assertIn("esp_app_get_description()->version", net[net.index("case WEBSOCKET_EVENT_CONNECTED"):])

    def test_review_r18_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        gr = ui[ui.index("static int grid("):]
        self.assertIn('"Outros"', gr[:gr.index("\n}\n")])                                 # loose agents get a heading
        self.assertIn("failed_notice(", ui)                                              # a failed run is told
        nt = ui[ui.index("static void notice(const char *msg, uint32_t color)\n{"):]
        self.assertIn("POWER_NIGHT", nt[:nt.index("\n}\n")])                             # the capsule dims at night
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        self.assertIn("!item->truncated", sheet)                                         # cut questions go to the computer

    def test_review_r17_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        rr = ui[ui.index("void ui_render(const desk_model_t *m)"):]
        self.assertIn("reply_seen_ms(", rr[:rr.index("memcpy(s_seen")])                  # a reply's next message is not "new"
        rs = ui[ui.index("static uint32_t reply_seen_ms("):]
        rs = rs[:rs.index("\n}\n")]
        self.assertIn("i < s_n_seen_window", rs)                                         # only from the last snapshot
        self.assertIn("!ui_dismissed(s_seen[i].id)", rs)                                 # "Mais tarde" then a new message alerts

    def test_review_r16_fixes_in_source(self):
        main = (ROOT / "main" / "main.c").read_text()
        sn = main[main.index('if (!strcmp(kind, "snapshot"))'):]
        self.assertIn("snapshot_clock(s_next.now)", sn[:sn.index("} else if")])        # a resent snapshot never turns time back
        tk = main[main.index('!strcmp(kind, "tick")'):]
        self.assertIn("s_clock_live = true;", tk[:tk.index("} else if")])
        ui = (ROOT / "main" / "ui.c").read_text()
        pt = ui[ui.index("static void power_timer("):]
        pt = pt[:pt.index("\n}\n")]
        self.assertIn("desk_clock_live()", pt)                                           # a dark reboot waits for the true time
        self.assertIn("lv_obj_set_style_opa(s_banner", pt)                              # night dims the banner and pill too
        self.assertIn("lv_obj_set_style_opa(s_link", pt)

    def test_review_r15_fixes_in_source(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        df = sheet[sheet.index("static void decision_failed(int i)"):]
        self.assertIn("s_waiting &&", df[:df.index("\n}\n")])                           # a reopened, idle panel still hears it
        st = (ROOT / "main" / "ui_settings.c").read_text()
        oj = st[st.index("static void on_join("):]
        self.assertIn("s_joining) return;", oj[:oj.index("\n}\n")])                     # one join at a time
        pt = st[st.index("static void on_pass_tap("):]
        self.assertIn("s_joining", pt[:pt.index("\n}\n")])

    def test_review_r14_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        bg = ui[ui.index("s_boot_gear = gear_button(scr);"):]
        self.assertIn("PANEL_X - MARGIN - 48", bg[:300])                               # the boot gear is not under the panel
        self.assertIn("ui_panel_dim(", ui[ui.index("static void power_timer("):])      # night dims the panel too
        rr = ui[ui.index("void ui_render(const desk_model_t *m)"):]
        self.assertIn("if (fresh >= 0 && !first) lv_display_trigger_activity(NULL);", rr)  # a new item wakes the night, a reboot does not
        bd = ui[ui.index("void ui_boot_dark(void)"):]
        self.assertIn("s_power = POWER_OFF", bd[:bd.index("\n}\n")])
        main = (ROOT / "main" / "main.c").read_text()
        self.assertIn("ESP_RST_POWERON", main)                                         # any unplanned reboot starts dark
        self.assertIn("if (!dark) board_backlight(true);", main)                       # and never flashes on first

    def test_review_r13_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertIn("s_seen[SEEN_MAX]", ui)                                          # ids outside the window keep their age
        rr = ui[ui.index("void ui_render(const desk_model_t *m)"):]
        self.assertIn("absent ids keep their age", rr[:rr.index("memcpy(s_seen")])
        self.assertIn("void ui_bridge_alive(void)", ui)                                # 'atualizado há' from the last live tick
        pt = ui[ui.index("static void power_timer("):]
        self.assertIn("s_boot_dark", pt[:pt.index("\n}\n")])                           # a night reboot stays dark
        main = (ROOT / "main" / "main.c").read_text()
        lk = main[main.index('!strcmp(kind, "_link")'):]
        self.assertIn('ui_status(up ? "Conectando…"', lk[:lk.index("} else if")])           # link back, no stale "Sem conexão"
        self.assertIn("ui_bridge_alive();", main[main.index('!strcmp(kind, "tick")'):])
        self.assertIn("ui_boot_dark(", main)

    def test_review_r12_fixes_in_source(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        ack = sheet[sheet.index("void ui_sheet_ack("):]
        ack = ack[:ack.index("\n}\n")]
        self.assertLess(ack.index("replied_ack("), ack.index("if (!ui_sheet_open(NULL)) return;"))  # answered reply leaves the list
        ui = (ROOT / "main" / "ui.c").read_text()
        pf = ui[ui.index("static void panel_follow("):]
        pf = pf[:pf.index("\n}\n")]
        self.assertIn("s_model.items[fresh]", pf)                                       # the new item opens, not an old one

    def test_review_r11_fixes_in_source(self):
        net = (ROOT / "main" / "net.c").read_text()
        ev = net[net.index("static void ws_event("):]
        self.assertIn("case WEBSOCKET_EVENT_CLOSED:", ev[:ev.index("case WEBSOCKET_EVENT_DATA")])  # a bridge restart reconnects
        ui = (ROOT / "main" / "ui.c").read_text()
        nt = ui[ui.index("static void notice(const char *msg, uint32_t color)\n{"):]
        nt = nt[:nt.index("\n}\n")]
        self.assertIn("lv_obj_set_style_max_width(s_notice", nt)                       # long names stay on screen
        self.assertIn("lv_obj_set_height(l, lv_font_get_line_height(", nt)            # one line, so DOTS can cut it
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        self.assertNotIn("Isso já foi respondido ou expirou.", sheet)                   # a failed call is not "done"

    def test_items_of_unlisted_agents_dropped(self):
        self.run_case(self.model, "orphans")

    def test_review_r10_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        nt = ui[ui.index("static void notice(const char *msg, uint32_t color)\n{"):]
        self.assertIn("lv_obj_move_foreground(s_notice);", nt[:nt.index("\n}\n")])     # above keyboards and Settings
        self.assertIn("&lv_keyboard_class", nt[:nt.index("\n}\n")])                   # and above an open keyboard's keys
        lk = ui[ui.index("void ui_link("):]
        lk = lk[:lk.index("\n}\n")]
        self.assertIn("lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);", lk)              # a stale bridge hint never covers the pill
        self.assertIn("lv_obj_move_foreground(s_link);", lk)
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        self.assertIn("lv_obj_add_event_cb(s_ta, on_write, LV_EVENT_CLICKED, NULL);", sheet)  # tapping the draft reopens the keyboard

    def test_review_r9_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        bx = ui[ui.index("static lv_obj_t *box(lv_obj_t *parent)"):]
        self.assertIn("LV_OBJ_FLAG_CLICKABLE", bx[:bx.index("\n}\n")])               # badges/fade/capsules never eat taps
        self.assertIn("lv_obj_add_flag(s_list, LV_OBJ_FLAG_CLICKABLE)", ui)           # the list still scrolls from empty space
        rd = ui[ui.index("    lv_obj_move_foreground(s_fade);"):]
        self.assertIn("lv_obj_move_foreground(s_banner);", rd[:300])                  # the bridge warning stays on top
        pt = ui[ui.index("static void power_timer("):]
        self.assertLess(pt.index("board_backlight_retry()"), pt.index("if (p == s_power) return;"))  # a failed switch is retried
        self.assertIn("ui_alert(t)", ui[ui.index("void ui_reply_failed("):])          # failures do not look like success
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        self.assertIn("decision_for(item_id)", sheet[sheet.index("void ui_sheet_ack("):])
        self.assertIn("s_decisions[DECISIONS_MAX]", sheet)                             # a second decision keeps the first
        td = sheet[sheet.index("static void track_decision("):]
        self.assertIn("decision_for(s_id)", td[:td.index("\n}\n")])                   # one slot per item        # a decision's failure is told after a switch

    def test_review_r8_fixes_in_source(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        close = sheet[sheet.index("void ui_sheet_close(void)"):]
        self.assertIn("s_sent_typed = s_sent_quick = false;", close[:close.index("\n}\n")])  # reopened panel keeps its text
        self.assertIn("lv_timer_create(drafts_watch, 1000, NULL);", sheet)              # expired replies are announced
        oq = sheet[sheet.index("static void on_quick("):]
        self.assertIn("drafts_quick_sent(", oq[:oq.index("\n}\n")])                     # quick replies are tracked too
        ch = sheet[sheet.index("void ui_sheet_chat("):]
        self.assertIn("typing ? s_ta : s_actions", ch[:ch.index("\n}\n")])             # typing stays in view

    def test_review_r7_fixes_in_source(self):
        board = (ROOT / "main" / "board.c").read_text()
        tr = board[board.index("static void touch_read("):]
        tr = tr[:tr.index("\n}\n")]
        self.assertLess(tr.index("esp_lcd_touch_read_data("), tr.index("data->state = LV_INDEV_STATE_RELEASED"))
        self.assertIn("++s_touch_fails <= 3", tr)                                      # a dead controller ends the press  # an I2C hiccup is not a release

    def test_review_r6_fixes_in_source(self):
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        ack = sheet[sheet.index("void ui_sheet_ack("):]
        ack = ack[:ack.index("\n}\n")]
        self.assertIn("drafts_acked(&s_drafts, item_id, ok,", ack)                    # replies tracked after the panel moved
        self.assertIn("reply_failed(item_id)", ack)                                   # a lost reply is announced
        ow = sheet[sheet.index("static void on_write("):]
        self.assertIn("if (!s_ta || s_waiting) return;", ow[:ow.index("\n}\n")])       # no typing over a pending send
        hd = sheet[sheet.index("bool ui_sheet_has_draft("):]
        self.assertIn("drafts_any(", hd[:hd.index("\n}\n")])                           # a kept draft holds OTA too
        self.assertIn("answerable", sheet)                                             # option-less questions say where to answer
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertIn("char working[sizeof a->preview + 32];", ui)                     # the whole preview fits
        rb = ui[ui.index("void ui_render(const desk_model_t *m)"):]
        self.assertEqual(rb[:rb.index("\n}\n")].count("s_last_snapshot = desk_now();"), 1)  # bridge snapshots only
        nb = ui[ui.index("    if (m != &s_pending) {"):]
        self.assertIn("s_last_snapshot = desk_now();", nb[:nb.index("\n    }\n")])

    def test_review_r5_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        mi = ui[ui.index("static lv_obj_t *mascot_in("):]
        self.assertNotIn("anim_cache_get(", mi[:mi.index("\n}\n")])                  # cached strips also count
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        close = sheet[sheet.index("void ui_sheet_close(void)"):]
        close = close[:close.index("\n}\n")]
        self.assertIn("drafts_put(&s_drafts, s_agent,", close)                         # drafts live per agent (drafts.c)
        ack = sheet[sheet.index("void ui_sheet_ack("):]
        ack = ack[:ack.index("\n}\n")]
        self.assertIn("s_sent_typed", ack)                                            # a quick reply keeps the draft
        self.assertIn("s_item.kind != DESK_REPLY ? !strcmp(item_id, s_id)", ack)      # decisions match their own ack
        main = (ROOT / "main" / "main.c").read_text()
        self.assertIn("ui_sheet_has_draft()", main[main.index("static void quiet_tick("):])  # OTA keeps a fresh draft

    def test_review_r4_fixes_in_source(self):
        main = (ROOT / "main" / "main.c").read_text()
        self.assertNotIn("if (ready) net_start(", main)                               # Wi-Fi works unprovisioned
        net = (ROOT / "main" / "net.c").read_text()
        nt = net[net.index("static void net_task(void *arg)"):]
        self.assertLess(nt.index("bridge not provisioned"), nt.index("esp_websocket_client_init("))
        we = net[net.index("static void wifi_event("):]
        we = we[:we.index("\n}\n")]
        self.assertIn("s_wifi_busy", we)                                               # a scan is not cut short
        sc = net[net.index("static void wifi_scan_post("):]
        sc = sc[:sc.index("\n}\n")]
        self.assertIn("s_wifi_busy = true;", sc)
        after = sc[sc.index("s_wifi_busy = false;"):]                                 # a link lost mid-scan reconnects
        self.assertIn("if (!(xEventGroupGetBits(s_ev) & BIT_WIFI)) esp_wifi_connect();", after)
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        show = sheet[sheet.index("void ui_sheet_show("):]
        self.assertIn("draft", show[:show.index("\n}\n")])                            # a typed draft survives a rebuild
        aw = sheet[sheet.index("static void ack_watch("):]
        self.assertIn("desk_request_chat(", aw[:aw.index("\n}\n")])                   # an empty conversation asks again
        ui = (ROOT / "main" / "ui.c").read_text()
        pt = ui[ui.index("static void power_timer("):]
        self.assertLess(pt.index("ui_settings_idle()"), pt.index("if (p == s_power) return;"))  # settings never block OTA
        self.assertIn("PIN_MAX", ui[ui.index("static int pinned("):])                   # pins stay inside the list
        self.assertNotIn("desk_model_attention_for(", ui)                              # badges skip "Mais tarde"
        st = (ROOT / "main" / "ui_settings.c").read_text()
        self.assertIn("s_joining", st[st.index("void ui_settings_idle("):])

    def test_review_r3_fixes_in_source(self):
        ui = (ROOT / "main" / "ui.c").read_text()
        pt = ui[ui.index("static void power_timer("):]
        self.assertLess(pt.index("ui_sheet_keyboard_away()"), pt.index("if (p == s_power) return;"))  # idle keyboard
        self.assertIn("reqset_once(&s_req", ui)
        self.assertIn("gear_button(", ui[ui.index("void ui_init(void)"):])             # Wi-Fi fixable before a snapshot
        rt = ui[ui.index("static void refill_tick("):]
        self.assertIn("desk_request_anim(", rt[:rt.index("\n}\n")])                 # lost strips are asked again
        pw = ui[ui.index("static void play_wink("):]
        pw = pw[:pw.index("\n}\n")]
        self.assertLess(pw.index("lv_strdup("), pw.index("anim_cache_pin("))       # no pin without its release
        rf = ui[ui.index("void ui_render_failed("):]
        self.assertNotIn("forget(", rf[:rf.index("\n}\n")])                      # refill_tick's 10 s is the backoff
        sheet = (ROOT / "main" / "ui_sheet.c").read_text()
        ack = sheet[sheet.index("void ui_sheet_ack("):]
        ack = ack[:ack.index("\n}\n")]
        self.assertIn("s_item.kind == DESK_REPLY) idle();", ack)                     # an answered decision stays locked
        main = (ROOT / "main" / "main.c").read_text()
        self.assertIn("net_enqueue_background(", main)                                # avatars leave room for taps
        hb = main[main.index("static void handle_binary("):]
        self.assertIn("ui_render_failed(", hb[:hb.index("\n}\n")])                   # a refused strip is asked again
        net = (ROOT / "main" / "net.c").read_text()
        wc = net[net.index("static bool wifi_connect_with("):]
        wc = wc[:wc.index("\n}\n")]
        self.assertIn("return false;", wc[:wc.index("esp_wifi_connect()")])            # refused config is a failure
        self.assertIn("esp_wifi_sta_get_ap_info(", wc)                                # joined the network asked for
        self.assertIn("provision_validate(", net[net.index("void net_wifi_join("):])

    def test_review_r2_fixes_in_source(self):
        ota = (ROOT / "main" / "ota.c").read_text()
        body = ota[ota.index("static void ota_task(void *arg)"):]
        body = body[:body.index("\n}\n")]
        self.assertLess(body.index("while (!s_quiet)"), body.index("download("))       # download while idle
        self.assertIn("ota_wait_quiet();", body[body.index("download("):body.index("esp_restart()")])  # never under a finger
        offer = ota[ota.index("void ota_offer("):]
        self.assertNotIn("s_quiet", offer[:offer.index("\n}\n")])                    # the boot snapshot is not dropped
        self.assertIn("ota_set_quiet(ota_can_restart(", (ROOT / "main" / "main.c").read_text())
        board = (ROOT / "main" / "board.c").read_text()
        self.assertRegex(board, r"xTaskCreatePinnedToCoreWithCaps\([^;]*16384")     # LVGL stack headroom
        ui = (ROOT / "main" / "ui.c").read_text()
        self.assertIn("static typeof(s_seen) seen EXT_RAM_BSS_ATTR;", ui)  # typeof drops the section: PSRAM, not Wi-Fi RAM                                # 1 KB off the LVGL stack
        self.assertIn("list_opacity()", ui[ui.index("void ui_link("):])
        fs = ui[ui.index("static void face_still("):]
        self.assertIn("s_n_animated--;", fs[:fs.index("\n}\n")])                # sheet faces give the slot back
        fd = ui[ui.index("static void face_deleted("):]
        self.assertIn("    face_still(f);", fd[:fd.index("\n}\n")])
        self.assertNotIn("s_n_animated = 0;", ui)            # night dimming survives a reconnect
        self.assertIn("panel_item_for(&s_model", ui[ui.index("static const desk_item_t *first_item_for("):])
        net = (ROOT / "main" / "net.c").read_text()
        self.assertRegex(net, r"if \(esp_websocket_client_start\(s_ws\) != ESP_OK\)")
        main = (ROOT / "main" / "main.c").read_text()
        self.assertLess(main.index("inbox_init();"), main.index("net_start("))
        self.assertIn("after_drop", main)
