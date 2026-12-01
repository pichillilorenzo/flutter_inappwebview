package com.pichillilorenzo.flutter_inappwebview_android.types;

import android.os.Build;
import android.webkit.WebResourceResponse;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import java.io.ByteArrayInputStream;
import java.util.Arrays;
import java.util.Map;
import java.util.Objects;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public class CustomSchemeResponse {
  @NonNull
  private byte[] data;
  @NonNull
  private String contentType;
  @NonNull
  private String contentEncoding;

  @Nullable
  private Map<String, String> headers;
  private static final Pattern CHARSET = Pattern.compile(
          "(?:^|;)\\s*charset\\s*=\\s*(?:\"([^\"]*)\"|([^;]*))", Pattern.CASE_INSENSITIVE);

  public CustomSchemeResponse(@NonNull byte[] data, @NonNull String contentType, @NonNull String contentEncoding) {
    this(data, contentType, contentEncoding, null);
  }

  public CustomSchemeResponse(@NonNull byte[] data, @NonNull String contentType,
                              @NonNull String contentEncoding, @Nullable Map<String, String> headers) {
    this.data = data;
    this.contentType = contentType;
    this.contentEncoding = contentEncoding;
    this.headers = headers;
  }

  @Nullable
  public static CustomSchemeResponse fromMap(@Nullable Map<String, Object> map) {
    if (map == null) {
      return null;
    }
    byte[] data = (byte[]) map.get("data");
    String contentType = (String) map.get("contentType");
    String contentEncoding = (String) map.get("contentEncoding");
    Map<String, String> headers = (Map<String, String>) map.get("headers");
    return new CustomSchemeResponse(data, contentType, contentEncoding, headers);
  }

  @NonNull
  public byte[] getData() {
    return data;
  }

  public void setData(@NonNull byte[] data) {
    this.data = data;
  }

  @NonNull
  public String getContentType() {
    return contentType;
  }

  public void setContentType(@NonNull String contentType) {
    this.contentType = contentType;
  }

  @NonNull
  public String getContentEncoding() {
    return contentEncoding;
  }

  public void setContentEncoding(@NonNull String contentEncoding) {
    this.contentEncoding = contentEncoding;
  }

  @Nullable
  public Map<String, String> getHeaders() {
    return headers;
  }

  public void setHeaders(@Nullable Map<String, String> headers) {
    this.headers = headers;
  }

  public WebResourceResponse toWebResourceResponse() {
    String mimeType = contentType;
    String encoding = contentEncoding;
    ByteArrayInputStream stream = new ByteArrayInputStream(data);
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP && headers != null) {
      // Android consumes MIME type and charset separately from the header map.
      // An explicit Content-Type wins, just as on the other native backends.
      for (Map.Entry<String, String> header : headers.entrySet()) {
        if ("Content-Type".equalsIgnoreCase(header.getKey()) && header.getValue() != null) {
          String value = header.getValue();
          int separator = value.indexOf(';');
          mimeType = (separator < 0 ? value : value.substring(0, separator)).trim();
          Matcher charset = CHARSET.matcher(value);
          if (charset.find()) {
            encoding = (charset.group(1) != null ? charset.group(1) : charset.group(2)).trim();
          }
          break;
        }
      }
      return new WebResourceResponse(mimeType, encoding, 200, "OK", headers, stream);
    }
    return new WebResourceResponse(mimeType, encoding, stream);
  }

  @Override
  public boolean equals(Object o) {
    if (this == o) return true;
    if (o == null || getClass() != o.getClass()) return false;

    CustomSchemeResponse that = (CustomSchemeResponse) o;

    if (!Arrays.equals(data, that.data)) return false;
    if (!contentType.equals(that.contentType)) return false;
    if (!contentEncoding.equals(that.contentEncoding)) return false;
    return Objects.equals(headers, that.headers);
  }

  @Override
  public int hashCode() {
    int result = Arrays.hashCode(data);
    result = 31 * result + contentType.hashCode();
    result = 31 * result + contentEncoding.hashCode();
    result = 31 * result + Objects.hashCode(headers);
    return result;
  }

  @Override
  public String toString() {
    return "CustomSchemeResponse{" +
            "data=" + Arrays.toString(data) +
            ", contentType='" + contentType + '\'' +
            ", contentEncoding='" + contentEncoding + '\'' +
            ", headers=" + headers +
            '}';
  }
}
