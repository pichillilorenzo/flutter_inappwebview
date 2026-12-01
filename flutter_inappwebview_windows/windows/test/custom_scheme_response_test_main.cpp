using namespace flutter_inappwebview_plugin;

namespace {
void Require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
std::vector<std::wstring> Header(const ICoreWebView2WebResourceResponse* response, const std::string& name) {
  std::vector<std::wstring> values;
  for (const auto& entry : response->headers->values) {
    const std::string key(entry.first.begin(), entry.first.end());
    if (to_lowercase_copy(key) == to_lowercase_copy(name)) values.push_back(entry.second);
  }
  return values;
}
void Type(const ICoreWebView2WebResourceResponse* response, const std::string& value) {
  Require(Header(response, "Content-Type") == std::vector<std::wstring>{utf8_to_wide(value)}, "Content-Type mismatch");
}
void NoCoding(const ICoreWebView2WebResourceResponse* response) {
  Require(Header(response, "Content-Encoding").empty(), "character encoding must not become HTTP Content-Encoding");
}
wil::com_ptr<ICoreWebView2Environment> Environment() {
  wil::com_ptr<ICoreWebView2Environment> value; value.attach(new ICoreWebView2Environment); return value;
}
void Utf8() {
  auto environment = Environment();
  const auto response = CustomSchemeResponse({'A'}, "text/plain", "utf-8").toWebView2Response(environment);
  Type(response.get(), "text/plain; charset=utf-8"); NoCoding(response.get());
  Require(environment->status == 200 && environment->reason == L"OK", "response status must remain successful");
}
void NoEncoding() {
  const auto response = CustomSchemeResponse({'A'}, "text/plain", "").toWebView2Response(Environment());
  Type(response.get(), "text/plain"); NoCoding(response.get());
}
void ExistingCharset() {
  const std::string type = "text/plain; ChArSeT = \"windows-1255\"; x=y";
  const auto response = CustomSchemeResponse({'A'}, type, "utf-8").toWebView2Response(Environment());
  Type(response.get(), type); NoCoding(response.get());
}
void ExplicitType() {
  const std::map<std::string, std::string> fields{
    {"cOnTeNt-TyPe", "application/javascript; charset=utf-16le"},
    {"Content-Security-Policy", "default-src 'none'"}};
  const auto response = CustomSchemeResponse({'A'}, "text/plain", "utf-8", fields).toWebView2Response(Environment());
  Type(response.get(), "application/javascript; charset=utf-16le"); NoCoding(response.get());
  Require(Header(response.get(), "content-security-policy") == std::vector<std::wstring>{L"default-src 'none'"}, "CSP must remain unchanged");
  Require(response->headers->values.size() == fields.size(), "explicit header fields must not be duplicated");
}
void RealContentCoding() {
  const std::vector<uint8_t> bytes{31, 139, 0, 255};
  const auto response = CustomSchemeResponse(bytes, "text/plain", "utf-8",
    std::map<std::string, std::string>{{"Content-Encoding", "gzip"}}).toWebView2Response(Environment());
  Type(response.get(), "text/plain; charset=utf-8");
  Require(Header(response.get(), "content-encoding") == std::vector<std::wstring>{L"gzip"}, "real gzip content coding must be preserved exactly once");
  Require(response->stream->bytes == bytes, "compressed bytes must remain untouched");
}
void Binary() {
  const std::vector<uint8_t> bytes{0, 1, 255, 0};
  const auto response = CustomSchemeResponse(bytes, "application/octet-stream", "").toWebView2Response(Environment());
  Type(response.get(), "application/octet-stream"); NoCoding(response.get());
  Require(response->stream && response->stream->bytes == bytes, "binary bytes must remain unchanged");
}
void Empty() {
  const auto response = CustomSchemeResponse({}, "text/plain", "utf-8").toWebView2Response(Environment());
  Require(response && !response->stream, "empty bodies must remain successful without an input stream");
  Type(response.get(), "text/plain; charset=utf-8"); NoCoding(response.get());
}
void MissingType() {
  const auto response = CustomSchemeResponse({'A'}, "", "utf-8",
    std::map<std::string, std::string>{{"X-Owner", "A"}}).toWebView2Response(Environment());
  Require(Header(response.get(), "Content-Type").empty(), "a missing MIME type must not become a charset-only type");
  NoCoding(response.get());
  Require(Header(response.get(), "x-owner") == std::vector<std::wstring>{L"A"}, "unrelated explicit headers must remain");
}
void InvalidEncoding() {
  for (const auto& encoding : std::vector<std::string>{"utf-8\r\nX-Injected: yes", "utf-8\t", "utf-8\x7f", std::string("utf\0evil", 8), "utf-\xc3\xa9"}) {
    const auto response = CustomSchemeResponse({'A'}, "text/plain", encoding).toWebView2Response(Environment());
    Type(response.get(), "text/plain"); NoCoding(response.get());
    Require(response->headers->values.size() == 1, "invalid charset must not inject another header");
  }
}
void QuotedEncoding() {
  const auto alias = CustomSchemeResponse({'A'}, "text/plain", "ISO_8859-1:1987").toWebView2Response(Environment());
  Type(alias.get(), "text/plain; charset=\"ISO_8859-1:1987\""); NoCoding(alias.get());
  const auto escaped = CustomSchemeResponse({'A'}, "text/plain", "alias\"\\end").toWebView2Response(Environment());
  Type(escaped.get(), "text/plain; charset=\"alias\\\"\\\\end\""); NoCoding(escaped.get());
  Require(escaped->headers->values.size() == 1, "quoted charset must stay in one header field");
}
void QuotedParameter() {
  for (const auto& type : std::vector<std::string>{"multipart/mixed; boundary=\"part;charset=pretend\"",
    "multipart/mixed; boundary=\"part\\\";charset=pretend\""}) {
    const auto response = CustomSchemeResponse({'A'}, type, "utf-8").toWebView2Response(Environment());
    Type(response.get(), type + "; charset=utf-8"); NoCoding(response.get());
  }
}
void CharsetAfterQuote() {
  const std::string type = "multipart/mixed; boundary=\";charset=pretend\"; charset=iso-8859-8";
  const auto response = CustomSchemeResponse({'A'}, type, "utf-8").toWebView2Response(Environment());
  Type(response.get(), type); NoCoding(response.get());
}
void CreationFailure() {
  const CustomSchemeResponse value({'A'}, "text/plain", "utf-8");
  Require(!value.toWebView2Response(nullptr), "missing environment must return null");
  auto environment = Environment(); environment->fail_create = true;
  Require(!value.toWebView2Response(environment), "failed response creation must return null");
}
}
int main(int argc, char** argv) {
  const std::map<std::string, void (*)()> tests{
    {"utf8", Utf8}, {"no-encoding", NoEncoding}, {"existing-charset", ExistingCharset},
    {"explicit-type", ExplicitType}, {"gzip", RealContentCoding}, {"binary", Binary},
    {"empty", Empty}, {"missing-type", MissingType}, {"invalid-encoding", InvalidEncoding},
    {"quoted-encoding", QuotedEncoding}, {"quoted-parameter", QuotedParameter}, {"charset-after-quote", CharsetAfterQuote},
    {"creation-failure", CreationFailure}};
  if (argc != 2 || !tests.count(argv[1])) return 2;
  try {
    tests.at(argv[1])();
    Require(SchemeComObject::alive == 0, "COM/stream references must be released");
    std::cout << "PASS " << argv[1] << '\n'; return 0;
  } catch (const std::exception& error) {
    std::cerr << "FAIL " << argv[1] << ": " << error.what() << '\n'; return 1;
  }
}
