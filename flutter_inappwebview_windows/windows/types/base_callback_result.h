#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_BASE_CALLBACK_RESULT_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_BASE_CALLBACK_RESULT_H_

#include <flutter/method_result_functions.h>
#include <flutter/standard_method_codec.h>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include "../utils/log.h"
#include "memory_safe_method_codec.h"

namespace flutter_inappwebview_plugin
{
  template <typename T>
  class BaseCallbackResult : public flutter::MethodResultFunctions<flutter::EncodableValue>
  {
  public:
    flutter::ResultHandlerError<flutter::EncodableValue> error;
    flutter::ResultHandlerNotImplemented<flutter::EncodableValue> notImplemented;
    std::function<bool(const T result)> nonNullSuccess = [](const T result) { return true; };
    std::function<bool()> nullSuccess = []() { return true; };
    std::function<void(const std::optional<T> result)> defaultBehaviour = [](const std::optional<T> result) {};
    std::function<std::optional<T>(const flutter::EncodableValue* result)> decodeResult = [](const flutter::EncodableValue* result) { return std::nullopt; };

    // Owner of the objects captured by the handlers above. Dart may reply long
    // after that owner is gone (a tab closed while an RPC was in flight), so an
    // expired token makes every handler a no-op instead of a use-after-free.
    std::optional<std::weak_ptr<void>> owner;

    // Cleanup that is safe after owner destruction, for example completing a
    // WebView2 deferral. It runs at most once when a late reply is dropped.
    std::function<void()> onOwnerGone;

    bool isOwnerGone()
    {
      if (!owner.has_value() || !owner.value().expired()) {
        return false;
      }
      debugLog("dropping a Dart reply that outlived its owner");
      if (onOwnerGone) {
        auto cleanup = std::move(onOwnerGone);
        cleanup();
      }
      return true;
    }

    void failToDecode()
    {
      if (error) {
        error(kReplyNotDecodedCode, kReplyNotDecodedMessage, nullptr);
      }
      else if (defaultBehaviour) {
        defaultBehaviour(std::nullopt);
      }
    }

    BaseCallbackResult<T>() :
      MethodResultFunctions(
        [this](const flutter::EncodableValue* val)
        {
          if (isOwnerGone()) {
            return;
          }
          auto decoded = true;
          // Initialized rather than assigned: T can be const.
          std::optional<T> result = [&]() -> std::optional<T>
            {
              try {
                if (decodeResult) {
                  return decodeResult(val);
                }
              }
              catch (...) {
                // Not std::bad_alloc: see MemorySafeMethodCodec.
                decoded = false;
              }
              return std::nullopt;
            }();
          if (!decoded) {
            failToDecode();
            return;
          }
          if constexpr (std::is_pointer_v<T>) {
            // Dart's null reply arrives as a null pointer, which is not a value.
            if (result.has_value() && result.value() == nullptr) {
              result.reset();
            }
          }
          auto shouldRunDefaultBehaviour = false;
          if (result.has_value()) {
            shouldRunDefaultBehaviour = nonNullSuccess ? nonNullSuccess(result.value()) : shouldRunDefaultBehaviour;
          }
          else {
            shouldRunDefaultBehaviour = nullSuccess ? nullSuccess() : shouldRunDefaultBehaviour;
          }
          if (shouldRunDefaultBehaviour && defaultBehaviour) {
            defaultBehaviour(result);
          }
        },
        [this](const std::string& error_code, const std::string& error_message, const flutter::EncodableValue* error_details)
        {
          if (isOwnerGone()) {
            return;
          }
          // The codec passes the local error by reference. A code with the same
          // text received from Dart still uses ordinary error handling.
          if (&error_code == &kReplyNotDecodedCode) {
            failToDecode();
          }
          else if (error) {
            error(error_code, error_message, error_details);
          }
        },
        [this]()
        {
          if (isOwnerGone()) {
            return;
          }
          if (defaultBehaviour) {
            defaultBehaviour(std::nullopt);
          }
          if (notImplemented) {
            notImplemented();
          }
        })
    {};
    virtual ~BaseCallbackResult<T>() {};
  };
}

#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_BASE_CALLBACK_RESULT_H_
