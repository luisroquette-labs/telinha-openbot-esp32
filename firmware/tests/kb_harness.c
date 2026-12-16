#include <stdio.h>
#include <string.h>

#include "kb_ptbr.h"
#include "../main/kb_ptbr.c"

static int keys(const char *const *map)
{
    int n = 0;
    for (int i = 0; map[i][0]; i++) n += strcmp(map[i], "\n") != 0;
    return n;
}

static int has(const char *const *map, const char *k)
{
    for (int i = 0; map[i][0]; i++) {
        if (!strcmp(map[i], k)) return 1;
    }
    return 0;
}

int main(void)
{
    const kb_layer_t *l[] = {&kb_ptbr_lower, &kb_ptbr_upper, &kb_ptbr_accent};
    for (int i = 0; i < 3; i++) {
        if (keys(l[i]->map) != l[i]->n_ctrl) {
            fprintf(stderr, "layer %d: %d keys, %d ctrl\n", i, keys(l[i]->map), l[i]->n_ctrl);
            return 1;
        }
        if (!has(l[i]->map, KB_ACCENT_KEY) && i != 2) return fprintf(stderr, "layer %d no accent key\n", i), 1;
    }
    const char *acc[] = {"á", "à", "â", "ã", "é", "ê", "í", "ó", "ô", "õ", "ú", "ç", "Á", "Ã", "Ç", "É", "Õ"};
    for (unsigned i = 0; i < sizeof acc / sizeof *acc; i++) {
        if (!has(kb_ptbr_accent.map, acc[i])) return fprintf(stderr, "missing %s\n", acc[i]), 1;
    }
    if (!has(kb_ptbr_lower.map, "ç")) return fprintf(stderr, "lower lacks ç\n"), 1;
    /* a Wi-Fi password with '_' could not be typed */
    if (!has(kb_ptbr_accent.map, "_") || !has(kb_ptbr_accent.map, "~")) return fprintf(stderr, "no _ or ~\n"), 1;
    /* every printable ASCII a password may hold is on some layer (LVGL's 1# has the rest) */
    if (!has(kb_ptbr_accent.map, "^") || !has(kb_ptbr_accent.map, "`") || !has(kb_ptbr_accent.map, "|"))
        return fprintf(stderr, "no ^ ` |\n"), 1;
    if (!has(kb_ptbr_accent.map, "º") || !has(kb_ptbr_accent.map, "ª")) return fprintf(stderr, "no º ª\n"), 1;
    return 0;
}
