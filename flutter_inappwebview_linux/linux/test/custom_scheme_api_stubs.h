#ifndef CUSTOM_SCHEME_API_STUBS_H_
#define CUSTOM_SCHEME_API_STUBS_H_

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using gpointer = void*;
using gchar = char;
using GDestroyNotify = void (*)(gpointer);
struct GObject {
  struct Data { gpointer value; GDestroyNotify destroy; };
  int refs = 1;
  std::map<std::string, Data> data;
  virtual ~GObject() {
    for (const auto& entry : data) if (entry.second.destroy) entry.second.destroy(entry.second.value);
  }
};
template <typename T> T* g_object_ref(T* value) { assert(value->refs > 0); ++value->refs; return value; }
inline void g_object_unref(GObject* value) { assert(value->refs > 0); if (--value->refs == 0) delete value; }
#define G_OBJECT(value) static_cast<GObject*>(value)
inline gpointer g_object_get_data(GObject* object, const char* key) {
  const auto found = object->data.find(key);
  return found == object->data.end() ? nullptr : found->second.value;
}
inline void g_object_set_data_full(GObject* object, const char* key, gpointer value, GDestroyNotify destroy) {
  const auto old = object->data.find(key);
  if (old != object->data.end() && old->second.destroy) old->second.destroy(old->second.value);
  object->data[key] = {value, destroy};
}
inline bool g_ascii_isalpha(char value) { return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z'); }
inline bool g_ascii_isalnum(char value) { return g_ascii_isalpha(value) || (value >= '0' && value <= '9'); }
inline char g_ascii_tolower(char value) { return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value; }
inline std::string lowercase(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), g_ascii_tolower);
  return value;
}
enum GIOErrorEnum { G_IO_ERROR_FAILED, G_IO_ERROR_NOT_FOUND, G_IO_ERROR_CANCELLED, G_IO_ERROR_NOT_SUPPORTED };
constexpr int G_IO_ERROR = 1;
struct GError { int code; std::string message; };
template <typename T> struct AutoPtr {
  T* value;
  AutoPtr(T* pointer) : value(pointer) {}
  ~AutoPtr() { delete value; }
  operator T*() const { return value; }
};
#define g_autoptr(type) AutoPtr<type>
inline GError* g_error_new_literal(int, int code, const char* message) { return new GError{code, message}; }
inline GError* g_error_new(int, int code, const char* format, ...) {
  char message[512]; va_list args; va_start(args, format);
  vsnprintf(message, sizeof(message), format, args); va_end(args);
  return new GError{code, message};
}
inline void g_free(gpointer data) { std::free(data); }
inline char* g_strdup(const char* value) { return ::strdup(value); }
inline unsigned g_str_hash(const void*) { return 0; }
inline bool g_str_equal(const void* a, const void* b) { return std::strcmp(static_cast<const char*>(a), static_cast<const char*>(b)) == 0; }
struct GHashTable { std::map<std::string, std::string> values; };
inline GHashTable* g_hash_table_new_full(unsigned (*)(const void*), bool (*)(const void*, const void*), GDestroyNotify, GDestroyNotify) { return new GHashTable; }
inline void g_hash_table_unref(GHashTable* table) { delete table; }
inline bool g_hash_table_contains(GHashTable* table, const char* key) { return table->values.count(key); }
inline void g_hash_table_insert(GHashTable* table, char* key, char* value) {
  table->values[key] = value; g_free(key); g_free(value);
}
struct SoupMessageHeaders { std::map<std::string, std::string> values; std::string parsed_type; };
constexpr int SOUP_MESSAGE_HEADERS_RESPONSE = 1;
inline SoupMessageHeaders* soup_message_headers_new(int) { return new SoupMessageHeaders; }
inline void soup_message_headers_append(SoupMessageHeaders* headers, const char* name, const char* value) {
  headers->values[lowercase(name)] = value;
}
inline const char* soup_message_headers_get_one(SoupMessageHeaders* headers, const char* name) {
  const auto found = headers->values.find(lowercase(name));
  return found == headers->values.end() ? nullptr : found->second.c_str();
}
inline std::string trim(std::string value) {
  const auto first = value.find_first_not_of(" \t");
  if (first == std::string::npos) return {};
  return value.substr(first, value.find_last_not_of(" \t") - first + 1);
}
// Soup is an external API double here, not a replacement MIME parser.
inline const char* soup_message_headers_get_content_type(SoupMessageHeaders* headers, GHashTable** parameters) {
  const char* raw = soup_message_headers_get_one(headers, "Content-Type");
  if (!raw) return nullptr;
  const std::string value(raw);
  size_t next = value.find(';');
  headers->parsed_type = trim(value.substr(0, next));
  if (headers->parsed_type.find('/') == std::string::npos) return nullptr;
  *parameters = new GHashTable;
  while (next != std::string::npos) {
    size_t start = next + 1; next = value.find(';', start);
    std::string parameter = value.substr(start, next - start);
    auto equal = parameter.find('=');
    if (equal == std::string::npos) continue;
    auto name = lowercase(trim(parameter.substr(0, equal)));
    auto content = trim(parameter.substr(equal + 1));
    if (content.size() >= 2 && content.front() == '"' && content.back() == '"') content = content.substr(1, content.size() - 2);
    (*parameters)->values[name] = content;
  }
  return headers->parsed_type.c_str();
}
inline void soup_message_headers_set_content_type(SoupMessageHeaders* headers, const char* type, GHashTable* parameters) {
  std::string value(type);
  if (parameters) for (const auto& parameter : parameters->values) value += "; " + parameter.first + "=" + parameter.second;
  headers->values["content-type"] = value;
}
struct SoupMessageHeadersIter {
  std::map<std::string, std::string>::const_iterator current, end;
};
inline void soup_message_headers_iter_init(SoupMessageHeadersIter* iter, SoupMessageHeaders* headers) {
  iter->current = headers->values.begin(); iter->end = headers->values.end();
}
inline bool soup_message_headers_iter_next(SoupMessageHeadersIter* iter, const char** key, const char** value) {
  if (iter->current == iter->end) return false;
  *key = iter->current->first.c_str(); *value = iter->current->second.c_str(); ++iter->current; return true;
}
struct GBytes { std::vector<uint8_t> bytes; };
inline GBytes* g_bytes_new(const void* data, size_t length) {
  auto* result = new GBytes;
  if (length) result->bytes.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + length);
  return result;
}
inline void g_bytes_unref(GBytes* bytes) { delete bytes; }
struct GInputStream : GObject { std::vector<uint8_t> bytes; };
inline GInputStream* g_memory_input_stream_new_from_bytes(GBytes* bytes) {
  auto* stream = new GInputStream; stream->bytes = bytes->bytes; return stream;
}
inline gpointer g_memdup2(const void* bytes, size_t length) {
  void* data = std::malloc(length); if (length) std::memcpy(data, bytes, length); return data;
}
inline GInputStream* g_memory_input_stream_new_from_data(gpointer data, size_t length, GDestroyNotify destroy) {
  auto* bytes = g_bytes_new(data, length); auto* stream = g_memory_input_stream_new_from_bytes(bytes);
  g_bytes_unref(bytes); destroy(data); return stream;
}
struct WebKitURISchemeRequest;
using SchemeCallback = void (*)(WebKitURISchemeRequest*, gpointer);
struct WebKitWebContext : GObject {
  struct Registration { SchemeCallback callback; gpointer data; };
  std::map<std::string, std::vector<Registration>> registrations;
};
struct WebKitWebView : GObject {
  explicit WebKitWebView(WebKitWebContext* value) : context(value) {}
  WebKitWebContext* context;
};
struct WebKitURISchemeRequest : GObject {
  WebKitURISchemeRequest(WebKitWebView* owner, std::string value) : view(owner), uri(std::move(value)) {
    scheme = uri.substr(0, uri.find(':'));
  }
  WebKitWebView* view;
  std::string uri, scheme;
  SoupMessageHeaders request_headers;
  int completions = 0;
  int error = -1;
  std::vector<uint8_t> result;
  std::string content_type;
  std::map<std::string, std::string> response_headers;
  std::function<void()> during_finish;
};
#define WEBKIT_URI_SCHEME_REQUEST(value) static_cast<WebKitURISchemeRequest*>(value)
inline WebKitWebContext* webkit_web_view_get_context(WebKitWebView* view) { return view->context; }
inline WebKitWebView* webkit_uri_scheme_request_get_web_view(WebKitURISchemeRequest* request) { return request->view; }
inline const char* webkit_uri_scheme_request_get_uri(WebKitURISchemeRequest* request) { return request->uri.c_str(); }
inline const char* webkit_uri_scheme_request_get_scheme(WebKitURISchemeRequest* request) { return request->scheme.c_str(); }
inline const char* webkit_uri_scheme_request_get_http_method(WebKitURISchemeRequest*) { return "GET"; }
inline SoupMessageHeaders* webkit_uri_scheme_request_get_http_headers(WebKitURISchemeRequest* request) { return &request->request_headers; }
inline void webkit_web_context_register_uri_scheme(WebKitWebContext* context, const char* scheme,
                                                  SchemeCallback callback, gpointer data, GDestroyNotify) {
  context->registrations[lowercase(scheme)].push_back({callback, data});
}
inline void dispatch(WebKitWebContext& context, WebKitURISchemeRequest& request, bool last = false) {
  auto& registrations = context.registrations.at(lowercase(request.scheme));
  const auto handler = last ? registrations.back() : registrations.front();
  handler.callback(&request, handler.data);
}
struct WebKitURISchemeResponse : GObject {
  GInputStream* stream;
  SoupMessageHeaders* headers = nullptr;
  std::string content_type;
  explicit WebKitURISchemeResponse(GInputStream* value) : stream(g_object_ref(value)) {}
  ~WebKitURISchemeResponse() override { delete headers; g_object_unref(stream); }
};
inline WebKitURISchemeResponse* webkit_uri_scheme_response_new(GInputStream* stream, size_t) { return new WebKitURISchemeResponse(stream); }
inline void webkit_uri_scheme_response_set_content_type(WebKitURISchemeResponse* response, const char* value) { response->content_type = value; }
inline void webkit_uri_scheme_response_set_http_headers(WebKitURISchemeResponse* response, SoupMessageHeaders* headers) { response->headers = headers; }
inline void completed(WebKitURISchemeRequest* request) {
  ++request->completions;
  if (request->during_finish) { auto callback = std::move(request->during_finish); callback(); }
}
inline void webkit_uri_scheme_request_finish_with_response(WebKitURISchemeRequest* request, WebKitURISchemeResponse* response) {
  request->result = response->stream->bytes;
  request->content_type = response->content_type;
  if (response->headers) request->response_headers = response->headers->values;
  completed(request);
}
inline void webkit_uri_scheme_request_finish(WebKitURISchemeRequest* request, GInputStream* stream, size_t, const char* type) {
  request->result = stream->bytes; request->content_type = type; completed(request);
}
inline void webkit_uri_scheme_request_finish_error(WebKitURISchemeRequest* request, GError* error) {
  request->error = error->code; completed(request);
}

#endif
