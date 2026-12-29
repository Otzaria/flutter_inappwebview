#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>
#include <wpe/wpe.h>
static int input_recent = 1;
/* stands in for the plugin; build with -rdynamic */
__attribute__((visibility("default"))) int aag_wpe_recent_input(void) { return input_recent; }
int main(int argc, char** argv) {
  gtk_init(&argc, &argv);
  GtkClipboard* c = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  struct wpe_pasteboard* p = wpe_pasteboard_get_singleton();
  struct wpe_pasteboard_string_pair pair = {{0, 0}, {0, 0}}; /* initialize() keeps a non-null data */
  struct wpe_pasteboard_string_map map = {&pair, 1};
  struct wpe_pasteboard_string out = {0, 0};
  wpe_pasteboard_string_initialize(&pair.type, "text/plain;charset=utf-8", 24);
  wpe_pasteboard_string_initialize(&pair.string, "copied \xd7\x90", 9);
  wpe_pasteboard_write(p, &map);
  gchar* t = gtk_clipboard_wait_for_text(c);
  if (!t || strcmp(t, "copied \xd7\x90")) return printf("FAIL write got=%s avail=%d\n", t ? t : "(null)", gtk_clipboard_wait_is_text_available(c)), 1;
  wpe_pasteboard_get_string(p, "text/plain", &out);
  if (out.length != 9) return puts("FAIL read"), 1;
  struct wpe_pasteboard_string_vector v = {0, 0};
  wpe_pasteboard_get_types(p, &v);
  if (v.length != 1) return puts("FAIL types"), 1;
  wpe_pasteboard_string_vector_free(&v);
  input_recent = 0;
  wpe_pasteboard_string_initialize(&pair.string, "no input", 8);
  wpe_pasteboard_write(p, &map);
  t = gtk_clipboard_wait_for_text(c);
  if (!t || strcmp(t, "copied \xd7\x90")) return puts("FAIL write without input"), 1;
  puts("PASS");
  return 0;
}
