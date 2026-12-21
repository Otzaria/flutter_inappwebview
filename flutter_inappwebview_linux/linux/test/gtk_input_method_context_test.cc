#include "../in_app_webview/gtk_input_method_context.h"

#ifdef HAVE_WPE_PLATFORM
#include <wpe/wpe-platform.h>
#include <wpe/headless/wpe-headless.h>
#else
#include <wpe/fdo.h>
#include <wpe/unstable/fdo-shm.h>
#endif

#include <chrono>
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace flutter_inappwebview_plugin;

#ifdef HAVE_WPE_PLATFORM
static WPEView* event_view = nullptr;
#endif

static void Require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

static void Until(const std::function<bool()>& done) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (!done()) {
    Require(std::chrono::steady_clock::now() < end, "Timed out waiting for GTK/WebKit");
    while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, FALSE);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

struct TestInput {
  GtkIMContext parent;
  int focus_in;
  int focus_out;
  int resets;
  int filtered;
  guint state;
  guint group;
  guint time;
  GdkRectangle cursor;
  const char* commit;
  const char* preedit;
  gchar* surrounding;
  int cursor_index;
  gboolean consume;
};
struct TestInputClass { GtkIMContextClass parent; };
G_DEFINE_TYPE(TestInput, test_input, GTK_TYPE_IM_CONTEXT)

static void test_input_class_init(TestInputClass* klass) {
  auto* im = GTK_IM_CONTEXT_CLASS(klass);
  im->focus_in = +[](GtkIMContext* input) { ++reinterpret_cast<TestInput*>(input)->focus_in; };
  im->focus_out = +[](GtkIMContext* input) { ++reinterpret_cast<TestInput*>(input)->focus_out; };
  im->reset = +[](GtkIMContext* input) { ++reinterpret_cast<TestInput*>(input)->resets; };
  im->set_cursor_location = +[](GtkIMContext* input, GdkRectangle* rect) {
    reinterpret_cast<TestInput*>(input)->cursor = *rect;
  };
  im->filter_keypress = +[](GtkIMContext* input, GdkEventKey* event) -> gboolean {
    auto* self = reinterpret_cast<TestInput*>(input);
    ++self->filtered;
    self->state = event->state;
    self->group = event->group;
    self->time = event->time;
    if (self->commit && event->type == GDK_KEY_PRESS) {
      g_signal_emit_by_name(self, "commit", self->commit);
    }
    return self->consume;
  };
  im->get_preedit_string = +[](GtkIMContext* input, gchar** text, PangoAttrList** attrs,
                              gint* cursor) {
    auto* self = reinterpret_cast<TestInput*>(input);
    if (text) *text = g_strdup(self->preedit ? self->preedit : "");
    if (attrs) *attrs = pango_attr_list_new();
    if (cursor) *cursor = 1;
  };
  im->set_surrounding = +[](GtkIMContext* input, const gchar* text, gint length, gint cursor) {
    auto* self = reinterpret_cast<TestInput*>(input);
    g_free(self->surrounding);
    self->surrounding = g_strndup(text, length < 0 ? strlen(text) : length);
    self->cursor_index = cursor;
  };
  G_OBJECT_CLASS(klass)->finalize = +[](GObject* object) {
    g_free(reinterpret_cast<TestInput*>(object)->surrounding);
    G_OBJECT_CLASS(test_input_parent_class)->finalize(object);
  };
}
static void test_input_init(TestInput*) {}

struct Host {
  GtkWidget* window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  GtkWidget* widget = gtk_drawing_area_new();
  Host() {
    gtk_widget_set_can_focus(widget, TRUE);
    gtk_container_add(GTK_CONTAINER(window), widget);
    gtk_widget_show_all(window);
    gtk_widget_grab_focus(widget);
    gdk_window_focus(gtk_widget_get_window(window), GDK_CURRENT_TIME);
    Until([&] { return gtk_widget_has_focus(widget); });
  }
  ~Host() { gtk_widget_destroy(window); }
};

