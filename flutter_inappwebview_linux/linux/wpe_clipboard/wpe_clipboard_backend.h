#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_BACKEND_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_BACKEND_H_

namespace flutter_inappwebview_plugin {

// Makes this library the libwpe backend, which offers a pasteboard only. WPE
// Platform needs no backend, but WebKit's pasteboard still asks libwpe for one;
// libwpe then looks for libWPEBackend-default.so and, with none in the system
// library path, aborts the whole process on any copy. Not for WPEBackend-FDO.
bool InstallWpeClipboardBackend();

// Records real input in a web view, or a copy or cut the host asked for.
void NoteWpeClipboardUserInput();

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_WPE_CLIPBOARD_BACKEND_H_
