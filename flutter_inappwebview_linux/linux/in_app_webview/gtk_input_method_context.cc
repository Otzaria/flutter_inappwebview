#include "gtk_input_method_context.h"
#include "input_method_deletion.h"

#include <cmath>
#include <initializer_list>

#ifdef HAVE_WPE_PLATFORM
#include <wpe/wpe-platform.h>
#endif

namespace flutter_inappwebview_plugin {

struct GtkWebKitInputMethodContext {
  WebKitInputMethodContext parent;
  GtkIMContext* input;
  GtkWidget* host;
  GQueue keys;
  gboolean editable;
  gboolean focused;
  gboolean visible;
  gboolean active;
  GdkRectangle cursor;
  double offset_x;
  double offset_y;
  gchar* surrounding;
  guint cursor_index;
  guint selection_index;
};

struct GtkWebKitInputMethodContextClass {
  WebKitInputMethodContextClass parent;
};

G_DEFINE_TYPE(GtkWebKitInputMethodContext, gtk_webkit_input_method_context,
              WEBKIT_TYPE_INPUT_METHOD_CONTEXT)

static auto* Cast(WebKitInputMethodContext* context) {
  return reinterpret_cast<GtkWebKitInputMethodContext*>(context);
}

static guint Utf16Offset(const char* text, gint characters) {
  guint offset = 0;
  for (gint i = 0; *text && i < characters; ++i, text = g_utf8_next_char(text)) {
    offset += g_utf8_get_char(text) > 0xffff ? 2 : 1;
  }
  return offset;
}

static void ClearSurrounding(GtkWebKitInputMethodContext* self) {
  g_clear_pointer(&self->surrounding, g_free);
  gtk_im_context_set_surrounding(self->input, "", 0, 0);
}

static void ClearKeys(GtkWebKitInputMethodContext* self) {
  g_queue_clear_full(&self->keys, reinterpret_cast<GDestroyNotify>(gdk_event_free));
}

static void UpdateCursor(GtkWebKitInputMethodContext* self) {
  if (!self->host || !gtk_widget_get_realized(self->host)) return;
  gint x = 0;
  gint y = 0;
  gpointer owner = nullptr;
  gdk_window_get_user_data(gtk_widget_get_window(self->host), &owner);
  if (GTK_IS_WIDGET(owner)) {
    gtk_widget_translate_coordinates(self->host, GTK_WIDGET(owner), 0, 0, &x, &y);
  }
  GdkRectangle rect = self->cursor;
  rect.x += x + static_cast<int>(std::lround(self->offset_x));
  rect.y += y + static_cast<int>(std::lround(self->offset_y));
  gtk_im_context_set_cursor_location(self->input, &rect);
}

static void UpdateFocus(GtkWebKitInputMethodContext* self) {
  const bool active = self->editable && self->focused && self->visible &&
      self->host && gtk_widget_get_realized(self->host) &&
      gtk_widget_has_focus(self->host);
  if (active == self->active) return;
  self->active = active;
  if (active) {
    gtk_im_context_set_client_window(self->input, gtk_widget_get_window(self->host));
    UpdateCursor(self);
    gtk_im_context_focus_in(self->input);
  } else {
    gtk_im_context_reset(self->input);
    gtk_im_context_focus_out(self->input);
    ClearKeys(self);
    ClearSurrounding(self);
  }
}

static gboolean CaptureKey(GtkWidget*, GdkEventKey* event, gpointer data) {
  auto* self = static_cast<GtkWebKitInputMethodContext*>(data);
  if (self->active) {
    // Preserve IM forward flags, layout group and timestamp across Flutter's
    // asynchronous key channel; reconstructing these can loop IBus forwards.
    if (g_queue_get_length(&self->keys) == 64) {
      gdk_event_free(static_cast<GdkEvent*>(g_queue_pop_head(&self->keys)));
    }
    g_queue_push_tail(&self->keys, gdk_event_copy(reinterpret_cast<GdkEvent*>(event)));
  }
  return FALSE;
}

void SetGtkInputMethodHost(WebKitInputMethodContext* context, GtkWidget* host) {
  auto* self = Cast(context);
  if (host == self->host) return;
  if (self->host) {
    auto* previous = self->host;
    self->host = nullptr;
    UpdateFocus(self);
    gtk_im_context_set_client_window(self->input, nullptr);
    g_signal_handlers_disconnect_by_data(previous, self);
  }
  self->host = host;
  if (host) {
    g_signal_connect(host, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer data) {
      SetGtkInputMethodHost(WEBKIT_INPUT_METHOD_CONTEXT(data), nullptr);
    }), self);
    g_signal_connect(host, "notify::has-focus",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
          UpdateFocus(static_cast<GtkWebKitInputMethodContext*>(data));
        }), self);
    g_signal_connect(host, "realize", G_CALLBACK(+[](GtkWidget*, gpointer data) {
      UpdateFocus(static_cast<GtkWebKitInputMethodContext*>(data));
    }), self);
    g_signal_connect_after(host, "unrealize", G_CALLBACK(+[](GtkWidget*, gpointer data) {
      auto* context = static_cast<GtkWebKitInputMethodContext*>(data);
      UpdateFocus(context);
      gtk_im_context_set_client_window(context->input, nullptr);
    }), self);
    g_signal_connect(host, "key-press-event", G_CALLBACK(CaptureKey), self);
    g_signal_connect(host, "key-release-event", G_CALLBACK(CaptureKey), self);
  }
  UpdateFocus(self);
}

