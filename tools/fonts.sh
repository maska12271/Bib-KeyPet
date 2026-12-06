#!/bin/bash
# Regenerates the theme fonts from assets/fonts (Fontsource woff subsets, OFL) with lv_font_conv.
# Text: Latin-1, Estonian's Š Ž, general punctuation (dashes, quotes, bullet, ellipsis), euro, trademark, all of Cyrillic,
# numero sign.
set -e
cd "$(dirname "$0")/.."
F=assets/fonts
FA=third_party/lvgl/scripts/built_in_font/FontAwesome5-Solid+Brands+Regular.woff
ICONS=0xf04b,0xf04c,0xf021,0xf067,0xf068,0xf0f3,0xf001,0xf030,0xf0e7,0xf00c,0xf00d,0xf004,0xf2db
LATIN=0x20-0x7E,0xA0-0xFF,0x2010-0x2027,0x2030-0x203A,0x20AC,0x2122,0x2191,0x2193,0x2212
CYR=0x400-0x45F,0x490-0x491,0x2116
EXT=0x160-0x161,0x17D-0x17E
conv() { npx -y lv_font_conv@1.5.3 --no-compress --no-prefilter --bpp 4 --format lvgl --lv-include lvgl.h "$@"; }
text() { # name size family weight
  conv --size $2 --font $F/$3-latin-$4.woff -r $LATIN --font $F/$3-latin-ext-$4.woff -r $EXT --font $F/$3-cyrillic-$4.woff -r $CYR --font $FA -r $ICONS --lv-font-name $1 -o ui/fonts/$1.c
}
title() { conv --size $2 --font $F/$3-latin-$4.woff -r 0x20-0x5F,0xAB,0xBB,0xC4,0xD5,0xD6,0xDC,0x2013,0x2014,0x2026 --font $F/$3-latin-ext-$4.woff -r 0x160,0x17D --font $F/$3-cyrillic-$4.woff -r 0x401,0x410-0x42F --lv-font-name $1 -o ui/fonts/$1.c; } # capitals for big titles
digits() { conv --size $2 --font $F/$3-latin-$4.woff -r 0x25,0x2E,0x30-0x3A --lv-font-name $1 -o ui/fonts/$1.c; }
text font_instr_20 20 jetbrains-mono 400
text font_instr_24 24 jetbrains-mono 700
text font_instr_28 28 jetbrains-mono 700
digits font_instr_96 96 jetbrains-mono 700
title font_instr_40 40 jetbrains-mono 700
