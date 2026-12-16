import sys

path = sys.argv[1]
src = open(path, encoding="utf-8").read()
src = src.replace(".fallback = NULL,", ".fallback = &lv_font_montserrat_20,")
marker = "/*-----------------\n *    BITMAPS"
src = src.replace(marker, "LV_FONT_DECLARE(lv_font_montserrat_20)\n\n" + marker, 1)
open(path, "w", encoding="utf-8").write(src)
