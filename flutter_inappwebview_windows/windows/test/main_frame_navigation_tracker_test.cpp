// Run (as in .github/workflows/windows-navigation-cancel.yaml):
//   g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined
//     flutter_inappwebview_windows/windows/test/main_frame_navigation_tracker_test.cpp -o /tmp/t
//   /tmp/t
#include <cassert>
#include <cstdio>
#include <optional>
#include <string>

#include "../in_app_webview/main_frame_navigation_tracker.h"

using flutter_inappwebview_plugin::MainFrameNavigationTracker;

static void normalizes_uris() {
  assert(MainFrameNavigationTracker::normalize("https://github.com") == "https://github.com/");
  assert(MainFrameNavigationTracker::normalize("https://GitHub.com/A#x") == "https://github.com/A");
  assert(MainFrameNavigationTracker::normalize("HTTPS://github.com?q=1") == "https://github.com/?q=1");
  assert(MainFrameNavigationTracker::normalize("file:///C:/p/index.html#top") == "file:///C:/p/index.html");
  assert(MainFrameNavigationTracker::normalize("about:blank") == "about:blank");
}

// A link in the plugin page to a blocked site: the document request is the
// main frame; the interceptor answers 204; the completion is not a failure.
static void direct_navigation_cancelled_by_policy() {
  MainFrameNavigationTracker t;
  t.onNavigationStarting(5, "https://github.com/Otzaria/otzaria#readme");
  auto id = t.matchDocumentRequest("https://github.com/Otzaria/otzaria");
  assert(id == std::optional<uint64_t>(5));
  t.markCancelledByPolicy(*id);
  assert(t.onNavigationCompleted(5));
  // The mark is consumed.
  assert(!t.onNavigationCompleted(5));
  assert(!t.pendingNavigationId());
}

// Allowed site redirects to a blocked one: NavigationStarting is raised again
// with the same id, and the redirected document request is the main frame.
static void redirect_to_blocked_site() {
  MainFrameNavigationTracker t;
  t.onNavigationStarting(7, "https://allowed.example/go");
  assert(t.matchDocumentRequest("https://allowed.example/go") == std::optional<uint64_t>(7));
  t.onNavigationStarting(7, "https://blocked.example/");
  assert(t.matchDocumentRequest("https://blocked.example/") == std::optional<uint64_t>(7));
  t.markCancelledByPolicy(7);
  assert(t.onNavigationCompleted(7));
}

// iframe documents, fetch/XHR of HTML and sub-resources are never the main
// frame, even with the same uri after the main document request was matched.
static void iframe_and_fetch_are_not_main_frame() {
  MainFrameNavigationTracker t;
  // No navigation in progress: an iframe document of the loaded page.
  assert(!t.matchDocumentRequest("https://www.youtube.com/embed/x"));
  t.onNavigationStarting(9, "file:///C:/plugin/index.html");
  assert(t.matchDocumentRequest("file:///C:/plugin/index.html") == std::optional<uint64_t>(9));
  // Second document request (an iframe with the same uri) is not the main frame.
  assert(!t.matchDocumentRequest("file:///C:/plugin/index.html"));
  // A different uri while the navigation is pending (iframe in the new page).
  assert(!t.matchDocumentRequest("https://blocked.example/"));
  // Plugin page loaded normally: the completion is not swallowed.
  assert(!t.onNavigationCompleted(9));
}

// Two blocked navigations close together: each completion is matched by its
// own id; neither consumes the other's mark.
static void two_nearby_cancels() {
  MainFrameNavigationTracker t;
  t.onNavigationStarting(11, "https://a.example/");
  assert(t.matchDocumentRequest("https://a.example/") == std::optional<uint64_t>(11));
  t.markCancelledByPolicy(11);
  t.onNavigationStarting(12, "https://b.example/");
  assert(t.matchDocumentRequest("https://b.example/") == std::optional<uint64_t>(12));
  t.markCancelledByPolicy(12);
  assert(t.onNavigationCompleted(12));
  assert(t.onNavigationCompleted(11));
}

