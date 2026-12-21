#ifndef FLUTTER_INAPPWEBVIEW_INPUT_METHOD_DELETION_H_
#define FLUTTER_INAPPWEBVIEW_INPUT_METHOD_DELETION_H_

#include <glib.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>

namespace flutter_inappwebview_plugin {

struct InputMethodDeletion {
  gint offset;
  guint count;
};

// GTK counts code points from the insertion cursor. WebKit counts UTF-16
// units from the start of the selection. Both surrounding indexes are bytes.
inline std::optional<InputMethodDeletion> ConvertInputMethodDeletion(
    const char* text, guint cursor, guint anchor, gint offset, gint count) {
  if (!text || count < 0 || !g_utf8_validate(text, -1, nullptr)) return std::nullopt;
  const auto bytes = strlen(text);
  if (cursor > bytes || anchor > bytes ||
      !g_utf8_validate(text, cursor, nullptr) ||
      !g_utf8_validate(text, anchor, nullptr)) return std::nullopt;
  const int64_t start = g_utf8_pointer_to_offset(text, text + cursor) + int64_t{offset};
  const int64_t end = start + count;
  if (start < 0 || end > g_utf8_strlen(text, -1)) return std::nullopt;
  auto units = [text](const char* end) -> int64_t {
    int64_t result = 0;
    for (auto* p = text; p < end; p = g_utf8_next_char(p)) {
      result += g_utf8_get_char(p) > 0xffff ? 2 : 1;
    }
    return result;
  };
  const auto first = units(g_utf8_offset_to_pointer(text, start));
  const auto last = units(g_utf8_offset_to_pointer(text, end));
  const auto relative = first - units(text + std::min(cursor, anchor));
  if (relative < std::numeric_limits<gint>::min() ||
      relative > std::numeric_limits<gint>::max() ||
      last - first > std::numeric_limits<guint>::max()) return std::nullopt;
  return InputMethodDeletion{static_cast<gint>(relative), static_cast<guint>(last - first)};
}

}  // namespace flutter_inappwebview_plugin
#endif