static gboolean Filter(WebKitInputMethodContext* context, guint value = GDK_KEY_a,
                       guint code = 38, guint modifiers = 0, bool pressed = true, guint32 time = 42) {
#ifdef HAVE_WPE_PLATFORM
  auto* event = wpe_event_keyboard_new(
      pressed ? WPE_EVENT_KEYBOARD_KEY_DOWN : WPE_EVENT_KEYBOARD_KEY_UP,
      event_view, WPE_INPUT_SOURCE_KEYBOARD, time, static_cast<WPEModifiers>(modifiers), code, value);
  auto result = webkit_input_method_context_filter_key_event(context, event);
  wpe_event_unref(event);
  return result;
#else
  wpe_input_keyboard_event event = {};
  event.time = time;
  event.hardware_key_code = code;
  event.key_code = value;
  event.modifiers = modifiers;
  event.pressed = pressed;
  return webkit_input_method_context_filter_key_event(context, &event);
#endif
}

static void TestBridge() {
  Host host;
  auto* input = static_cast<TestInput*>(g_object_new(test_input_get_type(), nullptr));
  auto* context = CreateGtkInputMethodContext(host.widget, GTK_IM_CONTEXT(input));
  std::string committed;
  g_signal_connect(context, "committed", G_CALLBACK(+[](WebKitInputMethodContext*,
      const char* text, gpointer data) { *static_cast<std::string*>(data) += text; }), &committed);
  SetGtkInputMethodViewState(context, true, true);
  Require(input->focus_in == 0, "Non-editable content must not focus the IM");
  webkit_input_method_context_notify_focus_in(context);
  Require(input->focus_in == 1, "Editable view must focus GTK input");
  g_signal_emit_by_name(input, "commit", "שלום 👋 日本語");
  Require(committed == "שלום 👋 日本語", "Keyless dictation/Unicode commit lost or duplicated");
  committed.clear();
  input->commit = "a";
  input->consume = TRUE;
  Require(Filter(context), "Consumed IM key must be consumed by WebKit");
  Require(committed == "a", "Synchronous commit must be delivered once");
  input->commit = nullptr;
  input->consume = FALSE;
  Require(!Filter(context, GDK_KEY_Left, 113, 1 | 2 | 4 | 8), "Unhandled key was consumed");
  Require(input->state == (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK),
          "WPE/GDK modifier conversion is incorrect");

  auto* original = gdk_event_new(GDK_KEY_PRESS);
  original->key.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(host.widget)));
  original->key.hardware_keycode = 38;
  original->key.keyval = GDK_KEY_hebrew_aleph;
  original->key.state = 1u << 25;  // GTK IBus forward-event marker.
  original->key.group = 2;
  original->key.time = 777;
  gboolean handled = FALSE;
  g_signal_emit_by_name(host.widget, "key-press-event", &original->key, &handled);
  gdk_event_free(original);
  Filter(context, 0x05d0, 38, 0, true, 777);
  Require(input->state == (1u << 25) && input->group == 2 && input->time == 777,
          "Original GTK IM forward flags/group/time were discarded");

  original = gdk_event_new(GDK_KEY_PRESS);
  original->key.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(host.widget)));
  original->key.hardware_keycode = 54;
  original->key.keyval = GDK_KEY_c;
  original->key.state = GDK_CONTROL_MASK;
  original->key.time = 100;
  g_signal_emit_by_name(host.widget, "key-press-event", &original->key, &handled);
  original->key.state = 0;
  original->key.time = 101;
  g_signal_emit_by_name(host.widget, "key-press-event", &original->key, &handled);
  gdk_event_free(original);
  Filter(context, GDK_KEY_c, 54, 0, true, 101);
  Require(input->state == 0 && input->time == 101,
          "Plain typing inherited a stale intercepted Ctrl+C event");

  int preedit_events = 0;
  for (const char* name : {"preedit-started", "preedit-changed", "preedit-finished"}) {
    g_signal_connect(context, name, G_CALLBACK(+[](WebKitInputMethodContext*, gpointer data) {
      ++*static_cast<int*>(data);
    }), &preedit_events);
  }
  input->preedit = "😀א";
  g_signal_emit_by_name(input, "preedit-start");
  g_signal_emit_by_name(input, "preedit-changed");
  gchar* text = nullptr;
  GList* underlines = nullptr;
  guint cursor = 0;
  webkit_input_method_context_get_preedit(context, &text, &underlines, &cursor);
  Require(std::string(text) == "😀א" && cursor == 2 && g_list_length(underlines) == 1,
          "Preedit text/cursor/underline not exposed to WebKit");
  g_free(text);
  g_list_free_full(underlines, reinterpret_cast<GDestroyNotify>(webkit_input_method_underline_free));
  g_signal_emit_by_name(input, "preedit-end");
  Require(preedit_events == 3, "Preedit lifecycle signals lost");
  SetGtkInputMethodOffset(context, 30, 40);
  webkit_input_method_context_notify_cursor_area(context, 5, 6, 2, 18);
  Require(input->cursor.x == 35 && input->cursor.y == 46 && input->cursor.height == 18,
          "Candidate rectangle ignored texture offset");
  webkit_input_method_context_notify_surrounding(context, "א😀ב", -1, 6, 6);
  Require(std::string(input->surrounding) == "א😀ב" && input->cursor_index == 6,
          "Surrounding text must preserve UTF-8 byte offsets");
  struct Deletion { int offset = 0; guint count = 0; } deletion;
  g_signal_connect(context, "delete-surrounding", G_CALLBACK(+[](WebKitInputMethodContext*,
      gint offset, guint count, gpointer data) {
    auto* deletion = static_cast<Deletion*>(data);
    deletion->offset = offset;
    deletion->count = count;
  }), &deletion);
  Require(gtk_im_context_delete_surrounding(GTK_IM_CONTEXT(input), -2, 1),
          "GTK surrounding deletion not accepted");
  Require(deletion.offset == -3 && deletion.count == 1, "Deletion offset must count UTF-16 units");
  Require(gtk_im_context_delete_surrounding(GTK_IM_CONTEXT(input), -1, 1),
          "Emoji deletion not accepted");
  Require(deletion.offset == -2 && deletion.count == 2, "Emoji deletion must cover both surrogates");
  webkit_input_method_context_set_input_purpose(context, WEBKIT_INPUT_PURPOSE_PASSWORD);
  GtkInputPurpose purpose;
  g_object_get(input, "input-purpose", &purpose, nullptr);
  Require(purpose == GTK_INPUT_PURPOSE_PASSWORD, "Password purpose not passed to GTK");
  Require(std::string(input->surrounding).empty(), "GTK retained surrounding text in password mode");
  webkit_input_method_context_set_input_hints(context, WEBKIT_INPUT_HINT_INHIBIT_OSK);
  GtkInputHints hints;
  g_object_get(input, "input-hints", &hints, nullptr);
  Require(hints == GTK_INPUT_HINT_INHIBIT_OSK, "Input hints not passed to GTK");
  for (const auto& state : {std::pair{false, true}, std::pair{true, false}}) {
    SetGtkInputMethodViewState(context, state.first, state.second);
    committed.clear();
    g_signal_emit_by_name(input, "commit", "must not leak");
    Require(committed.empty(), "Blurred/hidden view received commit");
    Require(!Filter(context), "Blurred/hidden view filtered keys");
    SetGtkInputMethodViewState(context, true, true);
    gboolean retrieved = TRUE;
    g_signal_emit_by_name(input, "retrieve-surrounding", &retrieved);
    Require(!retrieved, "Surrounding text leaked across blur/hide");
  }
  webkit_input_method_context_notify_focus_out(context);
  committed.clear();
  g_signal_emit_by_name(input, "commit", "must not leak");
  Require(committed.empty(), "Non-editable content received commit");
  webkit_input_method_context_notify_focus_in(context);
  SetGtkInputMethodHost(context, nullptr);
  committed.clear();
  g_signal_emit_by_name(input, "commit", "must not leak");
  Require(committed.empty(), "Detached host received commit");
  SetGtkInputMethodHost(context, host.widget);
  g_object_unref(context);
  g_signal_emit_by_name(input, "commit", "disposed");
  g_object_unref(input);
}

