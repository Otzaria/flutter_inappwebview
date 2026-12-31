#include <flutter/method_channel.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "types/base_callback_result.h"
#include "types/memory_safe_method_codec.h"

namespace
{
  constexpr size_t kLargeBytes = 1 << 20;

  // Large allocations left before one fails; negative means none fails.
  int largeAllocationsLeft = -1;

  struct FailLargeAllocationAfter
  {
    explicit FailLargeAllocationAfter(int count) { largeAllocationsLeft = count; }
    ~FailLargeAllocationAfter() { largeAllocationsLeft = -1; }
  };
}

// Throws the CRT's std::bad_alloc. With the plugin's _HAS_EXCEPTIONS=0,
// "throw std::bad_alloc()" would throw a different type.
[[noreturn]] void __cdecl __scrt_throw_std_bad_alloc();

void* operator new(size_t size)
{
  if (size >= kLargeBytes && largeAllocationsLeft >= 0 && largeAllocationsLeft-- == 0) {
    __scrt_throw_std_bad_alloc();
  }
  if (void* memory = std::malloc(size ? size : 1)) {
    return memory;
  }
  __scrt_throw_std_bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, size_t) noexcept { std::free(memory); }

namespace flutter_inappwebview_plugin
{
  namespace
  {
    using flutter::EncodableMap;
    using flutter::EncodableValue;

    class FakeMessenger : public flutter::BinaryMessenger
    {
    public:
      void Send(const std::string&, const uint8_t*, size_t, flutter::BinaryReply reply) const override
      {
        lastReply = std::move(reply);
      }
      void SetMessageHandler(const std::string&, flutter::BinaryMessageHandler handler) override
      {
        messageHandler = std::move(handler);
      }

      mutable flutter::BinaryReply lastReply;
      flutter::BinaryMessageHandler messageHandler;
    };

    struct Outcome
    {
      int values = 0;
      int defaults = 0;
      int errors = 0;
      size_t bytes = 0;
    };

    std::unique_ptr<BaseCallbackResult<const std::shared_ptr<std::vector<uint8_t>>>> MakeCallback(Outcome& outcome)
    {
      auto callback = std::make_unique<BaseCallbackResult<const std::shared_ptr<std::vector<uint8_t>>>>();
      callback->decodeResult = [](const EncodableValue* value)
        {
          const auto& map = std::get<EncodableMap>(*value);
          return std::make_shared<std::vector<uint8_t>>(
            std::get<std::vector<uint8_t>>(map.at(EncodableValue("data"))));
        };
      callback->nonNullSuccess = [&outcome](const std::shared_ptr<std::vector<uint8_t>> data)
        {
          outcome.values++;
          outcome.bytes = data->size();
          return false;
        };
      callback->defaultBehaviour = [&outcome](const std::optional<std::shared_ptr<std::vector<uint8_t>>>)
        {
          outcome.defaults++;
        };
      callback->error = [&outcome](const std::string&, const std::string&, const EncodableValue*)
        {
          outcome.errors++;
        };
      return callback;
    }

    std::unique_ptr<std::vector<uint8_t>> LargeReply()
    {
      return flutter::StandardMethodCodec::GetInstance().EncodeSuccessEnvelope(
        std::make_unique<EncodableValue>(EncodableMap{
          {EncodableValue("data"), EncodableValue(std::vector<uint8_t>(kLargeBytes, 7))},
          {EncodableValue("text"), EncodableValue(std::string(kLargeBytes, 'a'))},
          {EncodableValue("list"), EncodableValue(flutter::EncodableList{
            EncodableValue(std::vector<double>(kLargeBytes / sizeof(double), 0.5))})}}).get());
    }

    // Replies with |kLargeBytes| bytes while the large allocation number
    // |failing| fails, and returns whether that allocation was reached.
    bool Reply(const flutter::MethodCodec<EncodableValue>& codec, int failing, Outcome& outcome)
    {
      FakeMessenger messenger;
      flutter::MethodChannel<EncodableValue> channel(&messenger, "test", &codec);
      channel.InvokeMethod("load", nullptr, MakeCallback(outcome));
      const auto reply = LargeReply();
      const FailLargeAllocationAfter failure(failing);
      messenger.lastReply(reply->data(), reply->size());
      return largeAllocationsLeft < 0;
    }
  }

  TEST(MemorySafeMethodCodec, ReadsEveryTypeLikeTheStandardCodec)
  {
    const EncodableValue sent(EncodableMap{
      {EncodableValue("null"), EncodableValue()},
      {EncodableValue(true), EncodableValue(false)},
      {EncodableValue(int32_t{-5}), EncodableValue(int64_t{1} << 40)},
      {EncodableValue("double"), EncodableValue(0.25)},
      {EncodableValue(""), EncodableValue(std::string(300, 'x'))},
      {EncodableValue("empty"), EncodableValue(std::vector<uint8_t>())},
      {EncodableValue("bytes"), EncodableValue(std::vector<uint8_t>{0, 1, 255})},
      {EncodableValue("ints"), EncodableValue(std::vector<int32_t>{-1, 2})},
      {EncodableValue("longs"), EncodableValue(std::vector<int64_t>{-1, int64_t{1} << 40})},
      {EncodableValue("floats"), EncodableValue(std::vector<float>{0.5f, -1.0f})},
      {EncodableValue("doubles"), EncodableValue(std::vector<double>{0.5, -1.0})},
      {EncodableValue("list"), EncodableValue(flutter::EncodableList{
        EncodableValue("a"), EncodableValue(EncodableMap{}), EncodableValue(flutter::EncodableList{})})}});
    const auto message = flutter::StandardMethodCodec::GetInstance().EncodeMethodCall(
      flutter::MethodCall<EncodableValue>("name", std::make_unique<EncodableValue>(sent)));

    const auto call = MemorySafeMethodCodec::GetInstance().DecodeMethodCall(*message);

    ASSERT_NE(call, nullptr);
    EXPECT_EQ(call->method_name(), "name");
    EXPECT_TRUE(*call->arguments() == sent);
  }

