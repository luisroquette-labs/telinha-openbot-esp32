#include <stdlib.h>
#include <string.h>

#include "provision.h"

static bool only(const char *v, const char *extra)
{
    for (; *v; v++) {
        char c = *v;
        bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!alnum && !strchr(extra, c)) return false;
    }
    return true;
}

int provision_validate(const char *key, const char *value)
{
    size_t n = strlen(value);
    if (strpbrk(value, "\r\n")) return -1;
    if (!strcmp(key, "wifi.ssid")) return n >= 1 && n <= 32 ? 0 : -1;
    if (!strcmp(key, "wifi.pass")) /* passphrase 8-63, or the raw 64-hex key */
        return n == 0 || (n >= 8 && n <= 63) || (n == 64 && strspn(value, "0123456789abcdefABCDEF") == 64) ? 0 : -1;
    if (!strcmp(key, "bridge.host")) return n >= 1 && n <= 127 && only(value, ".-") ? 0 : -1;
    if (!strcmp(key, "bridge.token")) return n >= 20 && n <= 255 && only(value, "_-") ? 0 : -1;
    if (!strcmp(key, "bridge.tls")) return !strcmp(value, "local") || !strcmp(value, "public") ? 0 : -1;
    if (!strcmp(key, "bridge.port")) {
        if (n < 1 || n > 5 || strspn(value, "0123456789") != n) return -1;
        long port = strtol(value, NULL, 10);
        return port >= 1 && port <= 65535 ? 0 : -1;
    }
    return -1;
}
