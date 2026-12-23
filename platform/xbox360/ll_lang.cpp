// LAIKA Launch - the interface's languages (see ll_lang.h).
#include <xtl.h>
#include <string.h>

#include "ll_lang.h"
#include "ll_lang_table.h"
#include "xb_ui.h"

static int s_lang = LANG_ES;
static const char *const s_names[LANG_COUNT] = { "Espa\xC3\xB1ol", "English", "Portugu\xC3\xAAs", "Fran\xC3\xA7" "ais", "Deutsch", "Italiano",
                                                 "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9",
                                                 "\xEF\xBA\x8D\xEF\xBB\x9F\xEF\xBB\x8C\xEF\xBA\xAE\xEF\xBA\x91\xEF\xBB\xB4\xEF\xBA\x94",
                                                 "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87", "\xE7\xB9\x81\xE9\xAB\x94\xE4\xB8\xAD\xE6\x96\x87" };
static const char *const s_codes[LANG_COUNT] = { "es", "en", "pt", "fr", "de", "it", "ru", "ar", "zh-cn", "zh-tw" };

const char *L(const char *es)
{
    unsigned int h = 2166136261u;
    const unsigned char *p;
    int lo = 0, hi = LANG_TEXTS - 1;
    if (s_lang == LANG_ES || !es || !es[0]) return es;
    for (p = (const unsigned char *)es; *p; p++) h = (h ^ *p) * 16777619u;
    while (lo <= hi)
    {
        const int mid = (lo + hi) >> 1;
        if (s_langKeys[mid] == h)
        {
            const char *t = s_langTexts[s_lang - 1][mid];
            return t ? t : es;
        }
        if (s_langKeys[mid] < h) lo = mid + 1;
        else hi = mid - 1;
    }
    return es;
}

int LangGet(void) { return s_lang; }
void LangSet(int lang)
{
    s_lang = lang >= 0 && lang < LANG_COUNT ? lang : LANG_ES;
    UiSetCjk(s_lang == LANG_ZH_TW);   // (the simplified glyphs otherwise: the language list shows both names)
}

int LangFromConsole(void)
{
    switch (XGetLanguage())
    {
    case XC_LANGUAGE_SPANISH: return LANG_ES;
    case XC_LANGUAGE_PORTUGUESE: return LANG_PT;
    case XC_LANGUAGE_FRENCH: return LANG_FR;
    case XC_LANGUAGE_GERMAN: return LANG_DE;
    case XC_LANGUAGE_ITALIAN: return LANG_IT;
    case XC_LANGUAGE_RUSSIAN: return LANG_RU;
    case XC_LANGUAGE_SCHINESE: return LANG_ZH_CN;
    case XC_LANGUAGE_TCHINESE: return LANG_ZH_TW;
    }
    return LANG_EN;
}

const char *LangName(int lang) { return lang >= 0 && lang < LANG_COUNT ? s_names[lang] : ""; }
const char *LangCode(int lang) { return lang >= 0 && lang < LANG_COUNT ? s_codes[lang] : ""; }

int LangFromCode(const char *code)
{
    int i;
    for (i = 0; i < LANG_COUNT; i++)
        if (!_stricmp(code, s_codes[i])) return i;
    return -1;
}
