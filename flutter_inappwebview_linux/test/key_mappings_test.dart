import 'package:flutter/services.dart';
import 'package:flutter_inappwebview_linux/src/in_app_webview/key_mappings.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  group('getX11Keysym', () {
    test('Hebrew letters get the Unicode keysym, not the Arabic block', () {
      const key = LogicalKeyboardKey(0x000005d0);
      expect(getX11Keysym(key, 'א'), 0x010005d0);
      expect(getX11Keysym(key, 'ת'), 0x010005ea);
      // U+05D4 sent bare is XK_Arabic_ha.
      expect(getX11Keysym(key, 'ה'), isNot(0x05d4));
      expect(getX11Keysym(key, 'ה'), 0x010005d4);
    });

    test('ASCII and Latin-1 keep their own code point', () {
      expect(getX11Keysym(LogicalKeyboardKey.keyA, 'a'), 0x61);
      expect(getX11Keysym(LogicalKeyboardKey.space, ' '), 0x20);
      expect(getX11Keysym(const LogicalKeyboardKey(0xe9), 'é'), 0xe9);
      expect(getX11Keysym(const LogicalKeyboardKey(0xa0), '\u00a0'), 0xa0);
      expect(getX11Keysym(const LogicalKeyboardKey(0xff), 'ÿ'), 0xff);
    });

    test('Cyrillic, Greek, the euro sign and non-BMP characters', () {
      expect(getX11Keysym(const LogicalKeyboardKey(0x416), 'Ж'), 0x01000416);
      expect(getX11Keysym(const LogicalKeyboardKey(0x3b1), 'α'), 0x010003b1);
      expect(getX11Keysym(const LogicalKeyboardKey(0x20ac), '€'), 0x010020ac);
      expect(
        getX11Keysym(const LogicalKeyboardKey(0x1f600), '\u{1f600}'),
        0x0101f600,
      );
    });

    test('control keys keep their named keysyms', () {
      expect(getX11Keysym(LogicalKeyboardKey.backspace, null), 0xff08);
      expect(getX11Keysym(LogicalKeyboardKey.backspace, '\b'), 0xff08);
      expect(getX11Keysym(LogicalKeyboardKey.delete, '\u007f'), 0xffff);
      expect(getX11Keysym(LogicalKeyboardKey.enter, '\r'), 0xff0d);
      expect(getX11Keysym(LogicalKeyboardKey.tab, '\t'), 0xff09);
      expect(getX11Keysym(LogicalKeyboardKey.arrowLeft, null), 0xff51);
      expect(getX11Keysym(LogicalKeyboardKey.f1, null), 0xffbe);
      expect(getX11Keysym(LogicalKeyboardKey.f12, null), 0xffc9);
    });

    test('keyLabel fallback uses the same rule', () {
      // No character (e.g. a dead key or IME preedit): the label decides.
      expect(getX11Keysym(const LogicalKeyboardKey(0x05d0), null), 0x010005d0);
      // keyLabel is upper case (as before): é -> É (Latin-1).
      expect(getX11Keysym(const LogicalKeyboardKey(0xe9), null), 0xc9);
      expect(getX11Keysym(LogicalKeyboardKey.keyA, null), 0x41);
    });
  });
}
