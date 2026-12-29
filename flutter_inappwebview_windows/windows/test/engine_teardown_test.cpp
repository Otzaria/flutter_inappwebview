#include <flutter/plugin_registrar.h>
#include <flutter/plugin_registrar_windows.h>
#include <flutter_windows.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "types/channel_delegate.h"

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
class ChannelOwnerPlugin : public flutter::Plugin {
public:
  ChannelOwnerPlugin(flutter::PluginRegistrarWindows* registrar, bool* destroyed)
    : delegate_(registrar->messenger(), "engine_teardown_test/channel"),
      destroyed_(destroyed)
  {}

  ~ChannelOwnerPlugin() override
  {
    delegate_.UnregisterMethodCallHandler();
    *destroyed_ = true;
  }

private:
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

  auto* registrar = flutter::PluginRegistrarManager::GetInstance()
    ->GetRegistrar<flutter::PluginRegistrarWindows>(
      FlutterDesktopEngineGetPluginRegistrar(engine, "EngineTeardownTest"));
  bool destroyed = false;
  registrar->AddPlugin(std::make_unique<ChannelOwnerPlugin>(registrar, &destroyed));

  // What the runner does on WM_DESTROY.
  FlutterDesktopViewControllerDestroy(controller);
  EXPECT_TRUE(destroyed);
}

}  // namespace
}  // namespace flutter_inappwebview_plugin::test
