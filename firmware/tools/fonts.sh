#!/bin/sh
# Regenerates main/fonts/*.c: Inter (OFL, @fontsource/inter),
# pt-BR range (ASCII, Latin-1, dashes/quotes/ellipsis, up/down arrows; the Inter
# web subsets have no left/right arrows). Glyphs Inter lacks (LV_SYMBOL_* icons)
# fall back to the built-in Montserrat 20. Run from tools/: ./fonts.sh
set -e
F=node_modules/@fontsource/inter/files
gen() { # name weight size
  out="../main/fonts/$1.c"
  npx lv_font_conv --no-compress --bpp 4 --format lvgl --size "$3" \
    --font "$F/inter-latin-$2-normal.woff" --range 0x20-0x7E,0xA0-0xFF,0x2010-0x2027,0x2191,0x2193 \
    --lv-font-name "$1" -o "$out"
  python3 fallback.py "$out"
}
gen inter_17 400 17
gen inter_18 400 18
gen inter_20_medium 500 20
gen inter_20_semibold 600 20
gen inter_31_semibold 600 31
gen inter_24_semibold 600 24
gen inter_44_semibold 600 44
gen inter_34_bold 700 34
cp node_modules/@fontsource/inter/LICENSE ../main/fonts/LICENSE-Inter.txt
