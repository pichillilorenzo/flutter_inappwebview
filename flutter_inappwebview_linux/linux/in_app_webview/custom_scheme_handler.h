#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_CUSTOM_SCHEME_HANDLER_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_CUSTOM_SCHEME_HANDLER_H_

#include <wpe/webkit.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace flutter_inappwebview_plugin {

// Each asynchronous request keeps one native reference and accepts one reply.
class PendingCustomSchemeRequest {
 public:
  PendingCustomSchemeRequest(WebKitURISchemeRequest* request,
                             std::function<void()> onComplete,
                             std::function<bool()> ownerActive)
      : request_(WEBKIT_URI_SCHEME_REQUEST(g_object_ref(request))),
        on_complete_(std::move(onComplete)), owner_active_(std::move(ownerActive)) {}

  ~PendingCustomSchemeRequest() { Cancel(); }
  PendingCustomSchemeRequest(const PendingCustomSchemeRequest&) = delete;
  PendingCustomSchemeRequest& operator=(const PendingCustomSchemeRequest&) = delete;

  WebKitURISchemeRequest* get() const { return request_; }

  bool Finish(const std::vector<uint8_t>& data, const std::string& contentType,
              const std::optional<std::map<std::string, std::string>>& headers,
              const std::string& contentEncoding = {}) {
    if (!owner_active_()) {
      return Fail(G_IO_ERROR_CANCELLED, "Custom scheme owner was disposed");
    }
    return Complete([&](WebKitURISchemeRequest* request) {
      GBytes* bytes = g_bytes_new(data.data(), data.size());
      GInputStream* stream = g_memory_input_stream_new_from_bytes(bytes);
      g_bytes_unref(bytes);
      WebKitURISchemeResponse* response =
          webkit_uri_scheme_response_new(stream, data.size());
      g_object_unref(stream);

      SoupMessageHeaders* nativeHeaders =
          soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
      if (headers.has_value()) {
        for (const auto& header : headers.value()) {
          soup_message_headers_append(nativeHeaders, header.first.c_str(),
                                      header.second.c_str());
        }
      }
      if (soup_message_headers_get_one(nativeHeaders, "Content-Type") == nullptr) {
        soup_message_headers_append(nativeHeaders, "Content-Type", contentType.c_str());
        if (!contentEncoding.empty()) {
          GHashTable* parameters = nullptr;
          const char* parsed = soup_message_headers_get_content_type(nativeHeaders, &parameters);
          if (parsed != nullptr) {
            // Soup parses and quotes MIME parameters; do not append unescaped
            // charset data or replace an existing charset from contentType.
            const std::string mimeType(parsed);
            if (parameters == nullptr) {
              parameters = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
            }
            if (!g_hash_table_contains(parameters, "charset")) {
              g_hash_table_insert(parameters, g_strdup("charset"), g_strdup(contentEncoding.c_str()));
              soup_message_headers_set_content_type(nativeHeaders, mimeType.c_str(), parameters);
            }
          }
          if (parameters != nullptr) g_hash_table_unref(parameters);
        }
      }
      webkit_uri_scheme_response_set_content_type(
          response, soup_message_headers_get_one(nativeHeaders, "Content-Type"));
      // WebKit takes ownership of the response headers.
      webkit_uri_scheme_response_set_http_headers(response, nativeHeaders);
      webkit_uri_scheme_request_finish_with_response(request, response);
      g_object_unref(response);
    });
  }

  bool Fail(GIOErrorEnum code, const std::string& message) {
    return Complete([&](WebKitURISchemeRequest* request) {
      g_autoptr(GError) error = g_error_new_literal(G_IO_ERROR, code, message.c_str());
      webkit_uri_scheme_request_finish_error(request, error);
    });
  }

  void Cancel() { Fail(G_IO_ERROR_CANCELLED, "Custom scheme owner was disposed"); }

 private:
  template <typename Completion>
  bool Complete(Completion completion) {
    WebKitURISchemeRequest* request = std::exchange(request_, nullptr);
    if (request == nullptr) {
      return false;
    }
    auto onComplete = std::move(on_complete_);
    completion(request);
    g_object_unref(request);
    if (onComplete) {
      onComplete();
    }
    return true;
  }

  WebKitURISchemeRequest* request_;
  std::function<void()> on_complete_;
  std::function<bool()> owner_active_;
};

// Context registration is shared; request ownership belongs to its WebView.
class CustomSchemeRequestRouter {
 public:
  using Handler = std::function<void(std::shared_ptr<PendingCustomSchemeRequest>)>;

