// dladdr is a GNU extension declared only under _GNU_SOURCE.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "wpe_clipboard_backend.h"

#include <dlfcn.h>
#include <gtk/gtk.h>
#include <wpe/wpe.h>

#include <cstdlib>
#include <cstring>

namespace {

// Kept per process: a pasteboard write does not say which view it comes from.
gint64 last_input_us = 0;

GtkClipboard* Clipboard() { return gtk_clipboard_get(GDK_SELECTION_CLIPBOARD); }

void* Initialize(struct wpe_pasteboard* pasteboard) { return pasteboard; }

void GetTypes(void*, struct wpe_pasteboard_string_vector* out) {
  out->strings = nullptr;
  out->length = 0;
  if (!gtk_clipboard_wait_is_text_available(Clipboard())) return;
  // libwpe frees it with free().
  out->strings = static_cast<wpe_pasteboard_string*>(calloc(1, sizeof(*out->strings)));
  if (out->strings == nullptr) return;
  constexpr char kType[] = "text/plain;charset=utf-8";
  wpe_pasteboard_string_initialize(&out->strings[0], kType, strlen(kType));
  out->length = 1;
}

void GetString(void*, const char* type, struct wpe_pasteboard_string* out) {
  if (!g_str_has_prefix(type, "text/plain")) return;
  gchar* text = gtk_clipboard_wait_for_text(Clipboard());
  if (text != nullptr) wpe_pasteboard_string_initialize(out, text, strlen(text));
  g_free(text);
}

void Write(void*, struct wpe_pasteboard_string_map* map) {
  // WebKit counts scripts the host runs as a user action, so a page could write
  // with nobody touching it. Without recent input the clipboard keeps its text.
  if (last_input_us == 0 || g_get_monotonic_time() - last_input_us >= G_USEC_PER_SEC) return;
  for (uint64_t i = 0; i < map->length; i++) {
    const auto& type = map->pairs[i].type;
    const auto& text = map->pairs[i].string;
    if (type.length >= 10 && memcmp(type.data, "text/plain", 10) == 0 && text.length > 0) {
      gtk_clipboard_set_text(Clipboard(), text.data, static_cast<gint>(text.length));
      gtk_clipboard_store(Clipboard());
      return;
    }
  }
}

struct wpe_pasteboard_interface pasteboard = {Initialize, GetTypes, GetString, Write,
                                              nullptr,    nullptr,  nullptr,   nullptr};

void* LoadObject(const char* name) {
  return strcmp(name, "_wpe_pasteboard_interface") == 0 ? &pasteboard : nullptr;
}

}  // namespace

extern "C" {  // a block: GCC warns about 'extern "C"' on a definition with a value
__attribute__((visibility("default"))) struct wpe_loader_interface _wpe_loader_interface = {
    LoadObject, nullptr, nullptr, nullptr, nullptr};
}

namespace flutter_inappwebview_plugin {

bool InstallWpeClipboardBackend() {
  Dl_info info;
  return dladdr(reinterpret_cast<void*>(&InstallWpeClipboardBackend), &info) != 0 &&
         info.dli_fname != nullptr && wpe_loader_init(info.dli_fname);
}

void NoteWpeClipboardUserInput() { last_input_us = g_get_monotonic_time(); }

}  // namespace flutter_inappwebview_plugin