static void TestHostLifecycle() {
  Host first;
  auto* input = static_cast<TestInput*>(g_object_new(test_input_get_type(), nullptr));
  auto* context = CreateGtkInputMethodContext(first.widget, GTK_IM_CONTEXT(input));
  SetGtkInputMethodViewState(context, true, true);
  webkit_input_method_context_notify_focus_in(context);
  const int initial_focus = input->focus_in;
  {
    Host second;
    Until([&] { return input->focus_out == 1; });
    SetGtkInputMethodHost(context, second.widget);
    Require(input->focus_in == initial_focus + 1, "Rehosting did not focus the new GTK host");
    gtk_widget_hide(second.widget);
    gtk_widget_unrealize(second.widget);
    Require(input->focus_out == 2, "Unrealized GTK host retained IM focus");
    gtk_widget_show(second.widget);
    gtk_widget_grab_focus(second.widget);
    gdk_window_focus(gtk_widget_get_window(second.window), GDK_CURRENT_TIME);
    Until([&] { return input->focus_in == initial_focus + 2; });
  }
  Require(input->focus_out == 3, "Destroyed GTK host retained IM focus");
  Require(!Filter(context), "Destroyed GTK host filtered a key");
  g_object_unref(context);
  g_object_unref(input);
}

static void TestCompose() {
  Host host;
  auto* input = gtk_im_context_simple_new();
  auto* context = CreateGtkInputMethodContext(host.widget, input);
  SetGtkInputMethodViewState(context, true, true);
  webkit_input_method_context_notify_focus_in(context);
  std::string text;
  g_signal_connect(context, "committed", G_CALLBACK(+[](WebKitInputMethodContext*,
      const char* value, gpointer data) { *static_cast<std::string*>(data) += value; }), &text);
  Require(Filter(context, GDK_KEY_dead_acute, 48), "Dead key not consumed");
  Require(text.empty(), "Dead key committed too early");
  Require(Filter(context, GDK_KEY_e, 26), "Composed key not consumed");
  Require(text == "é", "GTK dead-key composition failed");
  g_object_unref(context);
  g_object_unref(input);
}

