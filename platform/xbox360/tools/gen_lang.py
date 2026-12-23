#!/usr/bin/env python3
"""LAIKA Launch - builds the interface's translations (platform/xbox360/ll_lang_table.h).

The interface is written in Spanish in the sources. This tool collects every on-screen text from them (adjacent
literals and UI_CH_* macros joined, logs, paths and keys left out) and writes lang/es.txt, the list every language
follows: "id = text", the id a hash of the Spanish text. Each lang/<code>.txt gives "id = translation" for the texts
that change (a missing one stays in Spanish). Checked before anything is written: the same %d / %s in the same order,
button prompts ("A:Jugar|B:Volver") with the same buttons. Arabic is joined into its presentation forms here.

At run time L(text) (ll_lang.cpp) finds the text's hash in the current language's table; the interface's text
functions (xb_ui.cpp) call it themselves, so only formats (%d, %s) need L() in the code.

    python platform/xbox360/tools/gen_lang.py
"""
import io
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
SRC = os.path.join(ROOT, "platform", "xbox360")
LANG_DIR = os.path.join(SRC, "lang")
OUT = os.path.join(SRC, "ll_lang_table.h")
# The order of the language list (and of LANG_* in ll_lang.h); Spanish is the sources' own.
LANGS = ["es", "en", "pt", "fr", "de", "it", "ru", "ar", "zh-cn", "zh-tw"]
# Files with no on-screen text (protocols, logs, file formats).
SKIPFILES = {"ll_ftp.cpp", "xb_net.cpp", "ll_stubs.cpp", "ll_smc.cpp", "ll_settings.cpp", "ll_texload.cpp", "ll_media.cpp",
             "ll_scrape.cpp", "ll_ss.cpp", "ll_icons.cpp", "xb_audio.cpp", "ll_fx.cpp", "ll_online.cpp", "ll_disc.cpp", "ll_update.cpp", "ll_radio.cpp"}
# Literals that look like text but are not shown (or are names that never change).
EXCLUDE = {".new", "path=", "xboxkrnl.exe", ".text", "/plu-", "XEX2", "CON ", "LIVE", "PIRS", "Content", "Cache", "$SystemUpdate", "Compatibility", "Partition",
           "System Volume Information", "000D0000", "XBEH", "TU_", "MediaID", "TitleUpdateID", "Version", "Size", "UploadDate",
           "BaseVersion", "Inter", ".data", "Dvd", "Devkit", "Kernel", "MAC", "CPU", "GPU", "RAM", "Wi-Fi", "DashLaunch",
           "XboxUnity", "ScreenScraper", "Telegram", "Discord", "Patreon", "PayPal", "BTC", "ETH", "SOL", "XRP", "Open-Meteo",
           "LAIKA", "LAIKA 64", "LAIKA Launch", "LAIKA LAUNCH", "LAIKA Online", "LAIKA 64 ONLINE", "Xbox 360", "XBOX 360", "Arcade",
           "Homebrew", "Fanart", "PIN", "TU", "DVD", "USB", "F", "C", "A", "B", "X", "Y", "LB", "RB", "Fahrenheit (F)", "Celsius (C)",
           "Games on Demand", "Title ID", "Title Updates", "Retro", "Digital", "Online", "Normal", "Manual", "Wi-Fi", "Asia",
           "Australia", "Brasil", "Italia", "Corea", "Fat (Xenon)", "Fat (Zephyr)", "Fat (Falcon / Opus)", "Fat (Jasper)",
           "Slim (Trinity)", "Slim (Corona)", "Slim (Winchester)", "GOD / Arcade", "Avatar premium", "10 USD", "zh-cn", "zh-tw", "list=1&offset=0", "offset=0", "period=m", "LT/RT", "START"}
