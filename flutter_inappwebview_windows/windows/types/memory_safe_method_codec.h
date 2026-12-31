#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_MEMORY_SAFE_METHOD_CODEC_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_MEMORY_SAFE_METHOD_CODEC_H_

#include <flutter/standard_codec_serializer.h>
#include <flutter/standard_method_codec.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace flutter_inappwebview_plugin
{
  // These strings are created before a reply fails, when memory is available.
  inline const std::string kReplyNotDecodedCode = "reply_not_decoded";
  inline const std::string kReplyNotDecodedMessage = "The reply could not be decoded";

  // Reads the types that own memory straight into the returned value.
  // The standard serializer copies them through EncodableValue's converting
  // constructor, which is noexcept: there, std::bad_alloc cannot be caught.
  class MemorySafeCodecSerializer : public flutter::StandardCodecSerializer
  {
  public:
    static const MemorySafeCodecSerializer& GetInstance()
    {
      static const MemorySafeCodecSerializer instance;
      return instance;
    }

  protected:
    flutter::EncodableValue ReadValueOfType(uint8_t type, flutter::ByteStreamReader* stream) const override
    {
      // Type bytes of Flutter's standard message codec.
      switch (type) {
        case 5: // large integer, sent as text
        case 7:
          return ReadArray<std::string>(stream);
        case 8:
          return ReadArray<std::vector<uint8_t>>(stream);
        case 9:
          return ReadArray<std::vector<int32_t>>(stream);
        case 10:
          return ReadArray<std::vector<int64_t>>(stream);
        case 11:
          return ReadArray<std::vector<double>>(stream);
        case 14:
          return ReadArray<std::vector<float>>(stream);
        case 12: {
          const size_t length = ReadSize(stream);
          flutter::EncodableValue value;
          auto& list = value.emplace<flutter::EncodableList>();
          list.reserve(length);
          for (size_t i = 0; i < length; i++) {
            list.push_back(ReadValue(stream));
          }
          return value;
        }
        case 13: {
          const size_t length = ReadSize(stream);
          flutter::EncodableValue value;
          auto& map = value.emplace<flutter::EncodableMap>();
          for (size_t i = 0; i < length; i++) {
            flutter::EncodableValue key = ReadValue(stream);
            flutter::EncodableValue item = ReadValue(stream);
            map.emplace(std::move(key), std::move(item));
          }
          return value;
        }
        default:
          return flutter::StandardCodecSerializer::ReadValueOfType(type, stream);
      }
    }

  private:
    template <typename T>
    flutter::EncodableValue ReadArray(flutter::ByteStreamReader* stream) const
    {
      constexpr uint8_t itemSize = sizeof(typename T::value_type);
      const size_t length = ReadSize(stream);
      flutter::EncodableValue value;
      auto& items = value.emplace<T>();
      items.resize(length);
      if constexpr (itemSize > 1) {
        stream->ReadAlignment(itemSize);
      }
      stream->ReadBytes(reinterpret_cast<uint8_t*>(items.data()), length * itemSize);
      return value;
    }
  };

  // The standard codec, except that a message from Dart that does not fit in
  // memory is reported as an error. The engine calls the plugin with no
  // exception handler above it, so std::bad_alloc would end the process.
  //
  // The handlers catch everything: the plugin is built with _HAS_EXCEPTIONS=0,
  // where std::bad_alloc names another type than the one operator new throws.
  class MemorySafeMethodCodec : public flutter::MethodCodec<flutter::EncodableValue>
  {
  public:
    static const MemorySafeMethodCodec& GetInstance()
    {
      static const MemorySafeMethodCodec instance;
      return instance;
    }

  protected:
    std::unique_ptr<flutter::MethodCall<flutter::EncodableValue>> DecodeMethodCallInternal(
      const uint8_t* message, size_t message_size) const override
    {
      try {
        return standard().DecodeMethodCall(message, message_size);
      }
      catch (...) {
        return nullptr;
      }
    }

    std::unique_ptr<std::vector<uint8_t>> EncodeMethodCallInternal(
      const flutter::MethodCall<flutter::EncodableValue>& method_call) const override
    {
      return standard().EncodeMethodCall(method_call);
    }

    std::unique_ptr<std::vector<uint8_t>> EncodeSuccessEnvelopeInternal(
      const flutter::EncodableValue* result) const override
    {
      return standard().EncodeSuccessEnvelope(result);
    }

    std::unique_ptr<std::vector<uint8_t>> EncodeErrorEnvelopeInternal(
      const std::string& error_code, const std::string& error_message,
      const flutter::EncodableValue* error_details) const override
    {
      return standard().EncodeErrorEnvelope(error_code, error_message, error_details);
    }

    bool DecodeAndProcessResponseEnvelopeInternal(
      const uint8_t* response, size_t response_size,
      flutter::MethodResult<flutter::EncodableValue>* result) const override
    {
      ForwardingResult forwarding(result);
      try {
        return standard().DecodeAndProcessResponseEnvelope(response, response_size, &forwarding);
      }
      catch (...) {
        // The handler already ran: do not complete it twice.
        if (forwarding.forwarded) {
          throw;
        }
        result->Error(kReplyNotDecodedCode, kReplyNotDecodedMessage);
        return true;
      }
    }

  private:
    class ForwardingResult : public flutter::MethodResult<flutter::EncodableValue>
    {
    public:
      explicit ForwardingResult(flutter::MethodResult<flutter::EncodableValue>* target) : target_(target) {}

      bool forwarded = false;

    protected:
      void SuccessInternal(const flutter::EncodableValue* result) override
      {
        forwarded = true;
        if (result) {
          target_->Success(*result);
        }
        else {
          target_->Success();
        }
      }

      void ErrorInternal(const std::string& error_code, const std::string& error_message,
        const flutter::EncodableValue* error_details) override
      {
        forwarded = true;
        if (error_details) {
          target_->Error(error_code, error_message, *error_details);
        }
        else {
          target_->Error(error_code, error_message);
        }
      }

      void NotImplementedInternal() override
      {
        forwarded = true;
        target_->NotImplemented();
      }

    private:
      flutter::MethodResult<flutter::EncodableValue>* target_;
    };

    static const flutter::StandardMethodCodec& standard()
    {
      return flutter::StandardMethodCodec::GetInstance(&MemorySafeCodecSerializer::GetInstance());
    }
  };
}

#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_MEMORY_SAFE_METHOD_CODEC_H_