static std::string Evaluate(WebKitWebView* view, const char* script) {
  struct Result { bool ready = false; std::string value; std::string error; } result;
  webkit_web_view_evaluate_javascript(view, script, -1, nullptr, nullptr, nullptr,
      +[](GObject* source, GAsyncResult* task, gpointer data) {
        auto* result = static_cast<Result*>(data);
        GError* error = nullptr;
        auto* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source), task, &error);
        if (error) { result->error = error->message; g_error_free(error); }
        if (value) {
          gchar* string = jsc_value_to_string(value);
          result->value = string;
          g_free(string);
          g_object_unref(value);
        }
        result->ready = true;
      }, &result);
  Until([&] { return result.ready; });
  Require(result.error.empty(), result.error.c_str());
  return result.value;
}

static void TestWebKit(bool install) {
  Host host;
  GError* error = nullptr;
#ifdef HAVE_WPE_PLATFORM
  auto* display = wpe_display_headless_new();
  Require(wpe_display_connect(display, &error), "WPE headless connection failed");
  auto* view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, nullptr));
  auto* wpe = webkit_web_view_get_wpe_view(view);
  g_signal_connect(wpe, "buffer-rendered", G_CALLBACK(+[](WPEView* view, WPEBuffer* buffer, gpointer) {
    wpe_view_buffer_released(view, buffer);
  }), nullptr);
  wpe_view_map(wpe);
  wpe_view_focus_in(wpe);
