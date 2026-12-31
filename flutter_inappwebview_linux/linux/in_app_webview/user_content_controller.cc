// WPE WebKit User Content Controller implementation
//
// The WPE WebKit API for user content management is identical to WebKitGTK,
// so this implementation follows the same patterns.

#include "user_content_controller.h"

#include <jsc/jsc.h>

#include <algorithm>
#include <nlohmann/json.hpp>

#include "../utils/log.h"

namespace flutter_inappwebview_plugin {

using json = nlohmann::json;

namespace {

using HandlerOwners = std::map<std::string, size_t>;
using RegisterHandler = gboolean (*)(WebKitUserContentManager*, const char*, const char*);

HandlerOwners& handlerOwners(WebKitUserContentManager* manager, const char* key) {
  auto* owners = static_cast<HandlerOwners*>(g_object_get_data(G_OBJECT(manager), key));
  if (!owners) {
    owners = new HandlerOwners;
    g_object_set_data_full(G_OBJECT(manager), key, owners,
                           [](gpointer data) { delete static_cast<HandlerOwners*>(data); });
  }
  return *owners;
}

constexpr char kHandlerOwners[] = "flutter-inappwebview-script-handler-owners";
constexpr char kReplyHandlerOwners[] = "flutter-inappwebview-reply-handler-owners";

bool acquireHandler(WebKitUserContentManager* manager, const char* key,
                    const std::string& name, RegisterHandler registerHandler) {
  auto& owners = handlerOwners(manager, key);
  auto [entry, inserted] = owners.try_emplace(name, 0);
  if (inserted && !registerHandler(manager, name.c_str(), nullptr)) {
    owners.erase(entry);
    return false;
  }
  ++entry->second;
  return true;
}

void releaseHandlers(WebKitUserContentManager* manager, const char* key,
                     const std::vector<std::string>& names) {
  if (names.empty()) return;
  auto& owners = handlerOwners(manager, key);
  for (const auto& name : names) {
    auto entry = owners.find(name);
    if (entry != owners.end() && --entry->second == 0) {
      webkit_user_content_manager_unregister_script_message_handler(manager, name.c_str(),
                                                                    nullptr);
      owners.erase(entry);
    }
  }
}

}  // namespace

UserContentController::UserContentController(WebKitWebView* webview) {
  if (webview != nullptr) {
    content_manager_ = webkit_web_view_get_user_content_manager(webview);
    g_object_ref(content_manager_);
  }
}

UserContentController::~UserContentController() {
  if (!content_manager_) return;
  g_signal_handlers_disconnect_by_data(content_manager_, this);
  releaseHandlers(content_manager_, kHandlerOwners, registered_message_handlers_);
  releaseHandlers(content_manager_, kReplyHandlerOwners, registered_message_handlers_with_reply_);
  removeScripts(installed_user_scripts_);
  removeScripts(installed_plugin_scripts_);
  g_object_unref(content_manager_);
}

void UserContentController::addUserScript(std::shared_ptr<UserScript> userScript) {
  if (userScript == nullptr || content_manager_ == nullptr) {
    return;
  }

  // Store in our list
  if (userScript->injectionTime == UserScriptInjectionTime::atDocumentStart) {
    document_start_scripts_.push_back(userScript);
  } else {
    document_end_scripts_.push_back(userScript);
  }

  addScript(createWebKitUserScript(userScript), installed_user_scripts_);
}

void UserContentController::removeUserScriptAt(size_t index,
                                               UserScriptInjectionTime injectionTime) {
  auto& scripts = injectionTime == UserScriptInjectionTime::atDocumentStart
                      ? document_start_scripts_
                      : document_end_scripts_;

  if (index < scripts.size()) {
    scripts.erase(scripts.begin() + index);
    rebuildScripts();
  }
}

void UserContentController::removeUserScriptsByGroupName(const std::string& groupName) {
  auto removeFromVector = [&groupName](std::vector<std::shared_ptr<UserScript>>& scripts) {
    scripts.erase(std::remove_if(scripts.begin(), scripts.end(),
                                 [&groupName](const std::shared_ptr<UserScript>& script) {
                                   return script->groupName.has_value() &&
                                          script->groupName.value() == groupName;
                                 }),
                  scripts.end());
  };

  removeFromVector(document_start_scripts_);
  removeFromVector(document_end_scripts_);
  rebuildScripts();
}

void UserContentController::removeAllUserScripts() {
  document_start_scripts_.clear();
  document_end_scripts_.clear();

  removeScripts(installed_user_scripts_);
}

const std::vector<std::shared_ptr<UserScript>>& UserContentController::getUserScripts(
    UserScriptInjectionTime injectionTime) const {
  if (injectionTime == UserScriptInjectionTime::atDocumentStart) {
    return document_start_scripts_;
  }
  return document_end_scripts_;
}

void UserContentController::setScriptMessageHandler(ScriptMessageHandler handler) {
  script_message_handler_ = handler;
}

void UserContentController::registerScriptMessageHandler(const std::string& name) {
  if (content_manager_ == nullptr) {
    return;
  }

  // Check if already registered
  for (const auto& existing : registered_message_handlers_) {
    if (existing == name) {
      return;
    }
  }

  if (!acquireHandler(content_manager_, kHandlerOwners, name,
                      webkit_user_content_manager_register_script_message_handler)) {
    errorLog("UserContentController: Failed to register message handler " + name);
    return;
  }

  const std::string signalName = "script-message-received::" + name;
  g_signal_connect(content_manager_, signalName.c_str(), G_CALLBACK(onScriptMessageReceived), this);
  registered_message_handlers_.push_back(name);
}

void UserContentController::setScriptMessageWithReplyHandler(const std::string& name,
                                                             ScriptMessageWithReplyHandler handler) {
  script_message_with_reply_handlers_[name] = handler;
}

void UserContentController::registerScriptMessageHandlerWithReply(const std::string& name) {
  if (content_manager_ == nullptr) {
    return;
  }

  // Check if already registered
  for (const auto& existing : registered_message_handlers_with_reply_) {
    if (existing == name) {
      return;
    }
  }

  if (!acquireHandler(content_manager_, kReplyHandlerOwners, name,
                      webkit_user_content_manager_register_script_message_handler_with_reply)) {
    errorLog("UserContentController: Failed to register message handler " + name);
    return;
  }

  const std::string signalName = "script-message-with-reply-received::" + name;
  g_signal_connect(content_manager_, signalName.c_str(), G_CALLBACK(onScriptMessageWithReplyReceived), this);
  registered_message_handlers_with_reply_.push_back(name);
}

void UserContentController::addPluginScript(std::unique_ptr<PluginScript> pluginScript) {
  if (pluginScript == nullptr || content_manager_ == nullptr) {
    return;
  }

  // Register any message handlers required by this script using with_reply API
  // The with_reply API allows proper Promise resolution in iframes
  for (const auto& handlerName : pluginScript->messageHandlerNames) {
    registerScriptMessageHandlerWithReply(handlerName);
  }

  // Create a UserScript from the PluginScript
  // Constructor: groupName, source, injectionTime, forMainFrameOnly, allowedOriginRules,
  // contentWorld
  auto userScript = std::make_shared<UserScript>(
      pluginScript->groupName, pluginScript->source, pluginScript->injectionTime,
      pluginScript->forMainFrameOnly, pluginScript->allowedOriginRules,
      nullptr  // contentWorld
  );

  addScript(createWebKitUserScript(userScript), installed_plugin_scripts_);
}

void UserContentController::onScriptMessageReceived(WebKitUserContentManager* manager,
                                                    JSCValue* value, gpointer user_data) {
  auto* self = static_cast<UserContentController*>(user_data);

  if (self == nullptr || self->script_message_handler_ == nullptr) {
    return;
  }

  if (value == nullptr) {
    return;
  }

  // Get the JSCContext from the value - this is the context of the frame that sent the message
  // (for iframe support). Must be extracted before any scope issues.
  JSCContext* jscContext = jsc_value_get_context(value);

  // Convert JSC value to string (JSON)
  gchar* jsonStr = nullptr;

  if (jsc_value_is_object(value)) {
    // Get the context and use JSON.stringify
    if (jscContext != nullptr) {
      // Evaluate JSON.stringify(value) properly
      // First, create a reference to the value in a global variable
      jsc_context_set_value(jscContext, "__inappwebview_temp_value", value);

      // Then stringify it
      JSCValue* jsonResult =
          jsc_context_evaluate(jscContext, "JSON.stringify(__inappwebview_temp_value)", -1);

      if (jsonResult != nullptr && jsc_value_is_string(jsonResult)) {
        jsonStr = jsc_value_to_string(jsonResult);
      }

      // Clean up
      if (jsonResult != nullptr) {
        g_object_unref(jsonResult);
      }

      // Remove the temp variable (ignore result)
      JSCValue* deleteResult =
          jsc_context_evaluate(jscContext, "delete __inappwebview_temp_value", -1);
      if (deleteResult != nullptr) {
        g_object_unref(deleteResult);
      }
    }
  } else if (jsc_value_is_string(value)) {
    jsonStr = jsc_value_to_string(value);
  }

  if (jsonStr != nullptr) {
    // The handler name is extracted from the signal name by WebKit,
    // but for our purposes we need to get it from the message body
    // Pass the JSCContext so internal handlers can resolve Promises in the correct frame (iframe support)
    self->script_message_handler_("callHandler", std::string(jsonStr), jscContext);
    g_free(jsonStr);
  }
}

WebKitUserScript* UserContentController::createWebKitUserScript(
    const std::shared_ptr<UserScript>& userScript) const {
  if (userScript == nullptr) {
    return nullptr;
  }

  WebKitUserScriptInjectionTime webkitTime =
      userScript->injectionTime == UserScriptInjectionTime::atDocumentStart
          ? WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START
          : WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END;

  WebKitUserContentInjectedFrames frames = userScript->forMainFrameOnly
                                               ? WEBKIT_USER_CONTENT_INJECT_TOP_FRAME
                                               : WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES;

  return webkit_user_script_new(userScript->source.c_str(), frames, webkitTime,
                                nullptr,  // allow_list
                                nullptr   // block_list
  );
}

void UserContentController::addScript(WebKitUserScript* script,
                                      std::vector<WebKitUserScript*>& installed) {
  if (!script) return;
  installed.push_back(script);
  webkit_user_content_manager_add_script(content_manager_, script);
}

void UserContentController::removeScripts(std::vector<WebKitUserScript*>& installed) {
  for (auto* script : installed) {
    webkit_user_content_manager_remove_script(content_manager_, script);
    webkit_user_script_unref(script);
  }
  installed.clear();
}

void UserContentController::rebuildScripts() {
  removeScripts(installed_user_scripts_);
  for (const auto& script : document_start_scripts_) {
    addScript(createWebKitUserScript(script), installed_user_scripts_);
  }
  for (const auto& script : document_end_scripts_) {
    addScript(createWebKitUserScript(script), installed_user_scripts_);
  }
}

gboolean UserContentController::onScriptMessageWithReplyReceived(
    WebKitUserContentManager* manager,
    JSCValue* value,
    WebKitScriptMessageReply* reply,
    gpointer user_data) {
  auto* self = static_cast<UserContentController*>(user_data);

  if (self == nullptr) {
    return FALSE;
  }

  if (value == nullptr || reply == nullptr) {
    return FALSE;
  }

  // Convert JSC value to JSON string
  gchar* jsonStr = nullptr;
  JSCContext* jscContext = jsc_value_get_context(value);

  if (jsc_value_is_object(value)) {
    if (jscContext != nullptr) {
      jsc_context_set_value(jscContext, "__inappwebview_temp_value", value);
      JSCValue* jsonResult =
          jsc_context_evaluate(jscContext, "JSON.stringify(__inappwebview_temp_value)", -1);
      if (jsonResult != nullptr && jsc_value_is_string(jsonResult)) {
        jsonStr = jsc_value_to_string(jsonResult);
      }
      if (jsonResult != nullptr) {
        g_object_unref(jsonResult);
      }
      JSCValue* deleteResult =
          jsc_context_evaluate(jscContext, "delete __inappwebview_temp_value", -1);
      if (deleteResult != nullptr) {
        g_object_unref(deleteResult);
      }
    }
  } else if (jsc_value_is_string(value)) {
    jsonStr = jsc_value_to_string(value);
  }

  if (jsonStr == nullptr) {
    return FALSE;
  }

  std::string jsonBody(jsonStr);
  g_free(jsonStr);

  // The signal detail contains the WebKit handler name (e.g., "callHandler")
  // We need to try all registered handlers since we can't easily extract the detail
  // The "callHandler" handler is the main one that handles all JavaScript bridge calls
  
  // First try to find the handler using the handlerName from the JSON body
  // This is for backwards compatibility with handlers that use different names
  try {
    json body = json::parse(jsonBody);
    if (body.contains("handlerName") && body["handlerName"].is_string()) {
      std::string handlerName = body["handlerName"].get<std::string>();
      
      auto it = self->script_message_with_reply_handlers_.find(handlerName);
      if (it != self->script_message_with_reply_handlers_.end()) {
        bool handled = it->second(jsonBody, reply);
        return handled ? TRUE : FALSE;
      }
    }
  } catch (const std::exception& e) {
    // Ignore parse errors, try fallback
  }
  
  // Fallback: If "callHandler" is registered, use it as the main handler
  // This is the primary path for the JavaScript bridge
  auto callHandlerIt = self->script_message_with_reply_handlers_.find("callHandler");
  if (callHandlerIt != self->script_message_with_reply_handlers_.end()) {
    bool handled = callHandlerIt->second(jsonBody, reply);
    return handled ? TRUE : FALSE;
  }

  errorLog("UserContentController: No handler found for with_reply message");
  return FALSE;
}

}  // namespace flutter_inappwebview_plugin
