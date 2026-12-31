#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_H_

namespace flutter_inappwebview_plugin {

// WPE 2.48 still asks libwpe for a pasteboard when using WPEPlatform.
// Install before creating the first WebKit view.
void InstallWpeClipboard();
bool UsesPluginWpeClipboard();
bool UsesSystemWpeClipboard();

}  // namespace flutter_inappwebview_plugin

#endif