void SetGtkInputMethodViewState(WebKitInputMethodContext* context, bool focused,
                               bool visible) {
  auto* self = Cast(context);
  self->focused = focused;
  self->visible = visible;
  UpdateFocus(self);
}

void SetGtkInputMethodOffset(WebKitInputMethodContext* context, double x, double y) {
  auto* self = Cast(context);
  self->offset_x = x;
  self->offset_y = y;
  UpdateCursor(self);
}

static gboolean FilterKey(WebKitInputMethodContext* context, gpointer key) {
  auto* self = Cast(context);
  if (!self->active) return FALSE;
#ifdef HAVE_WPE_PLATFORM
  auto* event = static_cast<WPEEvent*>(key);
  const bool pressed = wpe_event_get_event_type(event) == WPE_EVENT_KEYBOARD_KEY_DOWN;
  const guint code = wpe_event_keyboard_get_keycode(event);
  const guint value = wpe_event_keyboard_get_keyval(event);
  const guint modifiers = wpe_event_get_modifiers(event);
  const guint32 time = wpe_event_get_time(event);
#else
  auto* event = static_cast<wpe_input_keyboard_event*>(key);
  const bool pressed = event->pressed;
  const guint code = event->hardware_key_code;
  const guint value = event->key_code;
  const guint modifiers = event->modifiers;
  const guint32 time = event->time;
#endif
  const auto type = pressed ? GDK_KEY_PRESS : GDK_KEY_RELEASE;
  for (auto* node = self->keys.head; node; node = node->next) {
    auto* original = static_cast<GdkEvent*>(node->data);
    if (original->type == type && original->key.hardware_keycode == code &&
        original->key.time == time) {
      g_queue_delete_link(&self->keys, node);
      const auto handled = gtk_im_context_filter_keypress(self->input, &original->key);
      gdk_event_free(original);
      return handled;
    }
  }
  // Synthetic Flutter events have no native GDK event to retain.
  auto* synthetic = gdk_event_new(type);
  auto& gdk = synthetic->key;
  gdk.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(self->host)));
  gdk.time = time;
  gdk.hardware_keycode = code;
  gdk.keyval = value;
  if (modifiers & 1) gdk.state |= GDK_CONTROL_MASK;
  if (modifiers & 2) gdk.state |= GDK_SHIFT_MASK;
  if (modifiers & 4) gdk.state |= GDK_MOD1_MASK;
  if (modifiers & 8) gdk.state |= GDK_SUPER_MASK;
  auto* seat = gdk_display_get_default_seat(gtk_widget_get_display(self->host));
  if (seat) gdk_event_set_device(synthetic, gdk_seat_get_keyboard(seat));
  const auto handled = gtk_im_context_filter_keypress(self->input, &gdk);
  gdk_event_free(synthetic);
  return handled;
}

