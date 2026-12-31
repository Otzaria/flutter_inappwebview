#include "wpe_clipboard.h"

#ifdef HAVE_WPE_PLATFORM
#include <dlfcn.h>
#include <wpe/webkit.h>
#include <wpe/wpe.h>

namespace {

// WPEPlatform renders without a libwpe backend, but WebKit 2.48 still uses
// libwpe's pasteboard. Let libwpe use its internal pasteboard when there is no
// installed backend. The application's existing GTK clipboard paths still run.
void* loadObject(const char*) { return nullptr; }

}  // namespace

extern "C" {
__attribute__((visibility("default"))) wpe_loader_interface _wpe_loader_interface = {
    loadObject, nullptr, nullptr, nullptr, nullptr};
}
#endif

namespace flutter_inappwebview_plugin {

void InstallWpeClipboard() {
#ifdef HAVE_WPE_PLATFORM
  if (webkit_get_major_version() != 2 || webkit_get_minor_version() != 48 ||
      wpe_loader_get_loaded_implementation_library_name() || g_getenv("WPE_BACKEND_LIBRARY")) {
    return;
  }
  if (void* defaultBackend = dlopen("libWPEBackend-default.so", RTLD_LAZY | RTLD_LOCAL)) {
    dlclose(defaultBackend);
    return;
  }
  Dl_info info{};
  if (dladdr(reinterpret_cast<void*>(&InstallWpeClipboard), &info) != 0 && info.dli_fname) {
    wpe_loader_init(info.dli_fname);
  }
#endif
}

}  // namespace flutter_inappwebview_plugin
