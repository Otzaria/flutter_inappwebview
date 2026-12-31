#include <flutter/plugin_registrar.h>
#include <flutter/plugin_registrar_windows.h>
#include <flutter_windows.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "types/channel_delegate.h"
#include "types/engine_bound_messenger.h"

// Otzaria/otzaria#8447: the runner destroys the Flutter view controller on
// WM_DESTROY. ~FlutterWindowsEngine detaches the messenger from the engine
// first and only then runs the plugin registrar destruction callbacks, so a
// plugin that unregisters a channel from its destructor (every live WebView
// does) used to call FlutterDesktopMessengerSetCallback on a null engine.

namespace flutter_inappwebview_plugin::test {
namespace {

std::wstring Widen(const std::string& path)
{
  return std::wstring(path.begin(), path.end());
}

// Owns a channel the way WebViews do: the engine destroys it from its
// registrar destruction callbacks, and it unregisters the handler then.
// The messenger is built the way FlutterInappwebviewWindowsPlugin builds it.
class ChannelOwnerPlugin : public flutter::Plugin {
public:
  ChannelOwnerPlugin(flutter::PluginRegistrarWindows* registrar,
    FlutterDesktopMessengerRef engineMessenger, bool* destroyed)
    : messenger_(registrar->messenger(), engineMessenger),
      delegate_(&messenger_, "engine_teardown_test/channel"),
      destroyed_(destroyed)
  {}

  ~ChannelOwnerPlugin() override
  {
    delegate_.UnregisterMethodCallHandler();
    *destroyed_ = true;
  }

private:
  EngineBoundMessenger messenger_;
  ChannelDelegate delegate_;
  bool* destroyed_;
};

TEST(EngineTeardown, ViewControllerDestroyWithLiveChannel)
{
  const std::wstring assets = Widen(ENGINE_TEARDOWN_ASSETS);
  const std::wstring icu = Widen(ENGINE_TEARDOWN_ICU);
  FlutterDesktopEngineProperties properties{};
  properties.assets_path = assets.c_str();
  properties.icu_data_path = icu.c_str();
  FlutterDesktopEngineRef engine = FlutterDesktopEngineCreate(&properties);
  ASSERT_NE(engine, nullptr);
  // The controller owns the engine, as in the runner template.
  FlutterDesktopViewControllerRef controller =
    FlutterDesktopViewControllerCreate(64, 64, engine);
  ASSERT_NE(controller, nullptr);

  FlutterDesktopPluginRegistrarRef registrarRef =
    FlutterDesktopEngineGetPluginRegistrar(engine, "EngineTeardownTest");
  auto* registrar = flutter::PluginRegistrarManager::GetInstance()
    ->GetRegistrar<flutter::PluginRegistrarWindows>(registrarRef);
  bool destroyed = false;
  registrar->AddPlugin(std::make_unique<ChannelOwnerPlugin>(registrar,
    FlutterDesktopPluginRegistrarGetMessenger(registrarRef), &destroyed));

  // What the runner does on WM_DESTROY.
  FlutterDesktopViewControllerDestroy(controller);
  EXPECT_TRUE(destroyed);
}

class RecordingMessenger : public flutter::BinaryMessenger {
public:
  mutable int sends = 0;
  int handlerCalls = 0;
  bool lastHandlerSet = false;

  void Send(const std::string&, const uint8_t*, size_t,
    flutter::BinaryReply) const override
  {
    ++sends;
  }

  void SetMessageHandler(const std::string&,
    flutter::BinaryMessageHandler handler) override
  {
    ++handlerCalls;
    lastHandlerSet = handler != nullptr;
  }
};

// A WebView closed while the engine runs must still remove its handler.
TEST(EngineBoundMessenger, ForwardsWhileTheEngineRuns)
{
  RecordingMessenger inner;
  EngineBoundMessenger messenger(&inner, [] { return true; });
  {
    ChannelDelegate delegate(&messenger, "engine_teardown_test/live");
    EXPECT_EQ(inner.handlerCalls, 1);
    EXPECT_TRUE(inner.lastHandlerSet);
    delegate.UnregisterMethodCallHandler();
  }
  EXPECT_EQ(inner.handlerCalls, 2);
  EXPECT_FALSE(inner.lastHandlerSet);
  messenger.Send("engine_teardown_test/live", nullptr, 0);
  EXPECT_EQ(inner.sends, 1);
}

TEST(EngineBoundMessenger, DropsCallsOnceTheEngineIsGone)
{
  RecordingMessenger inner;
  bool available = true;
  EngineBoundMessenger messenger(&inner, [&available] { return available; });
  ChannelDelegate delegate(&messenger, "engine_teardown_test/gone");
  available = false;
  delegate.UnregisterMethodCallHandler();
  messenger.Send("engine_teardown_test/gone", nullptr, 0);
  EXPECT_EQ(inner.handlerCalls, 1);
  EXPECT_EQ(inner.sends, 0);
}

}  // namespace
}  // namespace flutter_inappwebview_plugin::test
