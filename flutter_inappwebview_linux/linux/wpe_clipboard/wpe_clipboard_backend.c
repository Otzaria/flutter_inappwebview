/* libWPEBackend-default.so: clipboard only.
 * WPE Platform needs no WPE backend, but WebKit's pasteboard still asks libwpe
 * for one; with none on disk libwpe aborts the whole process on any copy. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <string.h>
#include <wpe/wpe.h>

static GtkClipboard* clipboard(void) { return gtk_clipboard_get(GDK_SELECTION_CLIPBOARD); }

static void* initialize(struct wpe_pasteboard* p) { return p; }

static void get_types(void* data, struct wpe_pasteboard_string_vector* out) {
  out->strings = NULL;
  out->length = 0;
  if (!gtk_clipboard_wait_is_text_available(clipboard())) return;
  out->strings = calloc(1, sizeof(*out->strings));
  if (!out->strings) return;
  wpe_pasteboard_string_initialize(&out->strings[0], "text/plain;charset=utf-8", 24);
  out->length = 1;
}

static void get_string(void* data, const char* type, struct wpe_pasteboard_string* out) {
  if (!g_str_has_prefix(type, "text/plain")) return;
  gchar* text = gtk_clipboard_wait_for_text(clipboard());
  if (text) wpe_pasteboard_string_initialize(out, text, strlen(text));
  g_free(text);
}

// WebKit counts scripts the host runs as a user action, so a page could write
// with nobody touching it. A write passes only shortly after real input, as the
// plugin recorded it from the native events; otherwise, or if the plugin cannot
// be asked, it is dropped and the clipboard keeps what it had.
static int allowed(void) {
  int (*recent)(void) = (int (*)(void))dlsym(RTLD_DEFAULT, "aag_wpe_recent_input");
  return recent && recent();
}

static void write_map(void* data, struct wpe_pasteboard_string_map* map) {
  if (!allowed()) return;
  for (uint64_t i = 0; i < map->length; i++) {
    const struct wpe_pasteboard_string* t = &map->pairs[i].type;
    const struct wpe_pasteboard_string* s = &map->pairs[i].string;
    if (t->length >= 10 && !memcmp(t->data, "text/plain", 10) && s->length) {
      gtk_clipboard_set_text(clipboard(), s->data, (gint)s->length);
      gtk_clipboard_store(clipboard());
      return;
    }
  }
}

static struct wpe_pasteboard_interface pasteboard = {initialize, get_types, get_string, write_map};

static void* load_object(const char* name) {
  return strcmp(name, "_wpe_pasteboard_interface") ? NULL : &pasteboard;
}

__attribute__((visibility("default")))
struct wpe_loader_interface _wpe_loader_interface = {load_object};
