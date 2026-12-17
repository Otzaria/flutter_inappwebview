#include <array>
#include <atomic>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

#include "../types/current_call.h"

extern "C" bool OtzariaInAppWebViewCurrentCall(
  char* out, size_t size, unsigned long long* start_tick);

using flutter_inappwebview_plugin::CurrentCall;
using flutter_inappwebview_plugin::CurrentCallRecorder;
using flutter_inappwebview_plugin::CurrentCallScope;

namespace
{
  void Require(bool condition, const char* message)
  {
    if (!condition) throw std::runtime_error(message);
  }

  void IdleRecorderHasNoCall()
  {
    CurrentCallRecorder recorder;
    CurrentCall call;
    Require(!recorder.Read(&call), "an idle recorder reports a call");
  }

  void NestedCallRestoresOuterCall()
  {
    CurrentCallRecorder recorder;
    CurrentCall call;
    {
      const CurrentCallScope outer(recorder, "com.pichillilorenzo/flutter_inappwebview_7", "evaluateJavascript", 100);
      Require(recorder.Read(&call), "the outer call is not visible");
      Require(std::strcmp(call.method, "evaluateJavascript") == 0, "wrong outer method");
      Require(call.start_tick == 100, "wrong outer start tick");
      {
        const CurrentCallScope inner(recorder, "com.pichillilorenzo/flutter_inappwebview_manager", "dispose", 200);
        Require(recorder.Read(&call), "the inner call is not visible");
        Require(std::strcmp(call.channel, "flutter_inappwebview_manager") == 0, "inner channel prefix not stripped");
        Require(call.start_tick == 200, "wrong inner start tick");
      }
      Require(recorder.Read(&call), "the outer call is lost after the inner one");
      Require(std::strcmp(call.channel, "flutter_inappwebview_7") == 0, "outer channel not restored");
      Require(call.start_tick == 100, "outer start tick not restored");
    }
    Require(!recorder.Read(&call), "a finished call is still reported");
  }

  void ExceptionRestoresOuterCall()
  {
    CurrentCallRecorder recorder;
    const CurrentCallScope outer(recorder, "outer", "method", 1);
    try {
      const CurrentCallScope inner(recorder, "inner", "throws", 2);
      throw std::runtime_error("expected");
    } catch (const std::runtime_error&) {
    }
    CurrentCall call;
    Require(recorder.Read(&call) && std::strcmp(call.channel, "outer") == 0 &&
      call.start_tick == 1, "exception did not restore the outer call");
  }

  void ExportFormatsAndBoundsItsOutput()
  {
    char out[256]{};
    unsigned long long tick = 0;
    Require(!OtzariaInAppWebViewCurrentCall(out, sizeof(out), &tick), "idle export reports a call");
    {
      const CurrentCallScope scope(flutter_inappwebview_plugin::GlobalCurrentCall(),
        "com.pichillilorenzo/flutter_inappwebview_7", "evaluateJavascript", UINT64_C(0x123456789abcdef0));
      Require(!OtzariaInAppWebViewCurrentCall(nullptr, sizeof(out), &tick), "null output accepted");
      Require(!OtzariaInAppWebViewCurrentCall(out, 0, &tick), "zero capacity accepted");
      Require(OtzariaInAppWebViewCurrentCall(out, sizeof(out), &tick), "active export missing");
      Require(std::strcmp(out, "flutter_inappwebview_7 evaluateJavascript") == 0, "export format wrong");
      Require(tick == UINT64_C(0x123456789abcdef0), "export truncated the tick");
      char tiny[] = {'x', 'y', 'z'};
      Require(OtzariaInAppWebViewCurrentCall(tiny, 1, nullptr) && tiny[0] == '\0' &&
        tiny[1] == 'y', "single-byte output overflowed");
      Require(OtzariaInAppWebViewCurrentCall(tiny, 2, nullptr) && tiny[0] == 'f' &&
        tiny[1] == '\0' && tiny[2] == 'z', "short output overflowed");
    }
    Require(!OtzariaInAppWebViewCurrentCall(out, sizeof(out), &tick), "finished export still active");
  }

  void LongNamesAreTruncated()
  {
    CurrentCallRecorder recorder;
    CurrentCall call;
    const std::string channel(500, 'c');
    const std::string method(500, 'm');
    const CurrentCallScope scope(recorder, channel, method, 1);
    Require(recorder.Read(&call), "a long call is not visible");
    Require(std::strlen(call.channel) == sizeof(call.channel) - 1, "channel not truncated");
    Require(std::strlen(call.method) == sizeof(call.method) - 1, "method not truncated");
  }

  // The longest plugin channel keeps its id once the common prefix is gone.
  void LongestChannelKeepsItsId()
  {
    CurrentCallRecorder recorder;
    CurrentCall call;
    const std::string id = "0123456789abcdef0123456789abcdef0123";
    const CurrentCallScope scope(recorder,
      "com.pichillilorenzo/flutter_inappwebview_webnotificationcontroller_" + id, "show", 1);
    Require(recorder.Read(&call), "the notification call is not visible");
    Require(std::string(call.channel) == "flutter_inappwebview_webnotificationcontroller_" + id,
      "the channel id was cut");
  }

  // A reader on another thread sees either value whole, never a mix.
  void ConcurrentReadIsNeverTorn()
  {
    CurrentCallRecorder recorder;
    std::atomic<bool> done{ false };
    std::atomic<int> torn{ 0 };
    const CurrentCallScope baseline(recorder, "channel_a", "method_a", 1);
    std::atomic<unsigned> ready{0};
    std::array<std::thread, 3> readers;
    std::array<unsigned, 3> successes{};
    for (size_t i = 0; i < readers.size(); ++i) {
      readers[i] = std::thread([&, i] {
        CurrentCall call;
        // Every reader must observe the initial call before writes begin.
        if (recorder.Read(&call)) ++successes[i];
        ready.fetch_add(1);
        while (!done.load()) {
          if (!recorder.Read(&call)) continue;
          ++successes[i];
          const bool a = std::strcmp(call.channel, "channel_a") == 0 &&
            std::strcmp(call.method, "method_a") == 0 && call.start_tick == 1;
          const bool b = std::strcmp(call.channel, "channel_bb") == 0 &&
            std::strcmp(call.method, "method_bb") == 0 && call.start_tick == 2;
          if (!a && !b) torn.fetch_add(1);
        }
      });
    }
    while (ready.load() != readers.size()) std::this_thread::yield();
    for (int i = 0; i < 50000; ++i) {
      const CurrentCallScope scope(recorder, i % 2 ? "channel_a" : "channel_bb",
        i % 2 ? "method_a" : "method_bb", i % 2 ? 1 : 2);
    }
    done.store(true);
    for (auto& reader : readers) reader.join();
    for (unsigned count : successes) Require(count != 0, "reader never observed a call");
    Require(torn.load() == 0, "a reader saw a torn call");
  }
}

int main()
{
  try {
    IdleRecorderHasNoCall();
    NestedCallRestoresOuterCall();
    ExceptionRestoresOuterCall();
    ExportFormatsAndBoundsItsOutput();
    LongNamesAreTruncated();
    LongestChannelKeepsItsId();
    ConcurrentReadIsNeverTorn();
  }
  catch (const std::exception& error) {
    std::cerr << "CurrentCall tests failed: " << error.what() << '\n';
    return 1;
  }
  std::cout << "CurrentCall tests passed\n";
  return 0;
}
