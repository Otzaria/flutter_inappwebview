#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_PASTE_TEXT_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_PASTE_TEXT_H_

#include <wpe/webkit.h>

#include <cstring>

namespace flutter_inappwebview_plugin {

// WebKit's InsertText takes time that grows with the square of the number of
// lines. Only a long multi-line paste runs this instead, in an isolated world.
// It returns false where InsertText has to do the work after all: another kind
// of field, a read-only one, or a frame of another origin.
constexpr char kInsertLongTextJs[] = R"JS(
let el = document.activeElement;
while (el) {
  if (/^I?FRAME$/.test(el.tagName) && el.contentDocument) el = el.contentDocument.activeElement;
  else if (el.shadowRoot && el.shadowRoot.activeElement) el = el.shadowRoot.activeElement;
  else break;
}
if (!el) return false;
const view = el.ownerDocument.defaultView;
let t = text.replace(/\r\n?/g, '\n');
if (el.isContentEditable && el.contentEditable !== 'plaintext-only') {
  // One paragraph per line. Tabs and runs of spaces must survive collapsing.
  const keepsSpaces = /^(pre|break-spaces)/.test(view.getComputedStyle(el).whiteSpace);
  const line = l => {
    l = l.replace(/&/g, '&amp;').replace(/</g, '&lt;');
    if (!keepsSpaces) {
      l = l.replace(/ (?= )|^ | $/g, '&nbsp;')
          .replace(/\t+/g, '<span style="white-space:pre">$&</span>');
    }
    return '<div>' + (l || '<br>') + '</div>';
  };
  return el.ownerDocument.execCommand('insertHTML', false, t.split('\n').map(line).join(''));
}
if (el.tagName !== 'TEXTAREA' || el.readOnly || el.disabled) return false;
const start = el.selectionStart, end = el.selectionEnd;
if (el.maxLength >= 0) {
  const room = Math.max(0, el.maxLength - (el.value.length - (end - start)));
  if (t.length > room) t = t.slice(0, room).replace(/[\uD800-\uDBFF]$/, '');
}
if (!t) return true;
const init = {bubbles: true, composed: true, inputType: 'insertFromPaste', data: t};
if (!el.dispatchEvent(new view.InputEvent('beforeinput', {...init, cancelable: true}))) return true;
el.setRangeText(t, start, end, 'end');
if (el.selectionEnd === el.value.length) el.scrollTop = el.scrollHeight;
// WebKit does not count setRangeText as an edit by the user, so it sends no
// change event for it. Send one on blur, unless typing made WebKit send its own.
const pending = globalThis.pendingChange ||= new WeakSet();
if (!pending.has(el)) {
  pending.add(el);
  const finish = event => {
    if (event.type === 'change' && !event.isTrusted) return;
    pending.delete(el);
    el.removeEventListener('change', finish);
    el.removeEventListener('blur', finish);
    if (event.type === 'blur') el.dispatchEvent(new view.Event('change', {bubbles: true}));
  };
  el.addEventListener('change', finish);
  el.addEventListener('blur', finish);
}
el.dispatchEvent(new view.InputEvent('input', init));
return true;
)JS";

inline void InsertPastedText(WebKitWebView* view, const char* text) {
  // InsertText acts on the focused frame and sends the page trusted events.
  if (strlen(text) < 8192 || strpbrk(text, "\r\n") == nullptr) {
    webkit_web_view_execute_editing_command_with_argument(view, "InsertText", text);
    return;
  }
  GVariantDict dict;
  g_variant_dict_init(&dict, nullptr);
  g_variant_dict_insert(&dict, "text", "s", text);
  webkit_web_view_call_async_javascript_function(
      view, kInsertLongTextJs, -1, g_variant_dict_end(&dict), "inappwebview-paste", nullptr,
      nullptr,
      +[](GObject* source, GAsyncResult* result, gpointer data) {
        JSCValue* value = webkit_web_view_call_async_javascript_function_finish(
            WEBKIT_WEB_VIEW(source), result, nullptr);
        if (value == nullptr || !jsc_value_to_boolean(value)) {
          webkit_web_view_execute_editing_command_with_argument(
              WEBKIT_WEB_VIEW(source), "InsertText", static_cast<const char*>(data));
        }
        g_clear_object(&value);
        g_free(data);
      },
      g_strdup(text));
}

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_PASTE_TEXT_H_
