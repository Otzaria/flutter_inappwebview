#include <windows.h>

#include "current_call.h"

namespace flutter_inappwebview_plugin
{
  namespace
  {
    // Constant-initialized: no guard for a reader on another thread.
    CurrentCallRecorder g_recorder;
  }

  CurrentCallRecorder& GlobalCurrentCall()
  {
    return g_recorder;
  }
}

// Read by the app's hang monitor from its own thread while the platform thread
// may be blocked: "<channel> <method>" of the call in flight, and its start tick.
extern "C" __declspec(dllexport) bool OtzariaInAppWebViewCurrentCall(
  char* out, size_t size, unsigned long long* start_tick)
{
  flutter_inappwebview_plugin::CurrentCall call;
  if (out == nullptr || size == 0 || !flutter_inappwebview_plugin::GlobalCurrentCall().Read(&call)) {
    return false;
  }
  size_t used = 0;
  const char* const parts[] = { call.channel, " ", call.method };
  for (const char* part : parts) {
    for (; *part != '\0' && used + 1 < size; ++part) out[used++] = *part;
  }
  out[used] = '\0';
  if (start_tick != nullptr) *start_tick = call.start_tick;
  return true;
}
