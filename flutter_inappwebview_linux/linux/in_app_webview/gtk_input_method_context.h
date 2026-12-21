#ifndef FLUTTER_INAPPWEBVIEW_GTK_INPUT_METHOD_CONTEXT_H_
#define FLUTTER_INAPPWEBVIEW_GTK_INPUT_METHOD_CONTEXT_H_

#include <gtk/gtk.h>
#include <wpe/webkit.h>

namespace flutter_inappwebview_plugin {

WebKitInputMethodContext* CreateGtkInputMethodContext(GtkWidget* host,
                                                    GtkIMContext* input = nullptr);
void SetGtkInputMethodHost(WebKitInputMethodContext* context, GtkWidget* host);
void SetGtkInputMethodViewState(WebKitInputMethodContext* context, bool focused,
                               bool visible);
void SetGtkInputMethodOffset(WebKitInputMethodContext* context, double x, double y);

}  // namespace flutter_inappwebview_plugin

#endif
