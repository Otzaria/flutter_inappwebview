#include "engine_bound_messenger.h"

namespace flutter_inappwebview_plugin
{
  EngineBoundMessenger::EngineBoundMessenger(flutter::BinaryMessenger* messenger,
    FlutterDesktopMessengerRef engineMessenger)
    : EngineBoundMessenger(messenger,
      [engineMessenger] { return FlutterDesktopMessengerIsAvailable(engineMessenger); })
  {}

  EngineBoundMessenger::EngineBoundMessenger(flutter::BinaryMessenger* messenger,
    std::function<bool()> isAvailable)
    : messenger_(messenger), isAvailable_(std::move(isAvailable))
  {}

  void EngineBoundMessenger::Send(const std::string& channel,
    const uint8_t* message,
    size_t message_size,
    flutter::BinaryReply reply) const
  {
    if (isAvailable_()) {
      messenger_->Send(channel, message, message_size, std::move(reply));
    }
  }

  void EngineBoundMessenger::SetMessageHandler(const std::string& channel,
    flutter::BinaryMessageHandler handler)
  {
    if (isAvailable_()) {
      messenger_->SetMessageHandler(channel, std::move(handler));
    }
  }
}
