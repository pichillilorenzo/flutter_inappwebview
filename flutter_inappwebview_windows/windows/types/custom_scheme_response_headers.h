#pragma once

#include <string>
#include <string_view>

namespace flutter_inappwebview_plugin {

inline bool CustomSchemeHasCharset(const std::string& contentType)
{
  bool quoted = false;
  size_t parameter = std::string::npos;
  for (size_t index = 0; index <= contentType.size(); ++index) {
    const char character = index == contentType.size() ? ';' : contentType[index];
    if (quoted && character == '\\' && index + 1 < contentType.size()) {
      ++index;
    }
    else if (character == '"') {
      quoted = !quoted;
    }
    else if (!quoted && character == ';') {
      if (parameter != std::string::npos) {
        const auto segment = std::string_view(contentType).substr(parameter, index - parameter);
        const auto equal = segment.find('=');
        if (equal != std::string_view::npos) {
          auto end = parameter + equal;
          while (parameter < end && (contentType[parameter] == ' ' || contentType[parameter] == '\t')) ++parameter;
          while (end > parameter && (contentType[end - 1] == ' ' || contentType[end - 1] == '\t')) --end;
          auto name = contentType.substr(parameter, end - parameter);
          for (auto& value : name) if (value >= 'A' && value <= 'Z') value = static_cast<char>(value + ('a' - 'A'));
          if (name == "charset") return true;
        }
      }
      parameter = index + 1;
    }
  }
  // Leave a malformed, unterminated MIME value unchanged as well.
  return quoted;
}

inline std::string CustomSchemeContentType(const std::string& contentType,
  const std::string& contentEncoding)
{
  if (contentType.empty() || contentEncoding.empty() || CustomSchemeHasCharset(contentType)) return contentType;
  // Keep registered aliases such as ISO_8859-1:1987 valid through MIME
  // quoted-string escaping, while rejecting controls and header injection.
  constexpr std::string_view punctuation = "!#$%&'*+-.^_`|~";
  bool token = true;
  for (const unsigned char value : contentEncoding) {
    if (value < 0x20 || value >= 0x7f) return contentType;
    const bool alphaNumeric = (value >= 'a' && value <= 'z') ||
      (value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9');
    if (!alphaNumeric && punctuation.find(static_cast<char>(value)) == std::string_view::npos) token = false;
  }
  auto parameter = contentEncoding;
  if (!token) {
    parameter = "\"";
    for (const auto value : contentEncoding) {
      if (value == '\\' || value == '"') parameter += '\\';
      parameter += value;
    }
    parameter += '"';
  }
  return contentType + "; charset=" + parameter;
}

} // namespace flutter_inappwebview_plugin
