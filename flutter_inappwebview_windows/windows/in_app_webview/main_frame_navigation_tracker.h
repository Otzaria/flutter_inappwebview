#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_MAIN_FRAME_NAVIGATION_TRACKER_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_MAIN_FRAME_NAVIGATION_TRACKER_H_

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <set>
#include <string>

namespace flutter_inappwebview_plugin {

// Ties WebResourceRequested and the CDP Fetch gate to the main-frame
// navigation that WebView2 is running, so that:
//  - only the top-level document request of that navigation is reported to
//    Dart as isForMainFrame=true (WebResourceRequested has no frame info;
//    iframes, fetch/XHR and sub-resources are reported as false);
//  - a navigation that the app cancelled on purpose (the interceptor answered
//    the main-frame document with 204 No Content, or shouldOverrideUrlLoading
//    cancelled the main-frame document) is recognised in NavigationCompleted by
//    its NavigationId and is not reported to Dart as a load failure.
//
// NavigationStarting is raised for the main frame only (iframes raise
// FrameNavigationStarting), before the document request is sent, and again with
// the same NavigationId for every server redirect. All calls happen on the
// WebView2 UI thread.
class MainFrameNavigationTracker {
 public:
  // NavigationStarting: a new main-frame navigation, or a redirect step of the
  // current one (same id, new uri).
  void onNavigationStarting(uint64_t navigationId, const std::string& uri) {
    pending_ = Pending{navigationId, normalize(uri), false};
  }

  // WebResourceRequested with COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT.
  // Returns the NavigationId when this is the top-level document request of the
  // pending navigation step (the first document request for its uri), and
  // nullopt for iframe documents and anything else.
  std::optional<uint64_t> matchDocumentRequest(const std::string& uri) {
    if (!pending_ || pending_->documentRequestSeen ||
        normalize(uri) != pending_->uri) {
      return std::nullopt;
    }
    pending_->documentRequestSeen = true;
    return pending_->navigationId;
  }

  // The id of the main-frame navigation in progress, if any.
  std::optional<uint64_t> pendingNavigationId() const {
    if (!pending_) return std::nullopt;
    return pending_->navigationId;
  }

  // The app cancelled this navigation on purpose.
  void markCancelledByPolicy(uint64_t navigationId) {
    cancelledByPolicy_.insert(navigationId);
  }

  bool isCancelledByPolicy(uint64_t navigationId) const {
    return cancelledByPolicy_.count(navigationId) > 0;
  }

  // NavigationCompleted. Returns true when this completion is the result of a
  // cancel by the app (so it must not be reported as a load failure). Consumes
  // the mark: a later navigation never inherits it.
  bool onNavigationCompleted(uint64_t navigationId) {
    if (pending_ && pending_->navigationId == navigationId) {
      pending_.reset();
    }
    return cancelledByPolicy_.erase(navigationId) > 0;
  }

  void clear() {
    pending_.reset();
    cancelledByPolicy_.clear();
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
    uint64_t navigationId;
    std::string uri;
    bool documentRequestSeen;
  };
  std::optional<Pending> pending_;
  std::set<uint64_t> cancelledByPolicy_;
};

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_MAIN_FRAME_NAVIGATION_TRACKER_H_
