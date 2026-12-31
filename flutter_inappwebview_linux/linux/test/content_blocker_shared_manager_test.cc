#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

// === Fake GLib, Flutter and WebKit API ===

using gchar = char;
using gpointer = void*;
struct GObject {};
struct GAsyncResult {};
struct GCancellable {};
struct GError { const char* message; };
struct GBytes {};

struct FlValue { std::string rules; };
constexpr int FL_VALUE_TYPE_LIST = 1;
int fl_value_get_type(FlValue*) { return FL_VALUE_TYPE_LIST; }
size_t fl_value_get_length(FlValue* value) { return value->rules.size(); }

struct WebKitUserContentFilter { std::string identifier; };
// WebKit keeps one filter per identifier: adding it again replaces it, and removing it once
// removes it, however many views added it.
struct WebKitUserContentManager {
  std::set<std::string> filters;
  size_t add_calls = 0;
  size_t refs = 1;
};
struct WebKitUserContentFilterStore : GObject {};

#define WEBKIT_IS_USER_CONTENT_MANAGER(manager) ((manager) != nullptr)
#define WEBKIT_USER_CONTENT_FILTER_STORE(store) static_cast<WebKitUserContentFilterStore*>(store)

using GAsyncReadyCallback = void (*)(GObject*, GAsyncResult*, gpointer);

static WebKitUserContentFilterStore store;
static std::vector<std::function<void()>> pending_loads;
static std::string loaded_identifier;

const char* g_get_user_cache_dir() { return nullptr; }
void g_object_unref(void*) {}
void g_object_ref(WebKitUserContentManager* manager) { ++manager->refs; }
void g_object_unref(WebKitUserContentManager* manager) { --manager->refs; }
void g_error_free(GError*) {}
void g_strfreev(gchar**) {}
GBytes* g_bytes_new(const void*, size_t) { return nullptr; }
void g_bytes_unref(GBytes*) {}

WebKitUserContentFilterStore* webkit_user_content_filter_store_new(const char*) { return &store; }
void webkit_user_content_filter_store_remove(WebKitUserContentFilterStore*, const char*,
                                             GCancellable*, GAsyncReadyCallback, gpointer) {}
void webkit_user_content_filter_store_remove_finish(WebKitUserContentFilterStore*, GAsyncResult*,
                                                    GError**) {}
void webkit_user_content_filter_store_fetch_identifiers(WebKitUserContentFilterStore*,
                                                        GCancellable*,
                                                        GAsyncReadyCallback callback,
                                                        gpointer data) {
  callback(&store, nullptr, data);
}
gchar** webkit_user_content_filter_store_fetch_identifiers_finish(WebKitUserContentFilterStore*,
                                                                  GAsyncResult*) {
  return nullptr;
}
void webkit_user_content_filter_store_load(WebKitUserContentFilterStore*, const char* identifier,
                                           GCancellable*, GAsyncReadyCallback callback,
                                           gpointer data) {
  pending_loads.push_back([identifier = std::string(identifier), callback, data] {
    loaded_identifier = identifier;
    callback(&store, nullptr, data);
  });
}
WebKitUserContentFilter* webkit_user_content_filter_store_load_finish(
    WebKitUserContentFilterStore*, GAsyncResult*, GError**) {
  return new WebKitUserContentFilter{loaded_identifier};
}
void webkit_user_content_filter_store_save(WebKitUserContentFilterStore*, const char*, GBytes*,
                                           GCancellable*, GAsyncReadyCallback, gpointer) {}
WebKitUserContentFilter* webkit_user_content_filter_store_save_finish(
    WebKitUserContentFilterStore*, GAsyncResult*, GError**) {
  return nullptr;
}
void webkit_user_content_filter_unref(WebKitUserContentFilter* filter) { delete filter; }
void webkit_user_content_manager_add_filter(WebKitUserContentManager* manager,
                                            WebKitUserContentFilter* filter) {
  ++manager->add_calls;
  manager->filters.insert(filter->identifier);
}
void webkit_user_content_manager_remove_filter_by_id(WebKitUserContentManager* manager,
                                                     const char* identifier) {
  manager->filters.erase(identifier);
}
void webkit_user_content_manager_remove_all_filters(WebKitUserContentManager* manager) {
  manager->filters.clear();
}

