// Clipboard, paste and context menu against the real WPE runtime.
#include <gtk/gtk.h>
#include <wpe/headless/wpe-headless.h>
#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>

#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

#include "../in_app_webview/paste_text.h"
#include "../in_app_webview/user_content_controller.h"
#include "../wpe_clipboard/wpe_clipboard_backend.h"
#include "page_scripts_under_test.inc"

using flutter_inappwebview_plugin::InsertPastedText;
using flutter_inappwebview_plugin::InstallWpeClipboardBackend;
using flutter_inappwebview_plugin::NoteWpeClipboardUserInput;
using flutter_inappwebview_plugin::PluginScript;
using flutter_inappwebview_plugin::UserContentController;
using flutter_inappwebview_plugin::UserScriptInjectionTime;

// The rest of these two classes converts Flutter values, which this test has none of.
namespace flutter_inappwebview_plugin {
ContentWorld::ContentWorld(const std::string& name) : name(name) {}
UserScript::UserScript(const std::optional<std::string>& groupName, const std::string& source,
                       UserScriptInjectionTime injectionTime, bool forMainFrameOnly,
                       const std::optional<std::vector<std::string>>& allowedOriginRules,
                       std::shared_ptr<ContentWorld> contentWorld)
    : groupName(groupName), source(source), injectionTime(injectionTime),
      forMainFrameOnly(forMainFrameOnly), allowedOriginRules(allowedOriginRules),
      contentWorld(contentWorld) {}
bool UserScript::operator==(const UserScript& other) const { return source == other.source; }
}  // namespace flutter_inappwebview_plugin

namespace {

constexpr char kPage[] = R"HTML(<!doctype html><style>*{margin:0}</style>
<button id=b style="position:absolute;left:0;top:0;width:100px;height:40px"></button>
<textarea id=a style="position:absolute;left:0;top:50px;width:300px;height:60px"></textarea>
<input id=i style="position:absolute;left:0;top:120px">
<iframe id=f style="position:absolute;left:0;top:150px" srcdoc="<textarea id=t></textarea>"></iframe>
<script>
var events = [], wrote = '';
for (const type of ['beforeinput', 'input', 'change'])
  a.addEventListener(type, e => events.push(type + ':' + e.isTrusted));
b.onclick = () => navigator.clipboard.writeText('from button \u05d0')
    .then(() => wrote = 'yes', e => wrote = e.name);
</script>)HTML";

void Require(bool value, const std::string& message) {
  if (!value) throw std::runtime_error(message);
}

void Until(const std::function<bool()>& done, const std::string& what, int seconds = 15) {
  const gint64 deadline = g_get_monotonic_time() + seconds * G_USEC_PER_SEC;
  while (!done()) {
    Require(g_get_monotonic_time() < deadline, "Timed out: " + what);
    if (!g_main_context_iteration(nullptr, FALSE)) g_usleep(1000);
  }
}

void Wait(int milliseconds) {
  const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
  while (g_get_monotonic_time() < end) {
    if (!g_main_context_iteration(nullptr, FALSE)) g_usleep(1000);
  }
}

std::string ClipboardText() {
  gchar* text = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
  std::string result = text ? text : "";
  g_free(text);
  return result;
}

struct Page {
  WebKitWebView* view;
  WPEView* wpe;
  std::unique_ptr<UserContentController> scripts;
  int loads = 0, menus = 0, menu_flags = -1;

