#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>
#include <wpe/headless/wpe-headless.h>

#include <chrono>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "../in_app_webview/custom_scheme_handler.h"

using flutter_inappwebview_plugin::CustomSchemeRequestRouter;
using flutter_inappwebview_plugin::PendingCustomSchemeRequest;

namespace {

constexpr char kScheme[] = "otzaria-scheme-test";

void Require(bool value, const std::string& message) {
  if (!value) throw std::runtime_error(message);
}

template <typename T>
struct Unref {
  void operator()(T* value) const {
    if (value != nullptr) g_object_unref(value);
  }
};

template <typename T>
using Object = std::unique_ptr<T, Unref<T>>;

void Until(const std::function<bool()>& complete, const std::string& description) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (!complete()) {
    Require(std::chrono::steady_clock::now() < deadline, "Timed out: " + description);
    for (int i = 0; i < 100 && g_main_context_pending(nullptr); ++i) {
      g_main_context_iteration(nullptr, FALSE);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

std::vector<uint8_t> Bytes(const std::string& value) {
  return {value.begin(), value.end()};
}

class Browser {
 public:
  Browser(WPEDisplay* display, WebKitWebContext* context, std::string owner,
          bool installRouter = true)
      : owner_(std::move(owner)) {
    try {
    Object<WebKitSettings> settings(webkit_settings_new());
    g_object_set(settings.get(), "allow-file-access-from-file-urls", FALSE,
                 "allow-universal-access-from-file-urls", FALSE, nullptr);
    gboolean fileAccess = TRUE;
    gboolean universalAccess = TRUE;
    g_object_get(settings.get(), "allow-file-access-from-file-urls", &fileAccess,
                 "allow-universal-access-from-file-urls", &universalAccess, nullptr);
    Require(!fileAccess && !universalAccess, "File access settings must remain disabled");
    Object<WebKitNetworkSession> session(webkit_network_session_new_ephemeral());
    view_.reset(WEBKIT_WEB_VIEW(g_object_new(
        WEBKIT_TYPE_WEB_VIEW, "display", display, "web-context", context,
        "network-session", session.get(), "settings", settings.get(), nullptr)));
    Require(view_ != nullptr, "WebView creation failed");
    Require(webkit_web_view_get_context(view_.get()) == context, "Shared context was not used");
    g_signal_connect(view_.get(), "load-failed",
                     G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent, const gchar*,
                                    GError* error, gpointer data) -> gboolean {
                       auto* self = static_cast<Browser*>(data);
                       self->load_errors.push_back(error ? error->message : "unknown load error");
                       return TRUE;
                     }), this);
    g_signal_connect(view_.get(), "web-process-terminated",
                     G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason,
                                    gpointer data) {
                       static_cast<Browser*>(data)->process_failed_ = true;
                     }), this);
    if (installRouter) {
      router_ = std::make_unique<CustomSchemeRequestRouter>(
          view_.get(), std::vector<std::string>{kScheme},
          [this](std::shared_ptr<PendingCustomSchemeRequest> request) {
            try {
              Handle(request);
            } catch (const std::exception& error) {
              callback_error_ = error.what();
              request->Fail(G_IO_ERROR_FAILED, callback_error_);
            }
          });
    }
    wpe_view_ = webkit_web_view_get_wpe_view(view_.get());
    Require(wpe_view_ != nullptr, "WebView did not create a WPE view");
    g_signal_connect(wpe_view_, "buffer-rendered",
                     G_CALLBACK(+[](WPEView* view, WPEBuffer* buffer, gpointer) {
                       wpe_view_buffer_released(view, buffer);
                     }), this);
    if (auto* top = wpe_view_get_toplevel(wpe_view_)) wpe_toplevel_resize(top, 360, 600);
    wpe_view_map(wpe_view_);
    wpe_view_focus_in(wpe_view_);
    } catch (...) {
      Shutdown();
      throw;
    }
  }

  ~Browser() { Shutdown(); }

  void Shutdown() {
    router_.reset();
    pending.clear();
    if (view_) {
      g_signal_handlers_disconnect_by_data(view_.get(), this);
      if (wpe_view_ != nullptr) g_signal_handlers_disconnect_by_data(wpe_view_, this);
      webkit_web_view_stop_loading(view_.get());
      view_.reset();
      wpe_view_ = nullptr;
    }
  }

  void Load(const std::string& path) {
    load_errors.clear();
    webkit_web_view_load_uri(view_.get(), Uri(path).c_str());
  }

  std::string Uri(const std::string& path) const {
    return std::string(kScheme) + "://" + owner_ + path;
  }

  void Healthy() const {
    Require(!process_failed_, "Web process terminated for " + owner_);
    Require(callback_error_.empty(), "Native callback failed: " + callback_error_);
  }

  bool HasTitle(const std::string& expected) const {
    Healthy();
    const char* title = webkit_web_view_get_title(view_.get());
    if (title && std::string(title).rfind("fail:", 0) == 0) {
      throw std::runtime_error(title);
    }
    return title && expected == title;
  }

  void CloseRouter() { router_.reset(); }
  int Count(const std::string& path) const {
    auto found = counts.find(path);
    return found == counts.end() ? 0 : found->second;
  }

  std::vector<std::shared_ptr<PendingCustomSchemeRequest>> pending;
  std::vector<std::string> load_errors;
  std::map<std::string, int> counts;
  int foreign_requests = 0;

 private:
  void Reply(std::shared_ptr<PendingCustomSchemeRequest> request,
             const std::vector<uint8_t>& bytes, const std::string& type,
             const std::string& csp = "default-src 'none'; script-src 'self'; connect-src 'self'; base-uri 'none'") {
    std::map<std::string, std::string> headers = {
        {"Content-Type", type}, {"Content-Security-Policy", csp},
        {"X-Test-Owner", owner_}, {"Cache-Control", "no-store"}};
    Require(request->Finish(bytes, "application/x-deliberately-wrong", headers),
            "Live response was not accepted");
  }

  void Handle(std::shared_ptr<PendingCustomSchemeRequest> request) {
    Require(webkit_uri_scheme_request_get_web_view(request->get()) == view_.get(),
            "Request routed to the wrong WebView");
    const char* raw = webkit_uri_scheme_request_get_uri(request->get());
    GError* error = nullptr;
    GUri* uri = g_uri_parse(raw, G_URI_FLAGS_NONE, &error);
    if (!uri) {
      std::string message = error ? error->message : "bad URI";
      g_clear_error(&error);
      request->Fail(G_IO_ERROR_INVALID_ARGUMENT, message);
      return;
    }
    const std::string host = g_uri_get_host(uri) ? g_uri_get_host(uri) : "";
    const std::string path = g_uri_get_path(uri) ? g_uri_get_path(uri) : "";
    g_uri_unref(uri);
    if (host != owner_) {
      ++foreign_requests;
      request->Fail(G_IO_ERROR_PERMISSION_DENIED, "Owner host mismatch");
      return;
    }
    ++counts[path];
    if (path == "/index.html") {
      Reply(request, Bytes("<!doctype html><meta charset=utf-8><script type=module src='./main.js'></script>"),
            "text/html; charset=utf-8");
    } else if (path == "/owner.js") {
      Reply(request, Bytes("export const owner = '" + owner_ + "';"), "application/javascript");
    } else if (path == "/main.js") {
      const std::string other = owner_ == "alpha" ? "beta" : "alpha";
      const std::string script =
          "import {owner} from './owner.js';\n"
          "const check=(value,message)=>{if(!value)throw Error(message)};\n"
          "try {\n"
          " const json=await fetch('./payload.json');\n"
          " check(json.status===200 && json.headers.get('x-test-owner')===owner,'JSON headers');\n"
          " check((await json.json()).owner===owner,'JSON owner');\n"
          " const bytes=Array.from(new Uint8Array(await (await fetch('./bytes.bin')).arrayBuffer()));\n"
          " check(JSON.stringify(bytes)==='[0,1,255]','binary bytes');\n"
          " const empty=await fetch('./empty');\n"
          " check(empty.status===200 && empty.headers.get('x-test-owner')===owner,'empty headers');\n"
          " check((await empty.arrayBuffer()).byteLength===0,'empty payload');\n"
          " let violation=false;\n"
          " document.addEventListener('securitypolicyviolation',event=>{\n"
          "  if(event.effectiveDirective==='connect-src' && event.blockedURI.startsWith('" +
          std::string(kScheme) + "://" + other + "/')) violation=true;\n"
          " });\n"
          " let blocked=false;\n"
          " try { await fetch('" + std::string(kScheme) + "://" + other + "/payload.json'); } catch (_) { blocked=true; }\n"
          " for(let i=0;i<100&&!violation;i++) await new Promise(resolve=>setTimeout(resolve,10));\n"
          " check(blocked && violation,'CSP connect witness');\n"
          " document.title='pass:'+owner+':module:json:binary:empty:csp-connect';\n"
          "} catch(error) { document.title='fail:'+error.message; }\n";
      Reply(request, Bytes(script), "application/javascript");
    } else if (path == "/payload.json") {
      Reply(request, Bytes("{\"owner\":\"" + owner_ + "\"}"), "application/json");
    } else if (path == "/bytes.bin") {
      Reply(request, {0, 1, 255}, "application/octet-stream");
    } else if (path == "/empty") {
      Reply(request, {}, "application/octet-stream");
    } else if (path == "/csp.html") {
      Reply(request, Bytes(
          "<!doctype html><script>document.addEventListener('securitypolicyviolation',event=>{"
          "if(event.effectiveDirective.startsWith('script-src')&&event.blockedURI.endsWith('/blocked.js'))"
          "document.title='pass:csp-script';});</script><script type=module src='./blocked.js'></script>"),
          "text/html", "default-src 'none'; script-src 'unsafe-inline'; connect-src 'none'");
    } else if (path == "/blocked.js") {
      Reply(request, Bytes("document.title='fail:CSP allowed blocked module';"), "application/javascript");
    } else if (path == "/slow.html") {
      Reply(request, Bytes("<!doctype html><script type=module src='./slow.js'></script>"), "text/html");
    } else if (path == "/slow.js") {
      pending.push_back(std::move(request));
    } else {
      request->Fail(G_IO_ERROR_NOT_FOUND, "Unknown test asset");
    }
  }

  const std::string owner_;
  Object<WebKitWebView> view_;
  WPEView* wpe_view_ = nullptr;
  std::unique_ptr<CustomSchemeRequestRouter> router_;
  bool process_failed_ = false;
  std::string callback_error_;
};

