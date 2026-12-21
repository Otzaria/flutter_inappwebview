#include "../in_app_webview/input_method_deletion.h"
#include <cassert>
#include <climits>
#include <iostream>

using flutter_inappwebview_plugin::ConvertInputMethodDeletion;

int main() {
  auto check = [](const char* text, guint cursor, guint anchor, gint offset,
                  gint count, gint expectedOffset, guint expectedCount) {
    auto result = ConvertInputMethodDeletion(text, cursor, anchor, offset, count);
    assert(result && result->offset == expectedOffset && result->count == expectedCount);
  };
  check("a😀", 5, 5, -1, 1, -2, 2);
  check("א😀ב", 6, 6, -2, 1, -3, 1);
  check("א😀ב", 2, 2, 0, 2, 0, 3);
  check("a😀b", 1, 1, 1, 1, 2, 1);
  check("a😀b", 5, 1, -1, 1, 0, 2);
  check("a😀b", 1, 5, 0, 1, 0, 2);
  check("a😀", 5, 5, -1, 0, -2, 0);
  check("", 0, 0, 0, 0, 0, 0);
  assert(!ConvertInputMethodDeletion(nullptr, 0, 0, 0, 1));
  assert(!ConvertInputMethodDeletion("a😀", 2, 2, 0, 1));
  assert(!ConvertInputMethodDeletion("a😀", 5, 9, 0, 1));
  assert(!ConvertInputMethodDeletion("a😀", 5, 5, -3, 1));
  assert(!ConvertInputMethodDeletion("a😀", 5, 5, 0, 1));
  assert(!ConvertInputMethodDeletion("a😀", 5, 5, INT_MAX, INT_MAX));
  assert(!ConvertInputMethodDeletion("a😀", 5, 5, INT_MIN, 1));
  assert(!ConvertInputMethodDeletion("a", 0, 0, 0, -1));
  assert(!ConvertInputMethodDeletion("\xff", 0, 0, 0, 1));
  std::cout << "Input method Unicode deletion tests passed\n";
}
