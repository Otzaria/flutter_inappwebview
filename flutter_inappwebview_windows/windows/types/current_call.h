#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_CURRENT_CALL_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_CURRENT_CALL_H_

#include <array>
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
    // A full word avoids padding and invalid bool representations in snapshots.
    uint64_t active;
  };

  static_assert(sizeof(CurrentCall) == 96 + 64 + 2 * sizeof(uint64_t),
    "CurrentCall snapshots must not contain padding");

  class CurrentCallRecorder
  {
  public:
    // Platform thread only.
    void Write(const CurrentCall& value)
    {
      const uint32_t seq = sequence_.load(std::memory_order_relaxed);
      sequence_.store(seq + 1, std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_release);
      // Atomic payload words make speculative snapshots legal in C++; volatile
      // bytes would still race with readers, even when sequence_ rejects them.
      uint64_t words[kWordCount]{};
      std::memcpy(words, &value, sizeof(value));
      for (size_t i = 0; i < kWordCount; ++i) {
        words_[i].store(words[i], std::memory_order_relaxed);
      }
      sequence_.store(seq + 2, std::memory_order_release);
    }

    // Platform thread only: no writer can interleave this snapshot.
    CurrentCall Value() const
    {
      CurrentCall value;
      Load(&value);
      return value;
    }

    // Any thread. False when no call is in flight or the value kept changing.
    bool Read(CurrentCall* out) const
    {
      for (int attempt = 0; attempt < 4; ++attempt) {
        const uint32_t before = sequence_.load(std::memory_order_acquire);
        if (before & 1) continue;
        Load(out);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (sequence_.load(std::memory_order_relaxed) != before) continue;
        out->channel[sizeof(out->channel) - 1] = '\0';
        out->method[sizeof(out->method) - 1] = '\0';
        return out->active != 0;
      }
      return false;
    }

  private:
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
      "Hang diagnostics require lock-free payload reads");
    static_assert(std::atomic<uint32_t>::is_always_lock_free,
      "Hang diagnostics require lock-free sequence reads");
    static constexpr size_t kWordCount =
      (sizeof(CurrentCall) + sizeof(uint64_t) - 1) / sizeof(uint64_t);

    void Load(CurrentCall* out) const
    {
      uint64_t words[kWordCount];
      for (size_t i = 0; i < kWordCount; ++i) {
        words[i] = words_[i].load(std::memory_order_relaxed);
      }
      std::memcpy(out, words, sizeof(*out));
    }

    std::atomic<uint32_t> sequence_{ 0 };
    std::array<std::atomic<uint64_t>, kWordCount> words_{};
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
