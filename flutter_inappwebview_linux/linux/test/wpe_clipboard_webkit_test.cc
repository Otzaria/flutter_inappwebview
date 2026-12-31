#include <gtk/gtk.h>
#include <wpe/headless/wpe-headless.h>
#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>

#include <chrono>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

#include "../wpe_clipboard/wpe_clipboard.h"

using namespace flutter_inappwebview_plugin;

namespace {

void check(bool success, const char* message) {
  if (!success) throw std::runtime_error(message);
}

void until(const std::function<bool()>& done, const char* message) {
  const auto deadline = g_get_monotonic_time() + 12 * G_USEC_PER_SEC;
  while (!done()) {
    check(g_get_monotonic_time() < deadline, message);
    if (!g_main_context_iteration(nullptr, false)) g_usleep(1000);
  }
}

std::string clipboardText() {
  auto* text = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
  std::string result = text ? text : "";
  g_free(text);
  return result;
}

void setClipboard(const char* text) {
  gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text, -1);
}

struct View {
  WebKitWebView* view;
  WPEView* wpe;
  bool loaded = false;

  explicit View(WPEDisplay* display)
      : view(WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, nullptr))),
        wpe(webkit_web_view_get_wpe_view(view)) {
    g_signal_connect(wpe, "buffer-rendered", G_CALLBACK(+[](WPEView* view, WPEBuffer* buffer,
                                                           gpointer) {
      wpe_view_buffer_released(view, buffer);
    }), nullptr);
    g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event,
                                                         gpointer data) {
      if (event == WEBKIT_LOAD_FINISHED) static_cast<View*>(data)->loaded = true;
    }), this);
    wpe_toplevel_resize(wpe_view_get_toplevel(wpe), 480, 320);
    wpe_view_map(wpe);
    wpe_view_focus_in(wpe);
    webkit_web_view_load_html(view, R"HTML(<!doctype html><style>button{width:100px;height:40px}</style>
<main><button onclick="navigator.clipboard.writeText('by click').then(() => document.title = 'wrote')">Copy</button>
<div id="sample" tabindex="0">copy שלום</div><textarea id="main"></textarea>
<iframe src="data:text/html,%3Ctextarea autofocus oninput='parent.postMessage(this.value,%22*%22)'%3E%3C/textarea%3E"></iframe></main>
<script> window.frameText = ''; addEventListener('message', e => { frameText = e.data; }); </script>)HTML",
                             "https://clipboard.test/");
    until([this] { return loaded; }, "page did not load");
  }

  ~View() { g_object_unref(view); }

  std::string run(const char* body) {
    struct Result { bool done = false; std::string value; } output;
    webkit_web_view_call_async_javascript_function(
        view, body, -1, nullptr, nullptr, nullptr, nullptr,
        +[](GObject* source, GAsyncResult* result, gpointer data) {
          auto& output = *static_cast<Result*>(data);
          GError* error = nullptr;
          auto* value = webkit_web_view_call_async_javascript_function_finish(
              WEBKIT_WEB_VIEW(source), result, &error);
          if (value) {
            auto* text = jsc_value_to_string(value);
            output.value = text;
            g_free(text);
            g_object_unref(value);
          } else if (error) {
            output.value = error->message;
          }
          g_clear_error(&error);
          output.done = true;
        }, &output);
    until([&] { return output.done; }, "JavaScript did not return");
    return output.value;
  }

  void click(double x, double y) {
    const auto timestamp = static_cast<guint32>(g_get_monotonic_time() / 1000);
    for (auto type : {WPE_EVENT_POINTER_DOWN, WPE_EVENT_POINTER_UP}) {
      auto* event = wpe_event_pointer_button_new(type, wpe, WPE_INPUT_SOURCE_MOUSE, timestamp,
          WPE_MODIFIER_POINTER_BUTTON1, 1, x, y, type == WPE_EVENT_POINTER_DOWN ? 1 : 0);
      wpe_view_event(wpe, event);
      wpe_event_unref(event);
    }
  }

  void edit(const char* command) { webkit_web_view_execute_editing_command(view, command); }
};

