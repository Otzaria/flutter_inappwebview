#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_H_

namespace flutter_inappwebview_plugin {

// Install before WPEPlatform creates its first WebKit view.
void InstallWpeClipboard();

}  // namespace flutter_inappwebview_plugin

#endif
