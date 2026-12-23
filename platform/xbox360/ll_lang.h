// LAIKA Launch - the interface's languages: Spanish (the sources' own), English, Portuguese, French, German, Italian,
// Russian and Arabic, as LAIKA 64; Chinese, simplified and traditional (drawn from xb_ui_cjk.h's atlases).
//
// The texts are in platform/xbox360/lang/<code>.txt; tools/gen_lang.py collects the Spanish ones from the sources and
// writes ll_lang_table.h. The interface's text functions translate what they draw themselves (UiSetTranslate), so
// only a format filled in before drawing ("%d juegos") needs L() in the code. Chosen in Ajustes > Apariencia >
// Idioma (lang= in settings.ini; automatic: the console's language).
#ifndef LL_LANG_H
#define LL_LANG_H

enum { LANG_ES = 0, LANG_EN, LANG_PT, LANG_FR, LANG_DE, LANG_IT, LANG_RU, LANG_AR, LANG_ZH_CN, LANG_ZH_TW, LANG_COUNT };

// `es` (a Spanish text from the sources) in the current language; itself when it has no translation.
const char *L(const char *es);

int LangGet(void);
void LangSet(int lang);
// The console's language when the interface has it, else English.
int LangFromConsole(void);
// Each language's own name ("Deutsch"), its code ("de").
const char *LangName(int lang);
const char *LangCode(int lang);
int LangFromCode(const char *code);

#endif
