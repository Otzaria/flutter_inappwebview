#include "wpe_clipboard.h"

#ifdef HAVE_WPE_PLATFORM
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <wpe/webkit.h>
#include <wpe/wpe.h>

#include <cstdlib>
#include <cstring>

namespace {

constexpr char kText[] = "text/plain";
constexpr char kUtf8Text[] = "text/plain;charset=utf-8";

enum class ClipboardMode { Unchanged, WebKitOnly, SystemText };
ClipboardMode mode = ClipboardMode::Unchanged;

GtkClipboard* systemClipboard() {
  auto* display = gdk_display_get_default();
  return display ? gtk_clipboard_get_for_display(display, GDK_SELECTION_CLIPBOARD) : nullptr;
}

void* initialize(wpe_pasteboard* pasteboard) { return pasteboard; }

void getTypes(void*, wpe_pasteboard_string_vector* out) {
  *out = {};
  auto* clipboard = systemClipboard();
  if (!clipboard || !gtk_clipboard_wait_is_text_available(clipboard)) return;
  out->strings = static_cast<wpe_pasteboard_string*>(std::calloc(1, sizeof(*out->strings)));
  if (!out->strings) return;
  wpe_pasteboard_string_initialize(out->strings, kUtf8Text, sizeof(kUtf8Text) - 1);
  out->length = 1;
}

void getString(void*, const char* type, wpe_pasteboard_string* out) {
  if (std::strcmp(type, kText) != 0 && std::strcmp(type, kUtf8Text) != 0) return;
  auto* clipboard = systemClipboard();
  if (!clipboard) return;
  gchar* text = gtk_clipboard_wait_for_text(clipboard);
  if (!text) return;
  wpe_pasteboard_string_initialize(out, text, std::strlen(text));
  g_free(text);
}

bool matches(const wpe_pasteboard_string& type, const char* name, size_t length) {
  return type.length == length && std::memcmp(type.data, name, length) == 0;
}

void write(void*, wpe_pasteboard_string_map* contents) {
  auto* clipboard = systemClipboard();
  if (!clipboard) return;
  for (uint64_t index = 0; index < contents->length; ++index) {
    const auto& pair = contents->pairs[index];
    if (!matches(pair.type, kText, sizeof(kText) - 1) &&
        !matches(pair.type, kUtf8Text, sizeof(kUtf8Text) - 1)) {
      continue;
    }
    if (pair.string.length > G_MAXINT) return;
    gtk_clipboard_set_text(clipboard, pair.string.length ? pair.string.data : "",
                           static_cast<int>(pair.string.length));
    gtk_clipboard_store(clipboard);
    return;
  }
}

wpe_pasteboard_interface pasteboard = {initialize, getTypes, getString, write,
                                      nullptr, nullptr, nullptr, nullptr};

void* loadObject(const char* name) {
  // A null pasteboard interface selects libwpe's internal clipboard. Expose the
  // OS clipboard only when WebKit verifies genuine gestures on the source document.
  return mode == ClipboardMode::SystemText && std::strcmp(name, "_wpe_pasteboard_interface") == 0
             ? &pasteboard : nullptr;
}

}  // namespace

extern "C" {
__attribute__((visibility("default"))) wpe_loader_interface _wpe_loader_interface = {
    loadObject, nullptr, nullptr, nullptr, nullptr};
}
#endif

namespace flutter_inappwebview_plugin {

void InstallWpeClipboard() {
#ifdef HAVE_WPE_PLATFORM
  if (wpe_loader_get_loaded_implementation_library_name() || g_getenv("WPE_BACKEND_LIBRARY")) {
    return;
  }
  const bool hasNativeTextClipboard =
      dlsym(RTLD_DEFAULT, "webkit_otzaria_wpe_text_clipboard_v1") != nullptr;
  const bool usesLegacyPasteboard = webkit_get_major_version() == 2 && webkit_get_minor_version() == 48;
  if (!hasNativeTextClipboard && !usesLegacyPasteboard) return;

  if (void* defaultBackend = dlopen("libWPEBackend-default.so", RTLD_LAZY | RTLD_LOCAL)) {
    dlclose(defaultBackend);
    return;
  }
  Dl_info info{};
  if (dladdr(reinterpret_cast<void*>(&InstallWpeClipboard), &info) == 0 || !info.dli_fname) return;

  mode = hasNativeTextClipboard && systemClipboard()
      ? ClipboardMode::SystemText : ClipboardMode::WebKitOnly;
  if (!wpe_loader_init(info.dli_fname)) mode = ClipboardMode::Unchanged;
#endif
}

bool UsesPluginWpeClipboard() {
#ifdef HAVE_WPE_PLATFORM
  return mode != ClipboardMode::Unchanged;
#else
  return false;
#endif
}

bool UsesSystemWpeClipboard() {
#ifdef HAVE_WPE_PLATFORM
  return mode == ClipboardMode::SystemText && systemClipboard();
#else
  return false;
#endif
}

}  // namespace flutter_inappwebview_plugin