  // With a related page, share its script manager as InAppWebView does.
  explicit Page(WPEDisplay* display, Page* related = nullptr) {
    view = WEBKIT_WEB_VIEW(
        related == nullptr
            ? g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, nullptr)
            : g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, "related-view", related->view,
                           "user-content-manager",
                           webkit_web_view_get_user_content_manager(related->view), nullptr));
    wpe = webkit_web_view_get_wpe_view(view);
    g_signal_connect(wpe, "buffer-rendered",
                     G_CALLBACK(+[](WPEView* v, WPEBuffer* buffer, gpointer) {
                       wpe_view_buffer_released(v, buffer);
                     }), nullptr);
    WebKitUserContentManager* manager = webkit_web_view_get_user_content_manager(view);
    scripts = std::make_unique<UserContentController>(view);
    auto add = [this](const char* source, const char* world) {
      scripts->addPluginScript(std::make_unique<PluginScript>(
          "test", source, UserScriptInjectionTime::atDocumentStart, false, std::nullopt,
          std::make_shared<flutter_inappwebview_plugin::ContentWorld>(world)));
    };
    add(kClipboardWriteJs, "page");
    add(kContextMenuProbeJs, "menu-test");
    const bool registered = webkit_user_content_manager_register_script_message_handler(
        manager, "aagContextMenu", "menu-test");
    Require(registered == (related == nullptr), "register the menu handler once per manager");
    g_signal_connect(manager, "script-message-received::aagContextMenu",
                     G_CALLBACK(+[](WebKitUserContentManager*, JSCValue* value, gpointer data) {
                       auto* self = static_cast<Page*>(data);
                       ++self->menus;
                       self->menu_flags = jsc_value_to_int32(value);
                     }), this);
    g_signal_connect(view, "load-changed",
                     G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, gpointer data) {
                       if (event == WEBKIT_LOAD_FINISHED) ++static_cast<Page*>(data)->loads;
                     }), this);
    wpe_toplevel_resize(wpe_view_get_toplevel(wpe), 400, 400);
    wpe_view_map(wpe);
    wpe_view_focus_in(wpe);
    Load();
  }
  void Load() {
    const int before = loads;
    webkit_web_view_load_html(view, kPage, "http://clipboard.test/");
    Until([this, before] { return loads > before; }, "page load");
    Until([this] { return Js("!!f.contentDocument.getElementById('t')") == "true"; }, "frame load");
  }
  ~Page() {
    scripts.reset();
    g_signal_handlers_disconnect_by_data(view, this);
    g_signal_handlers_disconnect_by_data(webkit_web_view_get_user_content_manager(view), this);
    g_object_unref(view);
  }

  std::string Js(const std::string& script) {
    struct Result { bool done = false; std::string text; } result;
    webkit_web_view_evaluate_javascript(
        view, script.c_str(), -1, nullptr, nullptr, nullptr,
        +[](GObject* source, GAsyncResult* async, gpointer data) {
          auto* out = static_cast<Result*>(data);
          GError* error = nullptr;
          JSCValue* value =
              webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source), async, &error);
          if (value != nullptr) {
            gchar* text = jsc_value_to_string(value);
            out->text = text;
            g_free(text);
            g_object_unref(value);
          } else {
            out->text = std::string("error: ") + error->message;
            g_error_free(error);
          }
          out->done = true;
        }, &result);
    Until([&result] { return result.done; }, "script: " + script);
    return result.text;
  }
  void Expect(const std::string& script, const std::string& expected, const std::string& what) {
    std::string actual;
    try {
      Until([&] { return (actual = Js(script)) == expected; }, what, 5);
    } catch (const std::exception&) {
      throw std::runtime_error(what + ": expected " + expected.substr(0, 200) + ", got " +
                               actual.substr(0, 200));
    }
  }
  void Click(int button, double x, double y) {
    const auto time = static_cast<guint32>(g_get_monotonic_time() / 1000);
    const auto held = static_cast<WPEModifiers>(1u << (7 + button));
    auto send = [this](WPEEvent* event) {
      wpe_view_event(wpe, event);
      wpe_event_unref(event);
    };
    send(wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, wpe, WPE_INPUT_SOURCE_MOUSE, time,
                                    static_cast<WPEModifiers>(0), x, y, 0, 0));
    send(wpe_event_pointer_button_new(WPE_EVENT_POINTER_DOWN, wpe, WPE_INPUT_SOURCE_MOUSE, time,
                                      held, button, x, y, 1));
    send(wpe_event_pointer_button_new(WPE_EVENT_POINTER_UP, wpe, WPE_INPUT_SOURCE_MOUSE, time,
                                      held, button, x, y, 0));
  }
};

void Copy(Page& page, const std::string& text) {
  page.Js("a.value = '" + text + "'; a.focus(); a.select()");
  webkit_web_view_execute_editing_command(page.view, WEBKIT_EDITING_COMMAND_COPY);
}

void TestCopy(Page& page) {
  NoteWpeClipboardUserInput();
  Copy(page, "copied \xd7\x90");
  Until([] { return ClipboardText() == "copied \xd7\x90"; }, "the copy reaches the clipboard");
  Wait(1100);
  Copy(page, "nobody touched it");
  Wait(500);
  Require(ClipboardText() == "copied \xd7\x90", "a write without recent input is dropped");
}