std::string Expected(const std::string& owner) {
  return "pass:" + owner + ":module:json:binary:empty:csp-connect";
}

void TwoOwners(WPEDisplay* display, WebKitWebContext* context) {
  Browser alpha(display, context, "alpha");
  Browser beta(display, context, "beta");
  alpha.Load("/index.html");
  beta.Load("/index.html");
  Until([&] { return alpha.HasTitle(Expected("alpha")) && beta.HasTitle(Expected("beta")); },
        "two isolated module/fetch pages");
  for (const auto* browser : {&alpha, &beta}) {
    Require(browser->foreign_requests == 0, "Cross-owner request reached native handler despite CSP");
    for (const auto& path : {"/index.html", "/main.js", "/owner.js", "/payload.json", "/bytes.bin", "/empty"}) {
      Require(browser->Count(path) == 1, std::string("Expected one actual request for ") + path);
    }
  }
}

void CspHeaders(WPEDisplay* display, WebKitWebContext* context) {
  Browser browser(display, context, "alpha");
  browser.Load("/csp.html");
  Until([&] { return browser.HasTitle("pass:csp-script"); }, "CSP script-src violation witness");
  Require(browser.Count("/blocked.js") == 0, "CSP did not block the external module before native dispatch");
}

void Disposal(WPEDisplay* display, WebKitWebContext* context) {
  Browser beta(display, context, "beta");
  {
    Browser alpha(display, context, "alpha");
    alpha.Load("/slow.html");
    beta.Load("/index.html");
    Until([&] { alpha.Healthy(); return alpha.pending.size() == 1 && beta.HasTitle(Expected("beta")); },
          "pending owner and independent active owner");
    auto late = alpha.pending.front();
    alpha.CloseRouter();
    Require(late->get() == nullptr, "Disposal did not complete the pending native request");
    Require(!late->Finish(Bytes("document.title='fail:late';"), "application/javascript", std::nullopt),
            "Late response was accepted after owner disposal");
    beta.Load("/index.html?second");
    Until([&] { return beta.Count("/empty") == 2 && beta.HasTitle(Expected("beta")); },
          "other owner after disposal");
  }
  const int betaCount = beta.Count("/index.html");
  {
    Browser unowned(display, context, "alpha", false);
    unowned.Load("/index.html");
    Until([&] { unowned.Healthy(); return !unowned.load_errors.empty(); }, "request without a registered owner");
  }
  Require(beta.Count("/index.html") == betaCount, "Unowned request reached a different owner");
  Browser replacement(display, context, "alpha");
  replacement.Load("/index.html");
  Until([&] { return replacement.HasTitle(Expected("alpha")); }, "new owner on the retained context");
}

}  // namespace

int main(int argc, char** argv) {
  try {
    Require(argc == 2, "Select one case");
    Require(webkit_get_major_version() == 2 && webkit_get_minor_version() == 48 &&
                webkit_get_micro_version() == 7, "Expected the pinned WPE WebKit2.48.7 runtime");
    Object<WPEDisplay> display(wpe_display_headless_new());
    GError* error = nullptr;
    Require(display && wpe_display_connect(display.get(), &error),
            error ? error->message : "Headless display connection failed");
    g_clear_error(&error);
    Object<WebKitWebContext> context(webkit_web_context_new());
    Require(context != nullptr, "Web context creation failed");
    const std::string name = argv[1];
    if (name == "two-owners") TwoOwners(display.get(), context.get());
    else if (name == "csp-headers") CspHeaders(display.get(), context.get());
    else if (name == "disposal") Disposal(display.get(), context.get());
    else throw std::runtime_error("Unknown case: " + name);
    std::cout << "PASS " << name << "\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    return 1;
  }
}