static void SetSurrounding(GtkWebKitInputMethodContext* self) {
  if (!self->surrounding) return;
  gtk_im_context_set_surrounding(self->input, self->surrounding, -1, self->cursor_index);
}

static void gtk_webkit_input_method_context_class_init(GtkWebKitInputMethodContextClass* klass) {
  G_OBJECT_CLASS(klass)->dispose = +[](GObject* object) {
    auto* self = Cast(WEBKIT_INPUT_METHOD_CONTEXT(object));
    SetGtkInputMethodHost(WEBKIT_INPUT_METHOD_CONTEXT(self), nullptr);
    if (self->input) {
      g_signal_handlers_disconnect_by_data(self->input, self);
      g_clear_object(&self->input);
    }
    ClearKeys(self);
    G_OBJECT_CLASS(gtk_webkit_input_method_context_parent_class)->dispose(object);
  };
  G_OBJECT_CLASS(klass)->finalize = +[](GObject* object) {
    g_free(Cast(WEBKIT_INPUT_METHOD_CONTEXT(object))->surrounding);
    G_OBJECT_CLASS(gtk_webkit_input_method_context_parent_class)->finalize(object);
  };
  auto* im = WEBKIT_INPUT_METHOD_CONTEXT_CLASS(klass);
  im->filter_key_event = FilterKey;
  im->notify_focus_in = +[](WebKitInputMethodContext* context) {
    Cast(context)->editable = TRUE;
    UpdateFocus(Cast(context));
  };
  im->notify_focus_out = +[](WebKitInputMethodContext* context) {
    Cast(context)->editable = FALSE;
    UpdateFocus(Cast(context));
  };
  im->reset = +[](WebKitInputMethodContext* context) {
    ClearSurrounding(Cast(context));
    ClearKeys(Cast(context));
    gtk_im_context_reset(Cast(context)->input);
  };
  im->set_enable_preedit = +[](WebKitInputMethodContext* context, gboolean enabled) {
    gtk_im_context_set_use_preedit(Cast(context)->input, enabled);
  };
  im->get_preedit = +[](WebKitInputMethodContext* context, gchar** text,
                        GList** underlines, guint* cursor) {
    gchar* value = nullptr;
    gint position = 0;
    gtk_im_context_get_preedit_string(Cast(context)->input, &value, nullptr, &position);
    if (underlines) {
      *underlines = *value ? g_list_append(nullptr,
          webkit_input_method_underline_new(0, Utf16Offset(value, G_MAXINT))) : nullptr;
    }
    if (cursor) *cursor = Utf16Offset(value, position);
    if (text) *text = value;
    else g_free(value);
  };
  im->notify_cursor_area = +[](WebKitInputMethodContext* context, int x, int y,
                               int width, int height) {
    Cast(context)->cursor = {x, y, width, height};
    UpdateCursor(Cast(context));
  };
  im->notify_surrounding = +[](WebKitInputMethodContext* context, const gchar* text,
                               guint length, guint cursor, guint selection) {
    auto* self = Cast(context);
    g_free(self->surrounding);
    self->surrounding = g_strndup(text, length);
    self->cursor_index = cursor;
    self->selection_index = selection;
    if (webkit_input_method_context_get_input_purpose(context) == WEBKIT_INPUT_PURPOSE_PASSWORD) {
      ClearSurrounding(self);
    }
    SetSurrounding(self);
  };
}

static void gtk_webkit_input_method_context_init(GtkWebKitInputMethodContext* self) {
  g_queue_init(&self->keys);
}

