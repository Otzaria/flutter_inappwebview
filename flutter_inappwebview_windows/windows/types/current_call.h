#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_CURRENT_CALL_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_CURRENT_CALL_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace flutter_inappwebview_plugin
{
  // The method call from Dart that the platform thread is running, so a hang
  // report written from another thread can name it. Fixed arrays, no locks.
  struct CurrentCall
  {
    char channel[96];
    char method[64];
    uint64_t start_tick;
    bool active;
  };

  class CurrentCallRecorder
  {
  public:
    // Platform thread only.
    void Write(const CurrentCall& value)
    {
      const uint32_t seq = sequence_.load(std::memory_order_relaxed);
      sequence_.store(seq + 1, std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_release);
      CopyBytes(&call_, &value);
      sequence_.store(seq + 2, std::memory_order_release);
    }

    CurrentCall Value() const
    {
      CurrentCall value;
      CopyBytes(&value, &call_);
      return value;
    }

    // Any thread. False when no call is in flight or the value kept changing.
    bool Read(CurrentCall* out) const
    {
      for (int attempt = 0; attempt < 4; ++attempt) {
        const uint32_t before = sequence_.load(std::memory_order_acquire);
        if (before & 1) continue;
        CopyBytes(out, &call_);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (sequence_.load(std::memory_order_relaxed) != before) continue;
        out->channel[sizeof(out->channel) - 1] = '\0';
        out->method[sizeof(out->method) - 1] = '\0';
        return out->active;
      }
      return false;
    }

  private:
    // Byte copies through volatile, so the compiler keeps them between the fences.
    static void CopyBytes(void* to, const void* from)
    {
      auto* dst = static_cast<volatile char*>(to);
      const auto* src = static_cast<const volatile char*>(from);
      for (size_t i = 0; i < sizeof(CurrentCall); ++i) dst[i] = src[i];
    }

    std::atomic<uint32_t> sequence_{ 0 };
    CurrentCall call_{};
  };

  // The one recorder of the plugin DLL, read by its exported function.
  CurrentCallRecorder& GlobalCurrentCall();

  // Marks |channel| |method| as running for its lifetime; restores the outer
  // call on exit, so a nested call (a message pumped inside a call) is undone.
  class CurrentCallScope
  {
  public:
    CurrentCallScope(CurrentCallRecorder& recorder, const std::string& channel,
      const std::string& method, uint64_t start_tick)
      : recorder_(recorder), previous_(recorder.Value())
    {
      CurrentCall call{};
      // The common prefix would only push the view id out of the buffer.
      static constexpr char kPrefix[] = "com.pichillilorenzo/";
      constexpr size_t kPrefixLength = sizeof(kPrefix) - 1;
      const size_t skip = channel.compare(0, kPrefixLength, kPrefix) == 0 ? kPrefixLength : 0;
      CopyTruncated(call.channel, sizeof(call.channel), channel.c_str() + skip, channel.size() - skip);
      CopyTruncated(call.method, sizeof(call.method), method.c_str(), method.size());
      call.start_tick = start_tick;
      call.active = true;
      recorder_.Write(call);
    }

    ~CurrentCallScope() { recorder_.Write(previous_); }

    CurrentCallScope(const CurrentCallScope&) = delete;
    CurrentCallScope& operator=(const CurrentCallScope&) = delete;

  private:
    static void CopyTruncated(char* out, size_t size, const char* text, size_t text_size)
    {
      const size_t length = text_size < size - 1 ? text_size : size - 1;
      std::memcpy(out, text, length);
      out[length] = '\0';
    }

    CurrentCallRecorder& recorder_;
    CurrentCall previous_;
  };
}

#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_CURRENT_CALL_H_
