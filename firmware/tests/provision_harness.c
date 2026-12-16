#include <stdio.h>
#include <string.h>

#include "provision.h"
#include "../main/provision_rules.c"

static int fail(const char *m) { fprintf(stderr, "FAIL: %s\n", m); return 1; }

int main(int argc, char **argv)
{
    const char *t = argc > 1 ? argv[1] : "";
    const char *tok = "AbCdEfGhIjKlMnOpQrStUvWxYz0123456789_-abcd";
    if (!strcmp(t, "crlf")) {
        if (provision_validate("wifi.ssid", "rede\r") != -1) return fail("CR");
        if (provision_validate("bridge.host", "a\nb") != -1) return fail("LF");
        return 0;
    }
    if (!strcmp(t, "ssid33")) {
        if (provision_validate("wifi.ssid", "123456789012345678901234567890123") != -1) return fail("33");
        if (provision_validate("wifi.ssid", "12345678901234567890123456789012") != 0) return fail("32");
        return 0;
    }
    if (!strcmp(t, "token")) {
        if (provision_validate("bridge.token", "short_token") != -1) return fail("short");
        if (provision_validate("bridge.token", "aaaaaaaaaaaaaaaaaaaa+/==") != -1) return fail("charset");
        if (provision_validate("bridge.host", "203.0.113.10;rm") != -1) return fail("host charset");
        if (provision_validate("wifi.pass", "1234567") != -1) return fail("pass 7");
        /* a 64-hex WPA key joined but was not saved, stranding the Desk at boot */
        if (provision_validate("wifi.pass", "0123456789abcdefABCDEF0123456789abcdef0123456789abcdef0123456789") != 0)
            return fail("64 hex PSK");
        if (provision_validate("wifi.pass", "0123456789abcdefABCDEF0123456789abcdef0123456789abcdef012345678g") != -1)
            return fail("64 non-hex");
        if (provision_validate("nope", "x") != -1) return fail("unknown key");
        return 0;
    }
    if (!strcmp(t, "ok")) {
        if (provision_validate("wifi.ssid", "Minha_Rede(5G)")) return fail("ssid");
        if (provision_validate("wifi.pass", "")) return fail("open net");
        if (provision_validate("wifi.pass", "s3nh@ forte!")) return fail("pass");
        if (provision_validate("bridge.host", "203.0.113.10")) return fail("ip");
        if (provision_validate("bridge.host", "desk.example.com")) return fail("dns");
        if (provision_validate("bridge.token", tok)) return fail("token");
        return 0;
    }
    if (!strcmp(t, "tls")) {
        if (provision_validate("bridge.tls", "local") || provision_validate("bridge.tls", "public")) return fail("tls ok");
        if (provision_validate("bridge.tls", "none") != -1) return fail("tls bad");
        if (provision_validate("bridge.port", "443") || provision_validate("bridge.port", "8765")) return fail("port ok");
        if (provision_validate("bridge.port", "0") != -1 || provision_validate("bridge.port", "65536") != -1 ||
            provision_validate("bridge.port", "44a") != -1 || provision_validate("bridge.port", "") != -1)
            return fail("port bad");
        return 0;
    }
    return fail("unknown case");
}