static void UpdateInputProperties(GObject*, GParamSpec*, gpointer data) {
  auto* self = static_cast<GtkWebKitInputMethodContext*>(data);
  const GtkInputPurpose purposes[] = {GTK_INPUT_PURPOSE_FREE_FORM, GTK_INPUT_PURPOSE_DIGITS,
      GTK_INPUT_PURPOSE_NUMBER, GTK_INPUT_PURPOSE_PHONE, GTK_INPUT_PURPOSE_URL,
      GTK_INPUT_PURPOSE_EMAIL, GTK_INPUT_PURPOSE_PASSWORD};
  auto* context = WEBKIT_INPUT_METHOD_CONTEXT(self);
  const auto purpose = webkit_input_method_context_get_input_purpose(context);
  const auto hints = webkit_input_method_context_get_input_hints(context);
  guint gtk_hints = GTK_INPUT_HINT_NONE;
  if (hints & WEBKIT_INPUT_HINT_SPELLCHECK) gtk_hints |= GTK_INPUT_HINT_SPELLCHECK;
  if (hints & WEBKIT_INPUT_HINT_LOWERCASE) gtk_hints |= GTK_INPUT_HINT_LOWERCASE;
  if (hints & WEBKIT_INPUT_HINT_UPPERCASE_CHARS) gtk_hints |= GTK_INPUT_HINT_UPPERCASE_CHARS;
  if (hints & WEBKIT_INPUT_HINT_UPPERCASE_WORDS) gtk_hints |= GTK_INPUT_HINT_UPPERCASE_WORDS;
  if (hints & WEBKIT_INPUT_HINT_UPPERCASE_SENTENCES) gtk_hints |= GTK_INPUT_HINT_UPPERCASE_SENTENCES;
  if (hints & WEBKIT_INPUT_HINT_INHIBIT_OSK) gtk_hints |= GTK_INPUT_HINT_INHIBIT_OSK;
  if (purpose == WEBKIT_INPUT_PURPOSE_PASSWORD) ClearSurrounding(self);
  g_object_set(self->input, "input-purpose", purposes[purpose], "input-hints", gtk_hints, nullptr);
}

WebKitInputMethodContext* CreateGtkInputMethodContext(GtkWidget* host, GtkIMContext* input) {
  auto* self = static_cast<GtkWebKitInputMethodContext*>(
      g_object_new(gtk_webkit_input_method_context_get_type(), nullptr));
  self->input = input ? GTK_IM_CONTEXT(g_object_ref(input)) : gtk_im_multicontext_new();
  for (const char* name : {"preedit-start", "preedit-changed", "preedit-end"}) {
    g_signal_connect(self->input, name,
        G_CALLBACK(+[](GtkIMContext*, gpointer data) {
          auto* self = static_cast<GtkWebKitInputMethodContext*>(data);
          if (!self->active) return;
          const auto* signal = g_signal_get_invocation_hint(self->input);
          const char* name = g_signal_name(signal->signal_id);
          const char* mapped = g_str_equal(name, "preedit-start") ? "preedit-started" :
              g_str_equal(name, "preedit-end") ? "preedit-finished" : "preedit-changed";
          g_signal_emit_by_name(self, mapped);
        }), self);
  }
  g_signal_connect(self->input, "commit",
      G_CALLBACK(+[](GtkIMContext*, const gchar* text, gpointer data) {
        auto* self = static_cast<GtkWebKitInputMethodContext*>(data);
        if (self->active) g_signal_emit_by_name(self, "committed", text);
      }), self);
  g_signal_connect(self->input, "retrieve-surrounding",
      G_CALLBACK(+[](GtkIMContext*, gpointer data) -> gboolean {
        auto* self = static_cast<GtkWebKitInputMethodContext*>(data);
        if (!self->active || !self->surrounding) return FALSE;
        SetSurrounding(self);
        return TRUE;
      }), self);
  g_signal_connect(self->input, "delete-surrounding",
      G_CALLBACK(+[](GtkIMContext*, gint offset, gint count, gpointer data) -> gboolean {
        auto* self = static_cast<GtkWebKitInputMethodContext*>(data);
        if (!self->active || count < 0) return FALSE;
        const auto deletion = ConvertInputMethodDeletion(self->surrounding,
            self->cursor_index, self->selection_index, offset, count);
        if (!deletion) return FALSE;
        g_signal_emit_by_name(self, "delete-surrounding", deletion->offset, deletion->count);
        return TRUE;
      }), self);
  g_signal_connect(self, "notify::input-purpose", G_CALLBACK(UpdateInputProperties), self);
  g_signal_connect(self, "notify::input-hints", G_CALLBACK(UpdateInputProperties), self);
  auto* context = WEBKIT_INPUT_METHOD_CONTEXT(self);
  SetGtkInputMethodHost(context, host);
  return context;
}

}  // namespace flutter_inappwebview_plugin