#else
  (void)error;
  Require(wpe_loader_init("libWPEBackend-fdo-1.0.so"), "FDO loader failed");
  Require(wpe_fdo_initialize_shm(), "FDO SHM initialization failed");
  wpe_view_backend_exportable_fdo* exportable = nullptr;
  wpe_view_backend_exportable_fdo_client client = {};
  client.export_shm_buffer = +[](void* data, wpe_fdo_shm_exported_buffer* buffer) {
    auto* backend = *static_cast<wpe_view_backend_exportable_fdo**>(data);
    wpe_view_backend_exportable_fdo_dispatch_release_shm_exported_buffer(backend, buffer);
    wpe_view_backend_exportable_fdo_dispatch_frame_complete(backend);
  };
  exportable = wpe_view_backend_exportable_fdo_create(&client, &exportable, 360, 600);
  Require(exportable, "FDO exportable backend failed");
  auto* wpe = wpe_view_backend_exportable_fdo_get_view_backend(exportable);
  auto* backend = webkit_web_view_backend_new(wpe, +[](gpointer data) {
    wpe_view_backend_exportable_fdo_destroy(static_cast<wpe_view_backend_exportable_fdo*>(data));
  }, exportable);
  auto* view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "backend", backend, nullptr));
  wpe_view_backend_add_activity_state(wpe, wpe_view_activity_state_focused |
      wpe_view_activity_state_visible | wpe_view_activity_state_in_window);
#endif
  auto* input = static_cast<TestInput*>(g_object_new(test_input_get_type(), nullptr));
  auto* context = CreateGtkInputMethodContext(host.widget, GTK_IM_CONTEXT(input));
  SetGtkInputMethodViewState(context, true, true);
  if (install) webkit_web_view_set_input_method_context(view, context);
  bool loaded = false;
  g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event,
      gpointer data) { if (event == WEBKIT_LOAD_FINISHED) *static_cast<bool*>(data) = true; }), &loaded);
  webkit_web_view_load_html(view, "<input id=i><textarea id=t></textarea><div id=c contenteditable></div>"
      "<script>window.inputs=0;document.addEventListener('input',()=>inputs++)</script>", nullptr);
  Until([&] { return loaded; });
  Evaluate(view, "i.focus(); 'ok'");
  if (install) Until([&] { return input->focus_in != 0; });
  g_signal_emit_by_name(input, "commit", "שלום 👋");
  Require(Evaluate(view, "i.value") == "שלום 👋", "Real DOM lost keyless IM commit");
  Require(Evaluate(view, "String(inputs)") == "1", "Real DOM received duplicate commit");
  Evaluate(view, "i.value=''; inputs=0; window.keys=0; i.onkeydown=()=>keys++; 'ok'");
  auto dispatch = [&](guint key, guint code) {
#ifdef HAVE_WPE_PLATFORM
    auto* event = wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_DOWN, wpe,
        WPE_INPUT_SOURCE_KEYBOARD, 42, static_cast<WPEModifiers>(0), code, key);
    wpe_view_event(wpe, event);
    wpe_event_unref(event);
#else
    wpe_input_keyboard_event event = {};
    event.key_code = key;
    event.hardware_key_code = code;
    event.pressed = true;
    wpe_view_backend_dispatch_keyboard_event(wpe, &event);