void verifyClipboard(WPEDisplay* display, bool systemClipboard) {
  View parent(display);
  check(UsesPluginWpeClipboard() && UsesSystemWpeClipboard() == systemClipboard,
        "unexpected WPE clipboard capability");
  setClipboard("sentinel");
  parent.run("sample.focus(); getSelection().selectAllChildren(sample); return true;");
  parent.edit(WEBKIT_EDITING_COMMAND_COPY);
  parent.run("return true;");
  check(clipboardText() == (systemClipboard ? "copy שלום" : "sentinel"),
        "native copy must complete without crossing the clipboard capability boundary");
  if (!systemClipboard) return;

  View other(display);
  parent.click(30, 25);
  until([&] { return clipboardText() == "by click"; }, "real page activation did not write");
  const char* attemptWrite = R"JS(
    try { await navigator.clipboard.writeText('forced'); return 'wrote'; }
    catch (error) { return error.name; }
  )JS";
  check(other.run(attemptWrite) == "NotAllowedError" && clipboardText() == "by click",
        "host evaluation in a peer view must not authorize clipboard writes");
  check(parent.run(attemptWrite) == "NotAllowedError" && clipboardText() == "by click",
        "host evaluation in the same view must not authorize clipboard writes");

  setClipboard("הדבקה\nשורה\n");
  parent.run("document.getElementById('main').focus(); return true;");
  parent.edit(WEBKIT_EDITING_COMMAND_PASTE_AS_PLAIN_TEXT);
  check(parent.run("return document.getElementById('main').value;") == "הדבקה\nשורה\n",
        "native paste must preserve non-ASCII text and trailing newlines");
  setClipboard("");
  parent.run("document.getElementById('main').select(); return true;");
  parent.edit(WEBKIT_EDITING_COMMAND_PASTE_AS_PLAIN_TEXT);
  check(parent.run("return document.getElementById('main').value;") == "הדבקה\nשורה\n",
        "an empty clipboard must leave the selected text intact");
  const auto rect = parent.run("const iframe = document.querySelector('iframe'); const r = iframe.getBoundingClientRect(); return r.x + ',' + r.y;");
  const auto split = rect.find(',');
  check(split != std::string::npos, "missing frame coordinates");
  parent.click(std::stod(rect.substr(0, split)) + 20, std::stod(rect.substr(split + 1)) + 20);
  check(parent.run("return document.activeElement.tagName;") == "IFRAME", "frame was not focused");
  setClipboard("frame שלום");
  parent.edit(WEBKIT_EDITING_COMMAND_PASTE_AS_PLAIN_TEXT);
  until([&] { return parent.run("return frameText;") == "frame שלום"; },
        "native paste did not reach the focused cross-origin frame");

  std::string longText;
  for (int i = 0; i < 1000; ++i) longText.append(99, 'x').append("\n");
  setClipboard(longText.c_str());
  parent.run("const main = document.getElementById('main'); main.value = ''; main.focus(); return true;");
  const auto start = std::chrono::steady_clock::now();
  parent.edit(WEBKIT_EDITING_COMMAND_PASTE_AS_PLAIN_TEXT);
  check(parent.run("return document.getElementById('main').value;") == longText,
        "long multiline paste changed the input text");
  std::cout << "100 KB multiline paste: "
            << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
            << " seconds\n";

  other.run("const field = document.getElementById('main'); field.value = 'untouched'; return true;");
  setClipboard("original view only");
  parent.edit(WEBKIT_EDITING_COMMAND_PASTE_AS_PLAIN_TEXT);
  wpe_view_focus_out(parent.wpe);
  wpe_view_focus_in(other.wpe);
  check(other.run("const field = document.getElementById('main'); field.focus(); return field.value;")
            == "untouched",
        "a paste issued before switching views must not edit the new view");
}

}  // namespace

int main(int argc, char** argv) {
  gtk_init(&argc, &argv);
  auto* display = wpe_display_headless_new();
  try {
    InstallWpeClipboard();
    check(wpe_display_connect(display, nullptr), "could not connect the display");
    verifyClipboard(display, argc == 2 && std::string(argv[1]) == "--system-clipboard");
    g_object_unref(display);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    g_object_unref(display);
    return 1;
  }
}