# Words the scan misses (all lower case, taken for keys): the days and months.
EXTRA = ["domingo", "lunes", "martes", "mi\u00e9rcoles", "jueves", "viernes", "s\u00e1bado",
         "dom", "lun", "mar", "mi\u00e9", "jue", "vie", "s\u00e1b",
         "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre",
         "ene", "feb", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"]

MAC = {}
for line in io.open(os.path.join(SRC, "xb_ui.h"), encoding="utf-8"):
    m = re.match(r'#define (UI_CH_\w+)\s+"([^"]*)"', line)
    if m:
        MAC[m.group(1)] = m.group(2)


def decode(lit):
    out = bytearray()
    i = 0
    while i < len(lit):
        c = lit[i]
        if c == "\\":
            n = lit[i + 1]
            if n == "x":
                j = i + 2
                h = ""
                while j < len(lit) and lit[j] in "0123456789abcdefABCDEF":
                    h += lit[j]
                    j += 1
                out.append(int(h, 16) & 255)
                i = j
                continue
            out += {"n": b"\n", "t": b"\t", "\\": b"\\", '"': b'"', "'": b"'", "0": b"\0"}.get(n, n.encode())
            i += 2
            continue
        out += c.encode("utf-8")
        i += 1
    return bytes(out)


TOK = re.compile(r'"((?:[^"\\\n]|\\.)*)"|\b(UI_CH_\w+)\b|(//[^\n]*)|(/\*.*?\*/)|(\S)', re.S)
LOGCALL = re.compile(r"(H64_INFO|H64_ERROR|H64_WARN|H64_DEBUG|fopen|_fsopen|fprintf|fscanf|sscanf|strcmp|_stricmp|strncmp|_strnicmp|strstr|"
                     r"CreateDirectoryA|DeleteFileA|MoveFileA|GetFileAttributesA|GetFileAttributesExA|FindFirstFile|XLaunchNewImage|NetGet|"
                     r"OutputDebugString|request|request_me|#include|#define|SsMediaPath|Net\w+|add|field)\s*\(?\s*$")


def strings(path):
    s = io.open(path, encoding="utf-8", errors="replace").read()
    res = []
    cur = None
    start = 0
    for m in TOK.finditer(s):
        lit, mac, c1, c2, other = m.groups()
        if c1 or c2:
            continue
        if lit is not None and m.start() > 0 and s[m.start() - 1] == "L":
            lit = None   # (wide: the keyboard's own)
        if lit is not None or mac:
            piece = decode(lit) if lit is not None else decode(MAC.get(mac, ""))
            if cur is None:
                cur = b""
                start = m.start()
            cur += piece
            continue
        if cur is not None:
            res.append((cur.decode("utf-8", "replace"), s[max(0, start - 160):start]))
            cur = None
    return res


def keep(t, before):
    if before.rstrip().endswith("L(") and re.search(r"[A-Za-zÀ-ɏ]", t):
        return True   # (asked for: a format, a word filled into one)
    if t in EXCLUDE or not re.search(r"[A-Za-z\u00c0-\u024f]", t):
        return False
    if re.match(r"^[a-z0-9_]+$", t):
        return False
    if re.search(r"\\|game:|Hdd1:|Usb\d:|Dvd:|\.xex|\.txt|\.ini|\.png|\.jpg|\.raw|\.dxt|\.xbe|http|/v1/|\.mp3|=%|\{|\}|&maxwidth|\"", t):
        return False
    if re.match(r"^[%sdxulX0-9 .:/\-,+*()#v]*$", t) or re.match(r"^%[0-9.]*[a-zA-Z]+( %[0-9.]*[a-zA-Z]+)*$", t):
        return False
    last = before.rstrip().split("\n")[-1]
    if LOGCALL.search(before.rstrip()[-60:]) or re.search(r"(H64_INFO|H64_ERROR|H64_WARN|fprintf|sscanf|strcmp|_stricmp|strncmp)\s*\([^;]*$", last):
        return False
    return not last.strip().startswith("#")


def fnv(text):
    h = 2166136261
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def catalogue():
    seen = []
    have = set()
    for f in sorted(os.listdir(SRC)):
        if not f.endswith(".cpp") or f in SKIPFILES:
            continue
        for t, before in strings(os.path.join(SRC, f)):
            if t not in have and keep(t, before):
                have.add(t)
                seen.append(t)
    for t in EXTRA:
        if t not in have:
            have.add(t)
            seen.append(t)
    return seen


def esc(t):
    return t.replace("\\", "\\\\").replace("\n", "\\n")


def unesc(t):
    return t.replace("\\n", "\n").replace("\\\\", "\\")


def specs(t):
    return re.findall(r"%[-+0#]*[0-9]*(?:\.[0-9]+)?(?:l|ll|h)?[diouxXfFeEgGcsp%]", t)


def buttons(t):
    if "|" not in t and not re.match(r"^[A-Z/]+:", t):
        return None
    return [p.split(":", 1)[0] for p in t.split("|") if ":" in p]


# ---- Arabic shaping ----
# Letter -> (isolated, final, initial, medial) presentation forms; None where
# the letter has no such form (right-joining letters do not join to the next).
FORMS = {
    0x0621: (0xFE80, None, None, None),
    0x0622: (0xFE81, 0xFE82, None, None),
    0x0623: (0xFE83, 0xFE84, None, None),
    0x0624: (0xFE85, 0xFE86, None, None),
    0x0625: (0xFE87, 0xFE88, None, None),
    0x0626: (0xFE89, 0xFE8A, 0xFE8B, 0xFE8C),
    0x0627: (0xFE8D, 0xFE8E, None, None),
    0x0628: (0xFE8F, 0xFE90, 0xFE91, 0xFE92),
    0x0629: (0xFE93, 0xFE94, None, None),
    0x062A: (0xFE95, 0xFE96, 0xFE97, 0xFE98),
    0x062B: (0xFE99, 0xFE9A, 0xFE9B, 0xFE9C),
    0x062C: (0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0),
    0x062D: (0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4),
    0x062E: (0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8),
    0x062F: (0xFEA9, 0xFEAA, None, None),
    0x0630: (0xFEAB, 0xFEAC, None, None),
    0x0631: (0xFEAD, 0xFEAE, None, None),
    0x0632: (0xFEAF, 0xFEB0, None, None),
    0x0633: (0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4),
    0x0634: (0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8),
    0x0635: (0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC),
    0x0636: (0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0),
    0x0637: (0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4),
    0x0638: (0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8),
    0x0639: (0xFEC9, 0xFECA, 0xFECB, 0xFECC),
    0x063A: (0xFECD, 0xFECE, 0xFECF, 0xFED0),
    0x0641: (0xFED1, 0xFED2, 0xFED3, 0xFED4),
    0x0642: (0xFED5, 0xFED6, 0xFED7, 0xFED8),
    0x0643: (0xFED9, 0xFEDA, 0xFEDB, 0xFEDC),
    0x0644: (0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0),
    0x0645: (0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4),
    0x0646: (0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8),
    0x0647: (0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC),
    0x0648: (0xFEED, 0xFEEE, None, None),
    0x0649: (0xFEEF, 0xFEF0, None, None),
    0x064A: (0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4),
}
# Lam followed by one of these alefs: one ligature (isolated, final).
LAM_ALEF = {0x0622: (0xFEF5, 0xFEF6), 0x0623: (0xFEF7, 0xFEF8), 0x0625: (0xFEF9, 0xFEFA), 0x0627: (0xFEFB, 0xFEFC)}


def joins_next(c):
    """The letter connects to the letter after it (dual-joining)."""
    return c in FORMS and FORMS[c][2] is not None


def shape_arabic(text):
    cps = [ord(ch) for ch in text]
    out = []
    i = 0
    while i < len(cps):
        c = cps[i]
        if c not in FORMS:
            out.append(c)
            i += 1
            continue
        prev = cps[i - 1] if i > 0 else None
        joined_before = prev is not None and joins_next(prev)
        if c == 0x0644 and i + 1 < len(cps) and cps[i + 1] in LAM_ALEF:
            out.append(LAM_ALEF[cps[i + 1]][1 if joined_before else 0])
            i += 2
            continue
        nxt = cps[i + 1] if i + 1 < len(cps) else None
        joined_after = joins_next(c) and nxt in FORMS
        iso, fin, ini, med = FORMS[c]
        if joined_before and joined_after:
            f = med
        elif joined_before:
            f = fin
        elif joined_after:
            f = ini
        else:
            f = iso
        out.append(f if f is not None else iso)
        i += 1
    return "".join(chr(c) for c in out)


# ---- Reading ----


def read_lang(code):
    path = os.path.join(LANG_DIR, code + ".txt")
    out = {}
    if not os.path.exists(path):
        return out
    for n, line in enumerate(io.open(path, encoding="utf-8-sig"), 1):
        line = line.rstrip("\r\n")
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        m = re.match(r"^([0-9a-f]{8}) = (.*)$", line)
        if not m:
            sys.exit("%s.txt:%d: not 'id = text'" % (code, n))
        out[m.group(1)] = unesc(m.group(2))
    return out


def c_string(t):
    out = '"'
    for b in t.encode("utf-8"):
        if b == 0x22 or b == 0x5C:
            out += "\\" + chr(b)
        elif 0x20 <= b < 0x7F:
            out += chr(b)
        else:
            out += '\\x%02X""' % b
    return out + '"'


def main():
    cat = catalogue()
    ids = {}
    for t in cat:
        h = "%08x" % fnv(t)
        if h in ids and ids[h] != t:
            sys.exit("hash clash: %r / %r" % (ids[h], t))
        ids[h] = t
    os.makedirs(LANG_DIR, exist_ok=True)
    with io.open(os.path.join(LANG_DIR, "es.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# LAIKA Launch - the interface's texts as the sources have them (Spanish): written by tools/gen_lang.py, not by hand.\n")
        f.write("# Each language's file gives \"id = translation\" for these ids; %d / %s and the prompts' buttons stay as they are.\n")
        for t in cat:
            f.write("%08x = %s\n" % (fnv(t), esc(t)))
    errors = []
    tables = {}
    for code in LANGS[1:]:
        tr = read_lang(code)
        for h, t in tr.items():
            if h not in ids:
                print("%s: %s no longer in the sources (ignored)" % (code, h))
                continue
            src = ids[h]
            if specs(src) != specs(t):
                errors.append("%s %s: %s vs %s in %r" % (code, h, specs(src), specs(t), t))
            if buttons(src) is not None and buttons(src) != buttons(t):
                errors.append("%s %s: buttons %s vs %s" % (code, h, buttons(src), buttons(t)))
        missing = sum(1 for h in ids if h not in tr)
        print("%s: %d of %d translated" % (code, len(ids) - missing, len(ids)))
        tables[code] = {h: (shape_arabic(t) if code == "ar" else t) for h, t in tr.items() if h in ids}
    if errors:
        print("\n".join(errors))
        sys.exit(1)
    keys = sorted(int(h, 16) for h in ids)
    with io.open(OUT, "w", encoding="utf-8", newline="\r\n") as f:
        f.write("// GENERATED by tools/gen_lang.py from lang/*.txt - do not edit.\n#ifndef LL_LANG_TABLE_H\n#define LL_LANG_TABLE_H\n\n")
        f.write("#define LANG_TEXTS %d\n#define LANG_TABLES %d\n\n" % (len(keys), len(LANGS) - 1))
        f.write("// The Spanish texts' hashes (FNV-1a of their UTF-8), sorted.\nstatic const unsigned int s_langKeys[LANG_TEXTS] = {\n")
        for i in range(0, len(keys), 8):
            f.write("    " + ", ".join("0x%08Xu" % k for k in keys[i:i + 8]) + ",\n")
        f.write("};\n\n// Each language's text for each key (NULL: as in Spanish), in LANGS' order after Spanish.\n")
        f.write("static const char *const s_langTexts[LANG_TABLES][LANG_TEXTS] = {\n")
        for code in LANGS[1:]:
            f.write("    {   // %s\n" % code)
            for k in keys:
                t = tables[code].get("%08x" % k)
                f.write("        %s,\n" % (c_string(t) if t is not None else "0"))
            f.write("    },\n")
        f.write("};\n\n#endif\n")
    print("%d texts -> %s" % (len(keys), os.path.relpath(OUT, ROOT)))


if __name__ == "__main__":
    main()