void TestPaste(Page& page) {
  page.Js("a.value = ''; events = []; a.focus()");
  InsertPastedText(page.view, "short\nline");
  page.Expect("a.value", "short\nline", "short paste");
  const std::string undo = page.Js("document.queryCommandEnabled('undo')");
  // WebKit sends an input event for each line; what matters is that all are its own.
  page.Expect("events.length > 1 && events.every(e => e.endsWith(':true'))", "true",
              "short paste sends trusted events only");

  page.Js("f.contentDocument.getElementById('t').focus()");
  InsertPastedText(page.view, "in the frame");
  page.Expect("f.contentDocument.getElementById('t').value", "in the frame",
              "paste goes to the focused frame");
  page.Expect("a.value", "short\nline", "the main frame keeps its text");

  std::string text;
  for (int line = 0; line < 1000; ++line) text += std::string(99, 'x') + "\n";
  page.Js("i.focus(); a.value = ''; a.focus(); events = []");
  const gint64 start = g_get_monotonic_time();
  InsertPastedText(page.view, text.c_str());
  page.Expect("a.value === ('x'.repeat(99) + '\\n').repeat(1000)", "true", "long paste");
  std::cout << "100 KB paste: " << (g_get_monotonic_time() - start) / 1000 << " ms\n";
  std::cout << "undo after a short paste: " << undo << "\n";
  page.Expect("document.queryCommandEnabled('undo')", undo, "undo as after a short paste");
  InsertPastedText(page.view, text.c_str());
  page.Expect("a.value.length", "200000", "second long paste");
  page.Js("i.focus()");
  page.Expect("events.filter(e => e.startsWith('change')).length", "1",
              "one change event for both pastes");
  page.Expect("events.every(e => e.endsWith(':true'))", "true",
              "long paste sends trusted events only");
}

void TestCopyButton(Page& page) {
  NoteWpeClipboardUserInput();
  page.Click(1, 20, 20);
  page.Expect("wrote", "yes", "the copy button's promise");
  Until([] { return ClipboardText() == "from button \xd7\x90"; }, "the copy button's text");
}

void TestContextMenu(Page& page) {
  page.Js("a.value = 'text'; a.focus(); a.select()");
  page.Click(3, 50, 80);
  Until([&page] { return page.menus == 1; }, "first right click");
  Require((page.menu_flags & 1) != 0, "the field is editable");
  page.Click(3, 350, 20);
  Until([&page] { return page.menus == 2; }, "second right click");
  Require((page.menu_flags & 1) == 0, "the page body is not editable");
  page.Js("wrote = ''");
  NoteWpeClipboardUserInput();
  page.Click(1, 20, 20);
  page.Expect("wrote", "yes", "the mouse still works after the menu");
  page.Js("document.addEventListener('contextmenu', e => e.preventDefault())");
  page.Click(3, 350, 20);
  Wait(500);
  Require(page.menus == 2, "no menu where the page handles the right click");
}

// Closing a popup must not take the scripts of the page that opened it.
void TestRelatedView(WPEDisplay* display, Page& page) {
  {
    Page popup(display, &page);
    popup.Expect("typeof navigator.clipboard.writeText", "function", "the popup's scripts");
  }
  page.Load();
  page.menus = 0;
  TestCopyButton(page);
  TestContextMenu(page);
}

}  // namespace

int main(int argc, char** argv) {
  gtk_init(&argc, &argv);
  const bool install = argc < 2 || std::string(argv[1]) != "--without-backend";
  try {
    if (install) Require(InstallWpeClipboardBackend(), "install the clipboard backend");
    WPEDisplay* display = wpe_display_headless_new();
    GError* error = nullptr;
    Require(wpe_display_connect(display, &error), "connect the headless display");
    {
      Page page(display);
      TestCopy(page);
      TestPaste(page);
      TestCopyButton(page);
      TestContextMenu(page);
      TestRelatedView(display, page);
    }
    g_object_unref(display);
  } catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << "\n";
    return 1;
  }
  std::cout << "PASS clipboard, paste and context menu on real WPE WebKit\n";
  return 0;
}
