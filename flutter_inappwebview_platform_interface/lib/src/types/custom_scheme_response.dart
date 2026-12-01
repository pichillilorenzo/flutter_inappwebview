import 'dart:typed_data';

import 'package:flutter_inappwebview_internal_annotations/flutter_inappwebview_internal_annotations.dart';
import '../in_app_webview/platform_webview.dart';
import 'enum_method.dart';

part 'custom_scheme_response.g.dart';

///Class representing the response returned by the [PlatformWebViewCreationParams.onLoadResourceWithCustomScheme] event.
///It allows to load a specific resource. The resource data must be encoded to `base64`.
@ExchangeableObject()
class CustomSchemeResponse_ {
  ///Data enconded to 'base64'.
  Uint8List data;

  ///Content-Type of the data, such as `image/png`.
  String contentType;

  ///Character encoding of [data], such as `utf-8`.
  ///This is a charset, not an HTTP content coding. For compressed data,
  ///set a header such as `Content-Encoding: gzip` in [headers].
  String contentEncoding;

  ///HTTP headers sent with the data, such as `Content-Security-Policy`.
  ///`Content-Type` is derived from [contentType] unless it is listed here.
  ///
  ///**NOTE**: used on Android 5.0+ (API 21+), iOS, macOS, Windows and Linux; other platforms ignore it.
  Map<String, String>? headers;

  CustomSchemeResponse_({
    required this.data,
    required this.contentType,
    this.contentEncoding = 'utf-8',
    this.headers,
  });
}