  TEST(MemorySafeMethodCodec, DeliversLargeReply)
  {
    Outcome outcome;
    EXPECT_FALSE(Reply(MemorySafeMethodCodec::GetInstance(), 1000, outcome));
    EXPECT_EQ(outcome.values, 1);
    EXPECT_EQ(outcome.defaults, 0);
    EXPECT_EQ(outcome.errors, 0);
    EXPECT_EQ(outcome.bytes, kLargeBytes);
  }

  // Whichever copy of the bytes runs out of memory, the request completes once.
  TEST(MemorySafeMethodCodec, CompletesReplyThatDoesNotFitInMemory)
  {
    int failing = 0;
    while (true) {
      Outcome outcome;
      bool reached = false;
      ASSERT_NO_THROW(reached = Reply(MemorySafeMethodCodec::GetInstance(), failing, outcome)) << failing;
      if (!reached) {
        break;
      }
      EXPECT_EQ(outcome.values, 0) << failing;
      EXPECT_EQ(outcome.defaults, 0) << failing;
      EXPECT_EQ(outcome.errors, 1) << failing;
      failing++;
    }
    EXPECT_GE(failing, 4);
  }

  TEST(MemorySafeMethodCodec, DoesNotCompleteTwiceWhenTheHandlerRunsOutOfMemory)
  {
    FakeMessenger messenger;
    flutter::MethodChannel<EncodableValue> channel(&messenger, "test", &MemorySafeMethodCodec::GetInstance());
    int completions = 0;
    channel.InvokeMethod("load", nullptr, std::make_unique<flutter::MethodResultFunctions<EncodableValue>>(
      [&completions](const EncodableValue*) { completions++; __scrt_throw_std_bad_alloc(); },
      [&completions](const std::string&, const std::string&, const EncodableValue*) { completions++; },
      [&completions]() { completions++; }));
    const auto reply = LargeReply();
    EXPECT_ANY_THROW(messenger.lastReply(reply->data(), reply->size()));
    EXPECT_EQ(completions, 1);
  }

  TEST(MemorySafeMethodCodec, PreservesOrdinaryErrorsWithoutAnErrorHandler)
  {
    FakeMessenger messenger;
    flutter::MethodChannel<EncodableValue> channel(&messenger, "test", &MemorySafeMethodCodec::GetInstance());
    int defaults = 0;
    auto callback = std::make_unique<BaseCallbackResult<const EncodableValue*>>();
    callback->defaultBehaviour = [&defaults](auto) { ++defaults; };
    channel.InvokeMethod("load", nullptr, std::move(callback));
    // Even a matching error code from Dart is a normal remote error.
    const auto reply = flutter::StandardMethodCodec::GetInstance().EncodeErrorEnvelope(
      kReplyNotDecodedCode, "An unrelated error", nullptr);
    messenger.lastReply(reply->data(), reply->size());
    EXPECT_EQ(defaults, 0);
  }

  TEST(MemorySafeMethodCodec, CleansUpDecodeFailureWithoutAnErrorHandler)
  {
    FakeMessenger messenger;
    flutter::MethodChannel<EncodableValue> channel(&messenger, "test", &MemorySafeMethodCodec::GetInstance());
    int defaults = 0;
    auto callback = std::make_unique<BaseCallbackResult<const EncodableValue*>>();
    callback->defaultBehaviour = [&defaults](auto) { ++defaults; };
    channel.InvokeMethod("load", nullptr, std::move(callback));
    const auto reply = LargeReply();
    const FailLargeAllocationAfter failure(0);
    messenger.lastReply(reply->data(), reply->size());
    EXPECT_EQ(defaults, 1);
  }

  TEST(MemorySafeMethodCodec, AnswersCallThatDoesNotFitInMemory)
  {
    FakeMessenger messenger;
    flutter::MethodChannel<EncodableValue> channel(&messenger, "test", &MemorySafeMethodCodec::GetInstance());
    int handled = 0;
    channel.SetMethodCallHandler([&handled](const auto&, auto result) { handled++; result->Success(); });
    const auto message = flutter::StandardMethodCodec::GetInstance().EncodeMethodCall(
      flutter::MethodCall<EncodableValue>("postUrl",
        std::make_unique<EncodableValue>(std::vector<uint8_t>(kLargeBytes, 7))));

    int emptyReplies = 0;
    {
      const FailLargeAllocationAfter failure(0);
      messenger.messageHandler(message->data(), message->size(),
        [&emptyReplies](const uint8_t*, size_t size) { emptyReplies += size == 0; });
    }
    EXPECT_EQ(handled, 0);
    EXPECT_EQ(emptyReplies, 1);

    messenger.messageHandler(message->data(), message->size(), [](const uint8_t*, size_t) {});
    EXPECT_EQ(handled, 1);
  }
}