#endif
  };
  input->commit = "a";
  input->consume = TRUE;
  dispatch(GDK_KEY_a, 38);
  Until([&] { return Evaluate(view, "i.value") == "a"; });
  Require(Evaluate(view, "String(inputs)") == "1", "WPE keyboard plus IM produced double input");
  input->commit = nullptr;
  input->consume = FALSE;
  dispatch(GDK_KEY_b, 56);
  Until([&] { return Evaluate(view, "i.value") == "ab"; });
  Require(Evaluate(view, "String(keys)") == "2", "IM filtering lost DOM keyboard events");
  input->consume = TRUE;
  const int before = input->filtered;
  dispatch(GDK_KEY_space, 65);
  Until([&] { return input->filtered > before; });
  g_signal_emit_by_name(input, "commit", " 日本語");
  Require(Evaluate(view, "i.value") == "ab 日本語", "Asynchronous IM commit lost or duplicated");
  Evaluate(view, "i.value=''; i.setSelectionRange(0,0); 'ok'");
  input->preedit = "😀א";
  g_signal_emit_by_name(input, "preedit-start");
  g_signal_emit_by_name(input, "preedit-changed");
  Require(Evaluate(view, "i.value") == "😀א", "Real DOM did not display inline preedit");
  Require(Evaluate(view, "String(i.selectionStart)") == "2",
          "Supplementary preedit cursor split a UTF-16 surrogate pair");
  input->preedit = "";
  g_signal_emit_by_name(input, "commit", "日本語");
  g_signal_emit_by_name(input, "preedit-end");
  Require(Evaluate(view, "i.value") == "日本語", "Composition commit failed to replace preedit");
  Evaluate(view, "i.value='a😀b'; i.setSelectionRange(3,3); 'ok'");
  Until([&] { return input->surrounding && std::string(input->surrounding) == "a😀b" &&
      input->cursor_index == 5; });
  Require(gtk_im_context_delete_surrounding(GTK_IM_CONTEXT(input), -1, 1),
          "Real DOM emoji deletion rejected");
  Require(Evaluate(view, "i.value") == "ab", "Real DOM emoji deletion split a surrogate pair");
  Evaluate(view, "i.value='א😀ב'; i.setSelectionRange(1,1); 'ok'");
  Until([&] { return input->surrounding && std::string(input->surrounding) == "א😀ב" &&
      input->cursor_index == 2; });
  Require(gtk_im_context_delete_surrounding(GTK_IM_CONTEXT(input), 0, 2),
          "Real DOM forward deletion rejected");
  Require(Evaluate(view, "i.value") == "א", "Real DOM forward deletion used code points as UTF-16");
  for (const char* element : {"t", "c"}) {
    const std::string focus = std::string(element) + ".focus(); 'ok'";
    Evaluate(view, focus.c_str());
    g_signal_emit_by_name(input, "commit", "日本語");
    const std::string value = std::string(element) + (element[0] == 't' ? ".value" : ".textContent");
    Require(Evaluate(view, value.c_str()) == "日本語", "Textarea/contenteditable lost commit");
  }
  SetGtkInputMethodViewState(context, false, true);
  g_signal_emit_by_name(input, "commit", "must not leak");
  Require(Evaluate(view, "c.textContent") == "日本語", "Blurred WebView received text");
  webkit_web_view_set_input_method_context(view, nullptr);
  g_object_unref(context);
  g_object_unref(input);
  g_object_unref(view);
#ifdef HAVE_WPE_PLATFORM
  g_object_unref(display);
#endif
}

int main(int argc, char** argv) {
  try {
    gtk_init(&argc, &argv);
#ifdef HAVE_WPE_PLATFORM
    auto* event_display = wpe_display_headless_new();
    Require(wpe_display_connect(event_display, nullptr), "Event display failed");
    event_view = wpe_view_new(event_display);
#endif
    TestBridge();
    TestCompose();
    TestHostLifecycle();
    TestWebKit(argc < 2 || std::string(argv[1]) != "--without-bridge");
#ifdef HAVE_WPE_PLATFORM
    g_object_unref(event_view);
    g_object_unref(event_display);
#endif
    std::cout << "GTK input method tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
