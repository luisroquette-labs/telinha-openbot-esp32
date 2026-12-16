#pragma once

/* Why the Desk last rebooted on its own: kept in NVS so it is readable on the screen. */
void diag_boot(void);
const char *diag_last(void);
void diag_clear(void); /* forget it (Configurações); NVS is erased from the esp_timer task */
