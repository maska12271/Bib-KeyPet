/* The language Bib speaks in: English (as he comes), Estonian or Russian. The words are in words.h; the phone (the app
   or the panel) says which one, "lang en|et|ru", and the host keeps it. */
#pragma once
#include <stdbool.h>

enum { LANG_EN, LANG_ET, LANG_RU, LANG_COUNT };

typedef enum {
#define X(name, en, et, ru) name,
#include "words.h"
#undef X
    TX_COUNT
} tx_t;

const char *tr(tx_t id);        /* the words, in the language now */
int lang_now(void);             /* LANG_* */
const char *lang_code(void);    /* "en", "et", "ru" */
bool lang_set(int lang);        /* true: it changed (screens already built keep the old words: shell_language) */
int lang_of(const char *code);  /* LANG_*, -1: none of these */
