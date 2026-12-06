#include "lang.h"
#include <string.h>

static const char *const words[TX_COUNT][LANG_COUNT] = {
#define X(name, en, et, ru) {en, et, ru},
#include "words.h"
#undef X
};
static const char *const codes[LANG_COUNT] = {"en", "et", "ru"};
static int now = LANG_EN;

const char *tr(tx_t id) { return words[id][now]; }
int lang_now(void) { return now; }
const char *lang_code(void) { return codes[now]; }

bool lang_set(int lang)
{
    if (lang < 0 || lang >= LANG_COUNT || lang == now) return false;
    now = lang;
    return true;
}

int lang_of(const char *code)
{
    for (int i = 0; i < LANG_COUNT; i++)
        if (!strcmp(code, codes[i])) return i;
    return -1;
}
