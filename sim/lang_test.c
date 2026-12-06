/* ui/words.h: every row in all three languages, the same %s / %d in the same order (a wrong one would crash Bib), and
   only letters the fonts have (tools/fonts.sh). */
#include "lang.h"
#include <stdio.h>
#include <string.h>

static void specs(const char *s, char *out) /* "%02d:%s" -> "d s " */
{
    int n = 0;
    for (; *s; s++) {
        if (*s != '%') continue;
        if (s[1] == '%') { s++; continue; }
        while (s[1] && !strchr("diufsxXcg", s[1])) s++;
        if (s[1]) out[n++] = s[1], out[n++] = ' ', s++;
    }
    out[n] = 0;
}

static int drawable(unsigned c)
{
    return c == '\n' || (c >= 0x20 && c <= 0x7E) || (c >= 0xA0 && c <= 0xFF) || (c >= 0x160 && c <= 0x161) || (c >= 0x17D && c <= 0x17E)
           || (c >= 0x400 && c <= 0x45F) || (c >= 0x490 && c <= 0x491) || (c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x203A)
           || c == 0x20AC || c == 0x2116 || c == 0x2122 || c == 0x2191 || c == 0x2193 || c == 0x2212;
}

int main(void)
{
    int bad = 0;
    for (int i = 0; i < TX_COUNT; i++) {
        char first[64], now[64];
        for (int l = 0; l < LANG_COUNT; l++) {
            lang_set(l);
            const char *s = tr((tx_t)i);
            specs(s, l ? now : first);
            if (!*s) fprintf(stderr, "row %d, %s: empty\n", i, lang_code()), bad++;
            if (l && strcmp(now, first)) fprintf(stderr, "row %d, %s: \"%s\" takes [%s], English [%s]\n", i, lang_code(), s, now, first), bad++;
            for (const unsigned char *p = (const unsigned char *)s; *p;) {
                unsigned c = *p++;
                if (c >= 0xC0) {
                    int more = c >= 0xE0 ? 2 : 1;
                    c &= more == 2 ? 0x0F : 0x1F;
                    while (more--) c = c << 6 | (*p++ & 0x3F);
                }
                if (!drawable(c)) fprintf(stderr, "row %d, %s: U+%04X is not in the fonts\n", i, lang_code(), c), bad++;
            }
        }
    }
    printf("%d rows, %d wrong\n", TX_COUNT, bad);
    return bad != 0;
}
