#include "kb_ptbr.h"

#define K LV_KEYBOARD_CTRL_BUTTON_FLAGS
#define N(a) ((int)(sizeof(a) / sizeof(a)[0]))

static const char *const lower[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", LV_SYMBOL_BACKSPACE, "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "ç", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", ",", ".", "?", "\n",
    "1#", KB_ACCENT_KEY, LV_SYMBOL_CLOSE, " ", LV_SYMBOL_OK, ""};
static const lv_buttonmatrix_ctrl_t lower_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, K | 7,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    K | 6, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    K | 3, K | 3, K | 3, 10, K | 3};

static const char *const upper[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", LV_SYMBOL_BACKSPACE, "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ç", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "!", "\n",
    "1#", KB_ACCENT_KEY, LV_SYMBOL_CLOSE, " ", LV_SYMBOL_OK, ""};

static const char *const accent[] = {
    "á", "à", "â", "ã", "é", "ê", "í", "ó", "ô", "õ", "ú", LV_SYMBOL_BACKSPACE, "\n",
    "Á", "À", "Â", "Ã", "É", "Ê", "Í", "Ó", "Ô", "Õ", "Ú", "^", "`", "|", "\n",
    "abc", "ç", "Ç", "ü", "-", "_", "~", "—", "'", "\"", ":", ";", "º", "ª", "\n",
    "1#", LV_SYMBOL_CLOSE, " ", LV_SYMBOL_OK, ""};
static const lv_buttonmatrix_ctrl_t accent_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, K | 7,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    K | 6, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    K | 3, K | 3, 13, K | 3};

const kb_layer_t kb_ptbr_lower = {lower, lower_ctrl, N(lower_ctrl)};
const kb_layer_t kb_ptbr_upper = {upper, lower_ctrl, N(lower_ctrl)};
const kb_layer_t kb_ptbr_accent = {accent, accent_ctrl, N(accent_ctrl)};
