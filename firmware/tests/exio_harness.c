#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#ifndef ESP_ERR_INVALID_ARG
#define ESP_ERR_INVALID_ARG 0x102
#endif
#include "ch32v003_exio.h"
#include "../main/ch32v003_exio.c"

static int s_fail;
static char s_log[512];

static esp_err_t record(void *ctx, uint8_t addr7, const uint8_t *buf, size_t len)
{
    (void)ctx;
    size_t n = strlen(s_log);
    n += snprintf(s_log + n, sizeof s_log - n, "%02X:", addr7);
    for (size_t i = 0; i < len; i++) n += snprintf(s_log + n, sizeof s_log - n, "%02X", buf[i]);
    snprintf(s_log + n, sizeof s_log - n, ";");
    return ESP_OK;
}

static void expect(const char *what, const char *want)
{
    if (strcmp(s_log, want)) {
        fprintf(stderr, "%s: got '%s' want '%s'\n", what, s_log, want);
        s_fail = 1;
    }
    s_log[0] = 0;
}

int main(int argc, char **argv)
{
    const char *t = argc > 1 ? argv[1] : "";
    if (exio_init(record, NULL) != ESP_OK) return 2;
    if (!strcmp(t, "init")) {
        expect("init", "24:02FF;24:035A;");
    } else if (!strcmp(t, "backlight")) {
        s_log[0] = 0;
        exio_set(EXIO_BL, true);
        expect("bl", "24:035E;");
        if (exio_state() != 0x5E) s_fail = 1;
    } else if (!strcmp(t, "usbsel")) {
        s_log[0] = 0;
        if (exio_set(EXIO_USB_CAN_SEL, true) != ESP_ERR_INVALID_ARG) s_fail = 1;
        expect("usbsel", "");
        if (exio_state() != 0x5A) s_fail = 1;
    } else if (!strcmp(t, "touchreset")) {
        s_log[0] = 0;
        exio_set(EXIO_TP_RST, false);
        exio_set(EXIO_TP_RST, true);
        expect("tprst", "24:0358;24:035A;");
    } else {
        return 3;
    }
    return s_fail;
}
