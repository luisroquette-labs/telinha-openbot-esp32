#include "wifi_switch.h"

bool wifi_switch(const wifi_creds_t *next, const wifi_creds_t *old, bool (*connect)(const wifi_creds_t *),
                 void (*save)(const wifi_creds_t *))
{
    if (connect(next)) {
        save(next);
        return true;
    }
    connect(old);
    return false;
}
