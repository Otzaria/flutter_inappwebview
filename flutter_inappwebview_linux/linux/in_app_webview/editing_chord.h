#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_EDITING_CHORD_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_EDITING_CHORD_H_
#include <stdint.h>

// Editing chords on a layout whose key types no ASCII (Hebrew, Cyrillic, ...):
// go by the key's place (X11 keycode). Latin layouts keep their own letters.
// custom_platform_view.dart applies the same rule when it routes the key.
static inline int64_t EditingChordKeysym(int64_t keysym, int scan_code) {
  if (keysym >= 0x20 && keysym <= 0x7e) return keysym;
  switch (scan_code) {
    case 38: return 'a';
    case 54: return 'c';
    case 55: return 'v';
    case 53: return 'x';
    case 29: return 'y';
    case 52: return 'z';
    default: return keysym;
  }
}
#endif
