// LAIKA Launch - what the shared LAIKA 64 drawing code expects from the emulator.
#include <xtl.h>
#include "xb_lang.h"
#include "../../render/xenos/h64_xenos.h"

const char *Tr(int id) { return id == T_SCREENSHOT_SAVED ? "Captura guardada" : "No se pudo guardar la captura"; }

int h64_xenos_save_backbuffer(IDirect3DDevice9 *, const char *) { return 1; }
