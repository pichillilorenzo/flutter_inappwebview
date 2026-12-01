#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../types/custom_scheme_response_headers.h"

using BYTE = uint8_t;
using UINT = unsigned;
using HRESULT = int;
constexpr HRESULT S_OK = 0;
constexpr HRESULT E_FAIL = -1;
inline bool SUCCEEDED(HRESULT value) { return value >= 0; }
inline bool FAILED(HRESULT value) { return value < 0; }
inline void failedLog(HRESULT) {}
struct SchemeComObject {
  inline static int alive = 0;
  int refs = 1;
  SchemeComObject() { ++alive; }
  virtual ~SchemeComObject() { --alive; }
  void AddRef() { ++refs; }
  void Release() { if (--refs == 0) delete this; }
};
namespace wil {
template <class T> class com_ptr {
 public:
  com_ptr() = default;
  com_ptr(std::nullptr_t) {}
  com_ptr(T* value) : pointer_(value) { if (pointer_) pointer_->AddRef(); }
  com_ptr(const com_ptr& value) : com_ptr(value.pointer_) {}
  com_ptr(com_ptr&& value) noexcept : pointer_(std::exchange(value.pointer_, nullptr)) {}
  ~com_ptr() { if (pointer_) pointer_->Release(); }
  com_ptr& operator=(com_ptr value) { std::swap(pointer_, value.pointer_); return *this; }
  explicit operator bool() const { return pointer_ != nullptr; }
  T* get() const { return pointer_; }
  T* operator->() const { return pointer_; }
  T** operator&() { if (pointer_) pointer_->Release(); pointer_ = nullptr; return &pointer_; }
  void attach(T* value) { if (pointer_) pointer_->Release(); pointer_ = value; }
 private:
  T* pointer_ = nullptr;
};
}
struct IStream : SchemeComObject { std::vector<BYTE> bytes; };
inline IStream* SHCreateMemStream(const BYTE* bytes, UINT size) {
  auto* stream = new IStream;
  stream->bytes.assign(bytes, bytes + size);
  return stream;
}
struct ICoreWebView2HttpResponseHeaders : SchemeComObject {
  std::vector<std::pair<std::wstring, std::wstring>> values;
  HRESULT AppendHeader(const wchar_t* key, const wchar_t* value) {
    values.emplace_back(key, value); return S_OK;
  }
};
struct ICoreWebView2WebResourceResponse : SchemeComObject {
  wil::com_ptr<IStream> stream;
  wil::com_ptr<ICoreWebView2HttpResponseHeaders> headers;
  explicit ICoreWebView2WebResourceResponse(IStream* data) : stream(data) {
    headers.attach(new ICoreWebView2HttpResponseHeaders);
  }
  HRESULT get_Headers(ICoreWebView2HttpResponseHeaders** result) {
    *result = headers.get(); (*result)->AddRef(); return S_OK;
  }
};
struct ICoreWebView2Environment : SchemeComObject {
  bool fail_create = false;
  int status = 0;
  std::wstring reason;
  HRESULT CreateWebResourceResponse(IStream* stream, int code, const wchar_t* text,
                                    const wchar_t*, ICoreWebView2WebResourceResponse** out) {
    if (fail_create) return E_FAIL;
    status = code; reason = text;
    *out = new ICoreWebView2WebResourceResponse(stream); return S_OK;
  }
};
inline std::string to_lowercase_copy(std::string value) {
  for (auto& character : value) if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
  return value;
}
inline std::wstring utf8_to_wide(const std::string& value) { return {value.begin(), value.end()}; }
namespace flutter_inappwebview_plugin {
class CustomSchemeResponse {
 public:
  const std::vector<uint8_t> data;
  const std::string contentType, contentEncoding;
  const std::optional<std::map<std::string, std::string>> headers;
  CustomSchemeResponse(std::vector<uint8_t> body, std::string type, std::string encoding,
      std::optional<std::map<std::string, std::string>> fields = std::nullopt)
      : data(std::move(body)), contentType(std::move(type)), contentEncoding(std::move(encoding)), headers(std::move(fields)) {}
  wil::com_ptr<ICoreWebView2WebResourceResponse> toWebView2Response(
      const wil::com_ptr<ICoreWebView2Environment> environment) const;
};
}
