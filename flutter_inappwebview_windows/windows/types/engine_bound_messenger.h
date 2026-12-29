#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_ENGINE_BOUND_MESSENGER_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_ENGINE_BOUND_MESSENGER_H_

#include <flutter/binary_messenger.h>
#include <flutter_messenger.h>

#include <functional>

namespace flutter_inappwebview_plugin
{
  // The messenger every channel of the plugin uses.
  //
  // ~FlutterWindowsEngine detaches the messenger from the engine before it
  // runs the plugin registrar destruction callbacks, and the C API then
  // dereferences a null engine (Otzaria/otzaria#8447). The plugin's objects
  // unregister their handlers when they are destroyed, so drop every call
  // once the engine is gone: it has no handlers left to remove.
  class EngineBoundMessenger : public flutter::BinaryMessenger {
  public:
    // engineMessenger is the C messenger behind messenger.
    EngineBoundMessenger(flutter::BinaryMessenger* messenger,
      FlutterDesktopMessengerRef engineMessenger);
    EngineBoundMessenger(flutter::BinaryMessenger* messenger,
      std::function<bool()> isAvailable);

    void Send(const std::string& channel,
      const uint8_t* message,
      size_t message_size,
      flutter::BinaryReply reply = nullptr) const override;

    void SetMessageHandler(const std::string& channel,
      flutter::BinaryMessageHandler handler) override;

  private:
    flutter::BinaryMessenger* messenger_;
    std::function<bool()> isAvailable_;
  };
}

#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_ENGINE_BOUND_MESSENGER_H_