// A real load failure (e.g. reload of the entry point) while another block is
// still pending is reported: the mark belongs to another NavigationId.
static void real_failure_while_block_pending() {
  MainFrameNavigationTracker t;
  t.onNavigationStarting(20, "https://blocked.example/");
  assert(t.matchDocumentRequest("https://blocked.example/") == std::optional<uint64_t>(20));
  t.markCancelledByPolicy(20);
  t.onNavigationStarting(21, "file:///C:/plugin/index.html");
  assert(t.matchDocumentRequest("file:///C:/plugin/index.html") == std::optional<uint64_t>(21));
  assert(!t.onNavigationCompleted(21));  // reported to Dart
  assert(t.onNavigationCompleted(20));   // the cancel, not reported
  assert(!t.isCancelledByPolicy(20));
}

// A new WebView (dispose/recreate) never inherits marks.
static void clear_drops_marks() {
  MainFrameNavigationTracker t;
  t.onNavigationStarting(30, "https://blocked.example/");
  t.markCancelledByPolicy(30);
  t.clear();
  assert(!t.pendingNavigationId());
  assert(!t.onNavigationCompleted(30));
}

static void late_policy_replies_do_not_resurrect_completed_navigations() {
  MainFrameNavigationTracker t;
  for (uint64_t id = 1; id <= 10000; ++id) {
    t.onNavigationStarting(id, "https://example.com/");
    assert(!t.onNavigationCompleted(id));
    t.markCancelledByPolicy(id);
    assert(!t.isCancelledByPolicy(id));
    assert(!t.pendingNavigationId());
  }
}

static void overlapping_requests_keep_their_own_identity() {
  MainFrameNavigationTracker t;
  t.onNavigationStarting(1, "https://a.example/");
  t.onNavigationStarting(2, "https://b.example/");
  assert(t.navigationIdForMainFrameRequest("https://a.example/") == 1);
  assert(t.matchDocumentRequest("https://a.example/") == 1);
  assert(t.matchDocumentRequest("https://b.example/") == 2);
  t.markCancelledByPolicy(1);
  t.unmarkCancelledByPolicy(1);  // Fetch.failRequest failed.
  assert(!t.onNavigationCompleted(1));
  assert(t.navigationIdForMainFrameRequest("https://b.example/") == 2);
  t.onNavigationStarting(3, "https://b.example/");
  assert(!t.navigationIdForMainFrameRequest("https://b.example/"));
  std::optional<bool> main;
  assert(!t.matchDocumentRequest("https://b.example/", "document", &main));
  assert(main == true);  // Known frame, ambiguous navigation identity.
  t.onNavigationCompleted(2);
  assert(t.navigationIdForMainFrameRequest("https://b.example/") == 3);
  t.markCancelledByPolicy(3);
  t.onNavigationStarting(3, "https://redirect.example/");
  assert(!t.isCancelledByPolicy(3));
  t.onNavigationCompleted(3);
  t.unmarkCancelledByPolicy(3);
  assert(!t.pendingNavigationId());
}

static void iframe_cannot_consume_the_main_document_match() {
  MainFrameNavigationTracker t;
  std::optional<bool> main;
  t.onNavigationStarting(1, "https://example.com/");
  t.onFrameNavigationStarting(2, "https://example.com/");
  assert(!t.matchDocumentRequest("https://example.com/", "iframe", &main));
  assert(main == false);
  assert(!t.matchDocumentRequest("https://example.com/", "", &main));
  assert(!main.has_value());  // Same URL, no frame information: unknown.
  assert(t.matchDocumentRequest("https://example.com/", "document", &main) == 1);
  assert(main == true);
  t.onFrameNavigationCompleted(2);
  t.onNavigationCompleted(1);
  t.onNavigationStarting(3, "file:///C:/index.html");
  t.onFrameNavigationStarting(4, "file:///C:/index.html");
  assert(!t.matchDocumentRequest("file:///C:/index.html", "", &main));
  assert(!main.has_value());
  t.onFrameNavigationCompleted(4);
  assert(t.matchDocumentRequest("file:///C:/index.html", "", &main) == 3);
}

int main() {
  normalizes_uris();
  direct_navigation_cancelled_by_policy();
  redirect_to_blocked_site();
  iframe_and_fetch_are_not_main_frame();
  two_nearby_cancels();
  real_failure_while_block_pending();
  clear_drops_marks();
  late_policy_replies_do_not_resurrect_completed_navigations();
  overlapping_requests_keep_their_own_identity();
  iframe_cannot_consume_the_main_document_match();
  std::puts("main_frame_navigation_tracker_test: OK");
  return 0;
}
