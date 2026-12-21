#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_MAIN_FRAME_NAVIGATION_TRACKER_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_MAIN_FRAME_NAVIGATION_TRACKER_H_

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace flutter_inappwebview_plugin {

// WebResourceRequested has no frame id. Use the browser's fetch destination
// when present, and otherwise exclude known subframe navigations. Ambiguous
// document requests remain unknown rather than borrowing a newer navigation's
// identity. All access is on the WebView2 UI thread.
class MainFrameNavigationTracker {
 public:
  void onNavigationStarting(uint64_t id, const std::string& uri) {
    auto& navigation = navigations_[id];
    navigation.uri = normalize(uri);
    navigation.documentRequestSeen = false;
    navigation.cancelledByPolicy = false;
  }

  void onFrameNavigationStarting(uint64_t id, const std::string& uri) {
    frameNavigations_[id] = normalize(uri);
  }

  void onFrameNavigationCompleted(uint64_t id) {
    frameNavigations_.erase(id);
  }

  // CDP already supplies frame identity. Correlate by URI among ALL active
  // navigations, never by the most recently started navigation.
  std::optional<uint64_t> navigationIdForMainFrameRequest(const std::string& uri) const {
    const auto normalized = normalize(uri);
    std::optional<uint64_t> match;
    for (const auto& entry : navigations_) {
      if (entry.second.uri != normalized) continue;
      if (match) return std::nullopt;
      match = entry.first;
    }
    return match;
  }

  std::optional<uint64_t> matchDocumentRequest(const std::string& uri,
      const std::string& destination = "", std::optional<bool>* isMainFrame = nullptr) {
    if (isMainFrame) *isMainFrame = destination == "document";
    if (!destination.empty() && destination != "document") return std::nullopt;
    const auto normalized = normalize(uri);
    const auto id = navigationIdForMainFrameRequest(uri);
    if (!id) {
      if (isMainFrame) *isMainFrame = destination == "document"
          ? std::optional<bool>{true} : std::nullopt;
      return std::nullopt;
    }
    if (destination.empty()) {
      for (const auto& frame : frameNavigations_) {
        if (frame.second == normalized) {
          if (isMainFrame) *isMainFrame = std::nullopt;
          return std::nullopt;
        }
      }
    }
    auto& navigation = navigations_.at(*id);
    if (navigation.documentRequestSeen && destination.empty()) return std::nullopt;
    navigation.documentRequestSeen = true;
    if (isMainFrame) *isMainFrame = true;
    return id;
  }

  // Only used to observe whether there is a single active navigation.
  std::optional<uint64_t> pendingNavigationId() const {
    if (navigations_.size() != 1) return std::nullopt;
    return navigations_.begin()->first;
  }

  void markCancelledByPolicy(uint64_t id) {
    const auto navigation = navigations_.find(id);
    // A reply from Dart can arrive after completion. Never resurrect it.
    if (navigation != navigations_.end()) navigation->second.cancelledByPolicy = true;
  }

  void unmarkCancelledByPolicy(uint64_t id) {
    const auto navigation = navigations_.find(id);
    if (navigation != navigations_.end()) navigation->second.cancelledByPolicy = false;
  }

  bool isCancelledByPolicy(uint64_t id) const {
    const auto navigation = navigations_.find(id);
    return navigation != navigations_.end() && navigation->second.cancelledByPolicy;
  }

  bool onNavigationCompleted(uint64_t id) {
    const bool cancelled = isCancelledByPolicy(id);
    navigations_.erase(id);
    return cancelled;
  }

  void clear() {
    navigations_.clear();
    frameNavigations_.clear();
  }

  // The request uri carries no fragment, NavigationStarting does. Chromium
  // also reports an empty path as "/" in the request. Scheme and host compare
  // case-insensitively.
  static std::string normalize(const std::string& uri) {
    std::string result = uri.substr(0, uri.find('#'));
    const auto schemeEnd = result.find("://");
    if (schemeEnd == std::string::npos) return result;
    const auto hostStart = schemeEnd + 3;
    auto hostEnd = result.find_first_of("/?", hostStart);
    if (hostEnd == std::string::npos) {
      result += '/';
      hostEnd = result.size() - 1;
    }
    else if (result[hostEnd] == '?') {
      result.insert(hostEnd, "/");
    }
    std::transform(result.begin(), result.begin() + hostEnd, result.begin(),
      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
  }

 private:
  struct Pending {
    std::string uri;
    bool documentRequestSeen = false;
    bool cancelledByPolicy = false;
  };
  std::map<uint64_t, Pending> navigations_;
  std::map<uint64_t, std::string> frameNavigations_;
};

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_MAIN_FRAME_NAVIGATION_TRACKER_H_