  CustomSchemeRequestRouter(WebKitWebView* view,
                           const std::vector<std::string>& schemes, Handler handler)
      : state_(std::make_shared<State>()) {
    state_->handler = std::move(handler);
    for (const auto& scheme : schemes) {
      auto normalized = NormalizeScheme(scheme);
      if (!normalized.empty() && !BuiltInSchemes().count(normalized)) {
        state_->schemes.insert(std::move(normalized));
      }
    }
    if (view == nullptr || state_->schemes.empty()) {
      return;
    }
    WebKitWebContext* context = webkit_web_view_get_context(view);
    if (context == nullptr) {
      return;
    }
    g_object_set_data_full(G_OBJECT(view), kOwnerKey,
                          new std::weak_ptr<State>(state_), [](gpointer value) {
                            delete static_cast<std::weak_ptr<State>*>(value);
                          });
    auto* registered = static_cast<std::set<std::string>*>(
        g_object_get_data(G_OBJECT(context), kRegisteredKey));
    if (registered == nullptr) {
      registered = new std::set<std::string>();
      g_object_set_data_full(G_OBJECT(context), kRegisteredKey, registered,
                            [](gpointer value) {
                              delete static_cast<std::set<std::string>*>(value);
                            });
    }
    for (const auto& scheme : state_->schemes) {
      if (registered->insert(scheme).second) {
        webkit_web_context_register_uri_scheme(context, scheme.c_str(), Dispatch,
                                              nullptr, nullptr);
      }
    }
  }

  ~CustomSchemeRequestRouter() { state_->Close(); }
  CustomSchemeRequestRouter(const CustomSchemeRequestRouter&) = delete;
  CustomSchemeRequestRouter& operator=(const CustomSchemeRequestRouter&) = delete;

 private:
  struct State {
    bool closed = false;
    uint64_t next_request_id = 0;
    std::set<std::string> schemes;
    Handler handler;
    std::map<uint64_t, std::shared_ptr<PendingCustomSchemeRequest>> pending;

    void Close() {
      if (closed) {
        return;
      }
      closed = true;
      handler = nullptr;
      decltype(pending) requests;
      requests.swap(pending);
      for (auto& entry : requests) {
        entry.second->Cancel();
      }
    }
  };

  static const std::set<std::string>& BuiltInSchemes() {
    static const std::set<std::string> schemes = {
        "http", "https", "file", "data", "about", "blob", "ftp", "ws", "wss"};
    return schemes;
  }

  static std::string NormalizeScheme(const std::string& scheme) {
    if (scheme.empty() || !g_ascii_isalpha(scheme.front())) {
      return {};
    }
    std::string normalized;
    for (char character : scheme) {
      if (!g_ascii_isalnum(character) && character != '+' && character != '-' &&
          character != '.') {
        return {};
      }
      normalized.push_back(g_ascii_tolower(character));
    }
    return normalized;
  }

  static void Dispatch(WebKitURISchemeRequest* request, gpointer) {
    WebKitWebView* view = webkit_uri_scheme_request_get_web_view(request);
    auto* owner = view == nullptr ? nullptr : static_cast<std::weak_ptr<State>*>(
        g_object_get_data(G_OBJECT(view), kOwnerKey));
    auto state = owner == nullptr ? nullptr : owner->lock();
    const char* scheme = webkit_uri_scheme_request_get_scheme(request);
    if (!state || state->closed || !state->handler || scheme == nullptr ||
        !state->schemes.count(NormalizeScheme(scheme))) {
      g_autoptr(GError) error =
          g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                              "No custom scheme handler for the requesting WebView");
      webkit_uri_scheme_request_finish_error(request, error);
      return;
    }
    const uint64_t id = state->next_request_id++;
    auto pending = std::make_shared<PendingCustomSchemeRequest>(
        request, [owner = std::weak_ptr<State>(state), id]() {
          if (auto current = owner.lock()) {
            current->pending.erase(id);
          }
        }, [owner = std::weak_ptr<State>(state)]() {
          auto current = owner.lock();
          return current && !current->closed;
        });
    state->pending.emplace(id, pending);
    auto handler = state->handler;
    handler(std::move(pending));
  }

  static constexpr const char* kOwnerKey = "flutter-inappwebview-custom-scheme-owner";
  static constexpr const char* kRegisteredKey = "flutter-inappwebview-custom-schemes";
  std::shared_ptr<State> state_;
};

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_CUSTOM_SCHEME_HANDLER_H_
