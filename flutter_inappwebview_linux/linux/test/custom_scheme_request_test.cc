// Production routing and Dart callback methods, with only external APIs doubled.
// The separate WPE test proves browser module/fetch/CSP behavior on Linux.
#include "custom_scheme_api_stubs.h"
#ifndef CUSTOM_SCHEME_HANDLER_HEADER
#define CUSTOM_SCHEME_HANDLER_HEADER "../in_app_webview/custom_scheme_handler.h"
#endif
#include CUSTOM_SCHEME_HANDLER_HEADER

#include <iostream>
#include <stdexcept>

namespace flutter_inappwebview_plugin {
struct CustomSchemeResponse {
  std::vector<uint8_t> data;
  std::string contentType = "text/plain";
  std::string contentEncoding = "utf-8";
  std::optional<std::map<std::string, std::string>> headers;
};
struct WebResourceRequest {
  WebResourceRequest(std::optional<std::string> value, std::optional<std::string>,
                     std::optional<std::map<std::string, std::string>>, bool) : url(std::move(value)) {}
  std::optional<std::string> url;
};
struct WebViewChannelDelegate {
  struct LoadResourceWithCustomSchemeCallback {
    std::function<bool(const std::shared_ptr<CustomSchemeResponse>&)> nonNullSuccess;
    std::function<bool()> nullSuccess;
    std::function<void(const std::string&, const std::string&)> error;
  };
  std::vector<std::unique_ptr<LoadResourceWithCustomSchemeCallback>> callbacks;
  std::vector<std::string> urls;
  std::function<void()> during_invoke;
  void onLoadResourceWithCustomScheme(std::shared_ptr<WebResourceRequest> request,
                                      std::unique_ptr<LoadResourceWithCustomSchemeCallback> callback) {
    urls.push_back(request->url.value()); callbacks.push_back(std::move(callback));
    if (during_invoke) { auto invoke = std::move(during_invoke); invoke(); }
  }
};
struct Settings { std::vector<std::string> resourceCustomSchemes = {"plugin-asset"}; };
class InAppWebView {
 public:
  InAppWebView(WebKitWebView* view, Settings* settings, WebViewChannelDelegate* channel)
      : webview_(view), settings_(settings), channel_delegate_(channel) {}
  void RegisterCustomSchemes();
  void OnCustomSchemeRequest(std::shared_ptr<PendingCustomSchemeRequest> pending);
  static void OnCustomSchemeRequest(WebKitURISchemeRequest* request, gpointer user_data);
  void Close() { custom_scheme_router_.reset(); channel_delegate_ = nullptr; }
  WebKitWebView* webview_;
  Settings* settings_;
  WebViewChannelDelegate* channel_delegate_;
  std::unique_ptr<CustomSchemeRequestRouter> custom_scheme_router_;
};
void errorLog(const std::string&) {}
#include "custom_scheme_methods_under_test.inc"

void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
std::shared_ptr<CustomSchemeResponse> response(const std::string& value = "body") {
  auto result = std::make_shared<CustomSchemeResponse>();
  result->data.assign(value.begin(), value.end());
  result->headers = std::map<std::string, std::string>{{"Content-Security-Policy", "default-src 'none'; script-src 'self'"},
                     {"X-Owner", value}, {"Content-Type", "text/javascript; charset=utf-8"}};
  return result;
}
struct Fixture {
  WebKitWebContext context;
  WebKitWebView a{&context}, b{&context};
  Settings settings_a, settings_b;
  WebViewChannelDelegate channel_a, channel_b;
  InAppWebView owner_a{&a, &settings_a, &channel_a}, owner_b{&b, &settings_b, &channel_b};
  void RegisterBoth() { owner_a.RegisterCustomSchemes(); owner_b.RegisterCustomSchemes(); }
};
void routing(bool last) {
  Fixture f; f.RegisterBoth();
  WebKitURISchemeRequest a(&f.a, "plugin-asset://a/main.js"), b(&f.b, "plugin-asset://b/main.js");
  dispatch(f.context, a, last); dispatch(f.context, b, last);
  require(f.channel_a.urls == std::vector<std::string>{a.uri} &&
          f.channel_b.urls == std::vector<std::string>{b.uri}, "request must reach its own WebView");
  f.channel_a.callbacks.at(0)->nonNullSuccess(response("A"));
  f.channel_b.callbacks.at(0)->nonNullSuccess(response("B"));
  require(a.result == std::vector<uint8_t>{'A'} && b.result == std::vector<uint8_t>{'B'}, "owners must return independent data");
  require(a.completions == 1 && b.completions == 1 && a.refs == 1 && b.refs == 1, "each owner must release one request reference");
}
void headers() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/main.js");
  dispatch(f.context, request); f.channel_a.callbacks.at(0)->nonNullSuccess(response());
  require(request.response_headers.count("content-security-policy") == 1 &&
          request.response_headers.at("content-security-policy") == "default-src 'none'; script-src 'self'", "response CSP header must survive native delivery");
  require(request.content_type == "text/javascript; charset=utf-8", "explicit Content-Type must be preserved");
  require(request.completions == 1 && request.refs == 1, "response must complete once");
}
void charset_fallback() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/text.txt");
  auto value = response();
  value->headers = std::nullopt;
  value->contentType = "text/plain";
  value->contentEncoding = "windows-1255";
  value->data = {0xf9, 0xec, 0xe5, 0xed};
  dispatch(f.context, request); f.channel_a.callbacks.at(0)->nonNullSuccess(value);
  require(request.content_type == "text/plain; charset=windows-1255",
          "fallback Content-Type must carry the requested character encoding");
  require(request.result == value->data && request.completions == 1 && request.refs == 1,
          "charset fallback must preserve bytes and finish once");
  require(!request.response_headers.count("content-encoding"),
          "a character encoding must not become an HTTP content coding");
}
void charset_precedence() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  auto value = response();
  value->headers = std::nullopt;
  value->contentType = "text/plain; Charset=iso-8859-8";
  value->contentEncoding = "windows-1255";
  WebKitURISchemeRequest mime(&f.a, "plugin-asset://a/mime.txt");
  dispatch(f.context, mime); f.channel_a.callbacks.at(0)->nonNullSuccess(value);
  require(mime.content_type == value->contentType,
          "an existing MIME charset must override the fallback encoding");
  value = response();
  value->contentType = "text/plain";
  value->contentEncoding = "windows-1255";
  value->headers = std::map<std::string, std::string>{{"cOnTeNt-TyPe", "text/javascript; charset=iso-8859-8"}};
  WebKitURISchemeRequest header(&f.a, "plugin-asset://a/header.js");
  dispatch(f.context, header); f.channel_a.callbacks.at(1)->nonNullSuccess(value);
  require(header.content_type == "text/javascript; charset=iso-8859-8",
          "an explicit Content-Type header must override fallback type and charset");
}
void empty() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/empty.txt");
  dispatch(f.context, request); f.channel_a.callbacks.at(0)->nonNullSuccess(response(""));
  require(request.completions == 1 && request.error == -1 && request.result.empty(), "empty bytes are a successful response");
  require(request.refs == 1, "empty response must release request reference");
}
void null_response() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/missing.txt");
  dispatch(f.context, request); f.channel_a.callbacks.at(0)->nullSuccess();
  require(request.completions == 1 && request.error == G_IO_ERROR_NOT_FOUND && request.refs == 1, "null must remain a missing resource");
}
void dart_error() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/error.txt");
  dispatch(f.context, request); f.channel_a.callbacks.at(0)->error("denied", "outside owner");
  require(request.completions == 1 && request.error == G_IO_ERROR_FAILED && request.refs == 1, "Dart error must release request once");
}
void disposal() {
  Fixture f; f.RegisterBoth();
  WebKitURISchemeRequest a(&f.a, "plugin-asset://a/slow"), b(&f.b, "plugin-asset://b/main.js");
  dispatch(f.context, a); dispatch(f.context, b);
  f.owner_a.Close();
  require(a.completions == 1 && a.error == G_IO_ERROR_CANCELLED && a.refs == 1, "disposal must cancel its outstanding request");
  require(b.completions == 0 && b.refs == 2, "disposal must not cancel another WebView");
  f.channel_a.callbacks.at(0)->nonNullSuccess(response());
  f.channel_a.callbacks.at(0)->error("late", "late response");
  f.channel_b.callbacks.at(0)->nonNullSuccess(response("B"));
  require(a.completions == 1 && a.refs == 1 && b.completions == 1 && b.refs == 1, "late replies must not finish or release twice");
}
void absent_owner() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.b, "plugin-asset://a/main.js");
  dispatch(f.context, request);
  require(f.channel_a.callbacks.empty() && request.completions == 1 && request.error == G_IO_ERROR_NOT_SUPPORTED,
          "a context registration must not grant another view a handler");
}
void unregistered_scheme() {
  Fixture f; f.settings_b.resourceCustomSchemes = {"second-asset"}; f.RegisterBoth();
  WebKitURISchemeRequest request(&f.b, "plugin-asset://b/main.js");
  dispatch(f.context, request);
  require(f.channel_a.callbacks.empty() && f.channel_b.callbacks.empty() && request.error == G_IO_ERROR_NOT_SUPPORTED,
          "owner must opt into the actual requested scheme");
}
void reentrant_invoke() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  f.channel_a.during_invoke = [&] { f.owner_a.Close(); };
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/main.js");
  dispatch(f.context, request);
  f.channel_a.callbacks.at(0)->nonNullSuccess(response());
  require(request.completions == 1 && request.error == G_IO_ERROR_CANCELLED && request.refs == 1,
          "reentrant owner disposal must cancel once before a late reply");
}
void reentrant_finish() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest request(&f.a, "plugin-asset://a/main.js");
  request.during_finish = [&] { f.owner_a.Close(); };
  dispatch(f.context, request); f.channel_a.callbacks.at(0)->nonNullSuccess(response());
  require(request.completions == 1 && request.error == -1 && request.refs == 1,
          "completion must be committed before native reentrancy");
}
void reentrant_two_pending() {
  Fixture f; f.owner_a.RegisterCustomSchemes();
  WebKitURISchemeRequest first(&f.a, "plugin-asset://a/first"), second(&f.a, "plugin-asset://a/second");
  dispatch(f.context, first); dispatch(f.context, second);
  first.during_finish = [&] { f.channel_a.callbacks.at(1)->nonNullSuccess(response("must not be delivered")); };
  f.owner_a.Close();
  require(first.error == G_IO_ERROR_CANCELLED && second.error == G_IO_ERROR_CANCELLED && second.result.empty(),
          "closed owner must reject reentrant content for every pending request");
  f.channel_a.callbacks.at(0)->nonNullSuccess(response());
  f.channel_a.callbacks.at(1)->nullSuccess();
  require(first.completions == 1 && second.completions == 1 && first.refs == 1 && second.refs == 1,
          "closing multiple pending requests must finish and release each once");
}
void schemes() {
  Fixture f;
  f.settings_a.resourceCustomSchemes = {"", "1bad", "bad/scheme", "HTTP", "file", "ws", "Plugin-Asset", "plugin-asset"};
  f.owner_a.RegisterCustomSchemes();
  require(f.context.registrations.size() == 1 && f.context.registrations.at("plugin-asset").size() == 1,
          "only valid non-built-in schemes may register once");
}
}  // namespace flutter_inappwebview_plugin

int main(int argc, char** argv) {
  using namespace flutter_inappwebview_plugin;
  const std::map<std::string, std::function<void()>> cases = {
      {"routing-first", [] { routing(false); }}, {"routing-last", [] { routing(true); }},
      {"headers", headers}, {"charset-fallback", charset_fallback},
      {"charset-precedence", charset_precedence}, {"empty", empty}, {"null-response", null_response},
      {"dart-error", dart_error}, {"disposal", disposal}, {"absent-owner", absent_owner},
      {"unregistered-scheme", unregistered_scheme}, {"reentrant-invoke", reentrant_invoke},
      {"reentrant-finish", reentrant_finish}, {"reentrant-two-pending", reentrant_two_pending},
      {"scheme-validation", schemes}};
  if (argc != 2 || !cases.count(argv[1])) return 2;
  try {
    cases.at(argv[1])();
    std::cout << "PASS " << argv[1] << std::endl;
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "FAIL " << argv[1] << ": " << error.what() << std::endl;
    return 1;
  }
}
