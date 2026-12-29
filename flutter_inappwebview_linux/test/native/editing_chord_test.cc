// g++ -I../../linux/in_app_webview editing_chord_test.cc && ./a.out
#include <assert.h>
#include "editing_chord.h"
int main() {
  assert(EditingChordKeysym(0x5d4, 55) == 'v');    // Hebrew he on the V key
  assert(EditingChordKeysym(0x5d1, 54) == 'c');
  assert(EditingChordKeysym(0x5e9, 38) == 'a');
  assert(EditingChordKeysym('a', 24) == 'a');      // AZERTY: Q place types a
  assert(EditingChordKeysym('.', 55) == '.');      // Dvorak: V place
  assert(EditingChordKeysym(0xff08, 22) == 0xff08);  // Backspace
  return 0;
}