namespace flutter_inappwebview_plugin {
void errorLog(const std::string& message) { std::cerr << message << std::endl; }
std::string resolve_application_id_sanitized() { return "content-blocker-test"; }
}  // namespace flutter_inappwebview_plugin

#include "content_blocker_handler_under_test.h"
#include "content_blocker_handler_under_test.inc"

namespace flutter_inappwebview_plugin {
std::string ContentBlockerHandler::convertToJsonString(FlValue* value) { return value->rules; }
}  // namespace flutter_inappwebview_plugin

using flutter_inappwebview_plugin::ContentBlockerHandler;

// === Tests ===

static void check(bool value, const std::string& message) {
  if (!value) {
    std::cerr << "FAIL: " << message << std::endl;
    std::exit(1);
  }
}

static void request(ContentBlockerHandler& handler, const std::string& rules) {
  FlValue value{rules};
  handler.setContentBlockers(&value, nullptr);
}

static void finishLoads() {
  auto loads = std::move(pending_loads);
  pending_loads.clear();
  for (auto& load : loads) load();
}

static void apply(ContentBlockerHandler& handler, const std::string& rules) {
  request(handler, rules);
  finishLoads();
}

static std::string idOf(const std::string& rules) {
  WebKitUserContentManager manager;
  ContentBlockerHandler handler(&manager);
  apply(handler, rules);
  check(manager.filters.size() == 1, "rules must be applied");
  return *manager.filters.begin();
}

int main() {
  const std::string a = idOf("a");
  const std::string b = idOf("b");
  const std::string c = idOf("c");
  using Filters = std::set<std::string>;

  {
    WebKitUserContentManager manager;
    ContentBlockerHandler opener(&manager);
    apply(opener, "a");
    { ContentBlockerHandler popup(&manager); }
    check(manager.filters == Filters{a}, "closing a popup without rules keeps the opener's");
    {
      ContentBlockerHandler popup(&manager);
      apply(popup, "b");
      check(manager.filters == Filters{a, b}, "both views' rules are in force");
    }
    check(manager.filters == Filters{a}, "closing a popup removes only its own rules");
    {
      ContentBlockerHandler popup(&manager);
      const auto add_calls = manager.add_calls;
      apply(popup, "a");
      check(manager.add_calls == add_calls, "a shared filter is installed only once");
      check(manager.refs == 3, "both handlers retain their shared manager");
    }
    check(manager.refs == 2, "the popup releases its manager");
    check(manager.filters == Filters{a}, "closing a popup with the same rules keeps the opener's");
    {
      ContentBlockerHandler popup(&manager);
      request(popup, "b");
    }
    finishLoads();
    check(manager.filters == Filters{a}, "a popup closed while loading its rules leaves no trace");
    request(opener, "");
    check(manager.filters.empty(), "no use may be left behind by the closed popups");
  }

  {
    WebKitUserContentManager manager;
    auto opener = std::make_unique<ContentBlockerHandler>(&manager);
    ContentBlockerHandler popup(&manager);
    apply(*opener, "a");
    apply(popup, "a");
    apply(popup, "b");
    check(manager.filters == Filters{a, b}, "replacing the popup's rules keeps the opener's");
    apply(popup, "a");
    request(popup, "");
    check(manager.filters == Filters{a}, "clearing the popup's rules keeps the opener's");
    apply(popup, "a");
    opener.reset();
    check(manager.filters == Filters{a}, "closing the opener first keeps the popup's rules");
    request(popup, "");
    check(manager.filters.empty(), "the last view removes the rules");
  }

  {
    // Two loads of the same rules complete when they are requested again before the first ends.
    WebKitUserContentManager manager;
    ContentBlockerHandler handler(&manager);
    request(handler, "a");
    request(handler, "b");
    request(handler, "a");
    finishLoads();
    check(manager.filters == Filters{a}, "the latest request wins");
    apply(handler, "c");
    check(manager.filters == Filters{c}, "rules applied twice by one view are removed once");
  }

  {
    WebKitUserContentManager first;
    WebKitUserContentManager second;
    ContentBlockerHandler firstView(&first);
    ContentBlockerHandler secondView(&second);
    apply(firstView, "a");
    apply(secondView, "a");
    request(firstView, "");
    check(first.filters.empty() && second.filters == Filters{a},
          "views with separate managers do not hold each other's rules");
  }
  std::cout << "PASS" << std::endl;
  return 0;
}
