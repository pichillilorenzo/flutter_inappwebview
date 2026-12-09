#include "../utils/log.h"
#include "custom_platform_view.h"

#include <flutter/event_stream_handler_functions.h>
#include <flutter/method_result_functions.h>

#ifdef HAVE_FLUTTER_D3D_TEXTURE
#include "texture_bridge_gpu.h"
#else
#include "texture_bridge_fallback.h"
#endif

namespace flutter_inappwebview_plugin
{
  constexpr auto kErrorInvalidArgs = "invalidArguments";

  constexpr auto kMethodSetSize = "setSize";
  constexpr auto kMethodSetPosition = "setPosition";
  constexpr auto kMethodSetCursorPos = "setCursorPos";
  constexpr auto kMethodSetPointerUpdate = "setPointerUpdate";
  constexpr auto kMethodSetPointerButton = "setPointerButton";
  constexpr auto kMethodSetScrollDelta = "setScrollDelta";
  constexpr auto kMethodSetFpsLimit = "setFpsLimit";
  constexpr auto kMethodRequestFocus = "requestFocus";
  constexpr auto kMethodRequestFocusIfNeeded = "requestFocusIfNeeded";
  constexpr auto kMethodSetHostWindowHidden = "setHostWindowHidden";
  constexpr auto kMethodSetHostWindowClip = "setHostWindowClip";
  constexpr auto kMethodCaptureHostWindowPreview = "captureHostWindowPreview";
  constexpr auto kMethodClearFocus = "clearFocus";
  constexpr auto kMethodSetFlutterViewId = "setFlutterViewId";

  constexpr auto kEventType = "type";
  constexpr auto kEventValue = "value";

  static const std::optional<std::pair<double, double>> GetPointFromArgs(
    const flutter::EncodableValue* args)
  {
    const flutter::EncodableList* list =
      std::get_if<flutter::EncodableList>(args);
    if (!list || list->size() != 2) {
      return std::nullopt;
    }
    const auto x = std::get_if<double>(&(*list)[0]);
    const auto y = std::get_if<double>(&(*list)[1]);
    if (!x || !y) {
      return std::nullopt;
    }
    return std::make_pair(*x, *y);
  }

  static const std::optional<std::tuple<double, double, double>>
    GetPointAndScaleFactorFromArgs(const flutter::EncodableValue* args)
  {
    const flutter::EncodableList* list =
      std::get_if<flutter::EncodableList>(args);
    if (!list || list->size() != 3) {
      return std::nullopt;
    }
    const auto x = std::get_if<double>(&(*list)[0]);
    const auto y = std::get_if<double>(&(*list)[1]);
    const auto z = std::get_if<double>(&(*list)[2]);
    if (!x || !y || !z) {
      return std::nullopt;
    }
    return std::make_tuple(*x, *y, *z);
  }

  static const std::string& GetCursorName(const HCURSOR cursor)
  {
    // The cursor names correspond to the Flutter Engine names:
    // in shell/platform/windows/flutter_window_win32.cc
    static const std::string kDefaultCursorName = "basic";
    static const std::pair<std::string, const wchar_t*> mappings[] = {
        {"allScroll", IDC_SIZEALL},
        {kDefaultCursorName, IDC_ARROW},
        {"click", IDC_HAND},
        {"forbidden", IDC_NO},
        {"help", IDC_HELP},
        {"move", IDC_SIZEALL},
        {"none", nullptr},
        {"noDrop", IDC_NO},
        {"precise", IDC_CROSS},
        {"progress", IDC_APPSTARTING},
        {"text", IDC_IBEAM},
        {"resizeColumn", IDC_SIZEWE},
        {"resizeDown", IDC_SIZENS},
        {"resizeDownLeft", IDC_SIZENESW},
        {"resizeDownRight", IDC_SIZENWSE},
        {"resizeLeft", IDC_SIZEWE},
        {"resizeLeftRight", IDC_SIZEWE},
        {"resizeRight", IDC_SIZEWE},
        {"resizeRow", IDC_SIZENS},
        {"resizeUp", IDC_SIZENS},
        {"resizeUpDown", IDC_SIZENS},
        {"resizeUpLeft", IDC_SIZENWSE},
        {"resizeUpRight", IDC_SIZENESW},
        {"resizeUpLeftDownRight", IDC_SIZENWSE},
        {"resizeUpRightDownLeft", IDC_SIZENESW},
        {"wait", IDC_WAIT},
    };

    static std::map<HCURSOR, std::string> cursors;
    static bool initialized = false;

    if (!initialized) {
      initialized = true;
      for (const auto& pair : mappings) {
        HCURSOR cursor_handle = LoadCursor(nullptr, pair.second);
        if (cursor_handle) {
          cursors[cursor_handle] = pair.first;
        }
      }
    }

    const auto it = cursors.find(cursor);
    if (it != cursors.end()) {
      return it->second;
    }
    return kDefaultCursorName;
  }

  CustomPlatformView::CustomPlatformView(flutter::BinaryMessenger* messenger,
    flutter::TextureRegistrar* texture_registrar,
    GraphicsContext* graphics_context,
    HWND hwnd,
    std::shared_ptr<flutter_inappwebview_plugin::InAppWebView> webView,
    std::function<HWND(int64_t)> flutterViewResolver)
    : hwnd_(hwnd), flutterViewResolver_(std::move(flutterViewResolver)),
    view(std::move(webView)), texture_registrar_(texture_registrar)
  {
    if (view->isHostedInWindow()) {
      // Never drawn: the registration only gives this view a unique id.
      flutter_texture_ =
        std::make_unique<flutter::TextureVariant>(flutter::PixelBufferTexture(
          [](size_t, size_t) -> const FlutterDesktopPixelBuffer* { return nullptr; }));
      texture_id_ = texture_registrar->RegisterTexture(flutter_texture_.get());
    }
    else {
#ifdef HAVE_FLUTTER_D3D_TEXTURE
      texture_bridge_ =
        std::make_unique<TextureBridgeGpu>(graphics_context, view->surface());

      flutter_texture_ =
        std::make_unique<flutter::TextureVariant>(flutter::GpuSurfaceTexture(
          kFlutterDesktopGpuSurfaceTypeDxgiSharedHandle,
          [bridge = static_cast<TextureBridgeGpu*>(texture_bridge_.get())](
            size_t width,
            size_t height) -> const FlutterDesktopGpuSurfaceDescriptor*
          {
            return bridge->GetSurfaceDescriptor(width, height);
          }));
#else
      texture_bridge_ = std::make_unique<TextureBridgeFallback>(
        graphics_context, view->surface());

      flutter_texture_ =
        std::make_unique<flutter::TextureVariant>(flutter::PixelBufferTexture(
          [bridge = static_cast<TextureBridgeFallback*>(texture_bridge_.get())](
            size_t width, size_t height) -> const FlutterDesktopPixelBuffer*
          {
            return bridge->CopyPixelBuffer(width, height);
          }));
#endif

      texture_id_ = texture_registrar->RegisterTexture(flutter_texture_.get());
      texture_bridge_->SetOnFrameAvailable(
        [texture_registrar, id = texture_id_]() { texture_registrar->MarkTextureFrameAvailable(id); });
      // A paused or minimized WebView needs no capture: stop paying for frames.
      texture_bridge_->SetCaptureSuspended(!view->shouldBeVisible());
      view->onVisibilityChanged([this](bool visible)
        {
          texture_bridge_->SetCaptureSuspended(!visible);
        });
    }
    const auto method_channel_name = "com.pichillilorenzo/custom_platform_view_" + std::to_string(texture_id_);
    method_channel_ =
      std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
        messenger, method_channel_name,
        &flutter::StandardMethodCodec::GetInstance());
    method_channel_->SetMethodCallHandler([this](const auto& call, auto result)
      {
        HandleMethodCall(call, std::move(result));
      });

    const auto event_channel_name = "com.pichillilorenzo/custom_platform_view_" + std::to_string(texture_id_) + "_events";
    event_channel_ =
      std::make_unique<flutter::EventChannel<flutter::EncodableValue>>(
        messenger, event_channel_name,
        &flutter::StandardMethodCodec::GetInstance());

    auto handler = std::make_unique<
      flutter::StreamHandlerFunctions<flutter::EncodableValue>>(
        [this](const flutter::EncodableValue* arguments,
          std::unique_ptr<flutter::EventSink<flutter::EncodableValue>>&&
          events)
        {
          event_sink_ = std::move(events);
          RegisterEventHandlers();
          return nullptr;
        },
        [this](const flutter::EncodableValue* arguments)
        {
          return nullptr;
        });

    event_channel_->SetStreamHandler(std::move(handler));
  }

  void CustomPlatformView::UnregisterMethodCallHandler() const
  {
    if (method_channel_) {
      method_channel_->SetMethodCallHandler(nullptr);
      if (view && view->channelDelegate) {
        view->channelDelegate->UnregisterMethodCallHandler();
      }
    }
  }

  CustomPlatformView::~CustomPlatformView()
  {
    debugLog("dealloc CustomPlatformView");
    // Flutter's messenger owns the callbacks beyond either channel object's
    // lifetime. In particular, keep-alive reattachment retires this texture id.
    method_channel_->SetMethodCallHandler(nullptr);
    event_channel_->SetStreamHandler(nullptr);
    if (view) {
      view->onVisibilityChanged(nullptr);
      view->onCursorChanged(nullptr);
    }
    event_sink_ = nullptr;
    if (texture_bridge_) {
      // Capture, its timer and WinRT objects are owner-thread work; shut down,
      // the bridge only answers the raster thread with an empty descriptor.
      texture_bridge_->Shutdown();
      texture_bridge_->SetOnFrameAvailable(nullptr);
    }
    // The raster thread may still draw the texture until this callback runs.
    auto retired = std::make_shared<std::pair<std::unique_ptr<TextureBridge>,
      std::unique_ptr<flutter::TextureVariant>>>(std::move(texture_bridge_),
        std::move(flutter_texture_));
    texture_registrar_->UnregisterTexture(texture_id_,
      [retired = std::move(retired)]() mutable { retired.reset(); });
  }

  void CustomPlatformView::RegisterEventHandlers()
  {
    if (!view) {
      return;
    }

    view->onCursorChanged([this](const HCURSOR cursor)
      {
        const auto& name = GetCursorName(cursor);
        const auto event = flutter::EncodableValue(
          flutter::EncodableMap { {
              flutter::EncodableValue(kEventType),
                flutter::EncodableValue("cursorChanged")
            },
          { flutter::EncodableValue(kEventValue), name }});
        EmitEvent(event);
      });
  }

  void CustomPlatformView::HandleMethodCall(
    const flutter::MethodCall<flutter::EncodableValue>& method_call,
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result)
  {
    const auto& method_name = method_call.method_name();

    // setCursorPos: [double x, double y]
    if (method_name.compare(kMethodSetCursorPos) == 0) {
      const auto point = GetPointFromArgs(method_call.arguments());
      if (point && view) {
        view->setCursorPos(point->first, point->second);
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }

    // setPointerUpdate:
    // [int pointer, int event, double x, double y, double size, double pressure]
    if (method_name.compare(kMethodSetPointerUpdate) == 0) {
      const flutter::EncodableList* list =
        std::get_if<flutter::EncodableList>(method_call.arguments());
      if (!list || list->size() != 6) {
        return result->Error(kErrorInvalidArgs);
      }

      const auto pointer = std::get_if<int32_t>(&(*list)[0]);
      const auto event = std::get_if<int32_t>(&(*list)[1]);
      const auto x = std::get_if<double>(&(*list)[2]);
      const auto y = std::get_if<double>(&(*list)[3]);
      const auto size = std::get_if<double>(&(*list)[4]);
      const auto pressure = std::get_if<double>(&(*list)[5]);

      if (pointer && event && x && y && size && pressure && view) {
        view->setPointerUpdate(*pointer,
          static_cast<flutter_inappwebview_plugin::InAppWebViewPointerEventKind>(*event),
          *x, *y, *size, *pressure);
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }

    // setScrollDelta: [double dx, double dy] or [double dx, double dy, bool ctrlKey]
    if (method_name.compare(kMethodSetScrollDelta) == 0) {
      const auto* list =
        std::get_if<flutter::EncodableList>(method_call.arguments());
      if (list && (list->size() == 2 || list->size() == 3) && view) {
        const auto dx = std::get_if<double>(&(*list)[0]);
        const auto dy = std::get_if<double>(&(*list)[1]);
        const auto ctrlKey =
          list->size() == 3 ? std::get_if<bool>(&(*list)[2]) : nullptr;
        if (dx && dy && (list->size() == 2 || ctrlKey != nullptr)) {
          view->setScrollDelta(*dx, *dy, ctrlKey != nullptr && *ctrlKey);
          return result->Success();
        }
      }
      return result->Error(kErrorInvalidArgs);
    }

    // setPointerButton: {"button": int, "isDown": bool}
    if (method_name.compare(kMethodSetPointerButton) == 0) {
      const auto& map = std::get<flutter::EncodableMap>(*method_call.arguments());

      const auto kind = map.find(flutter::EncodableValue("kind"));
      const auto button = map.find(flutter::EncodableValue("button"));
      if (kind != map.end() && button != map.end()) {
        const auto kindValue = std::get_if<int32_t>(&kind->second);
        const auto buttonValue = std::get_if<int32_t>(&button->second);
        if (kindValue && buttonValue && view) {
          view->setPointerButtonState(
            static_cast<InAppWebViewPointerEventKind>(*kindValue),
            static_cast<InAppWebViewPointerButton>(*buttonValue));
          return result->Success();
        }
      }
      return result->Error(kErrorInvalidArgs);
    }

    // setSize: [double width, double height, double scale_factor]
    if (method_name.compare(kMethodSetSize) == 0) {
      auto size = GetPointAndScaleFactorFromArgs(method_call.arguments());
      if (size && view) {
        const auto [width, height, scale_factor] = size.value();

        view->setSurfaceSize(static_cast<size_t>(width),
          static_cast<size_t>(height),
          static_cast<float>(scale_factor));

        if (texture_bridge_) {
          const auto pixels = view->surfaceSize();
          texture_bridge_->NotifySurfaceSizeChanged({pixels.cx, pixels.cy});
          texture_bridge_->Start();
        }
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }
    else if (method_name.compare(kMethodSetPosition) == 0) {
      auto position = GetPointAndScaleFactorFromArgs(method_call.arguments());
      if (position && view) {
        const auto [x, y, scale_factor] = position.value();

        view->setPosition(static_cast<size_t>(x),
          static_cast<size_t>(y),
          static_cast<float>(scale_factor));

        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }
    else if (method_name.compare(kMethodSetFpsLimit) == 0) {
      if (const auto value = std::get_if<int32_t>(method_call.arguments())) {
        if (texture_bridge_) {
          texture_bridge_->SetFpsLimit(*value == 0 ? std::nullopt
            : std::make_optional(*value));
        }
        return result->Success();
      }
    }
    else if (method_name.compare(kMethodSetHostWindowHidden) == 0) {
      const auto hidden = std::get_if<bool>(method_call.arguments());
      if (hidden && view) {
        view->setHostWindowHidden(*hidden);
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }
    // setHostWindowClip: Int32List [left, top, right, bottom, ...] in physical
    // pixels of the host window; the window stays visible outside them.
    else if (method_name.compare(kMethodSetHostWindowClip) == 0) {
      const auto values = std::get_if<std::vector<int32_t>>(method_call.arguments());
      if (values && view && values->size() % 4 == 0) {
        std::vector<RECT> rects;
        for (size_t i = 0; i < values->size(); i += 4) {
          rects.push_back({ (*values)[i], (*values)[i + 1], (*values)[i + 2], (*values)[i + 3] });
        }
        view->setHostWindowClip(std::move(rects));
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }
    // captureHostWindowPreview -> base64 JPEG or null, drawn by Flutter under
    // the host window while Flutter content covers it.
    else if (method_name.compare(kMethodCaptureHostWindowPreview) == 0) {
      if (view) {
        auto shared_result = std::shared_ptr<flutter::MethodResult<flutter::EncodableValue>>(std::move(result));
        // JPEG keeps a full-screen capture small enough to decode in time.
        auto config = std::make_shared<ScreenshotConfiguration>(CompressFormat::jpeg, 70, std::nullopt);
        view->takeScreenshot(std::move(config), [shared_result](const std::optional<std::string> data)
          {
            shared_result->Success(data ? flutter::EncodableValue(*data) : flutter::EncodableValue());
          });
        return;
      }
      return result->Error(kErrorInvalidArgs);
    }
    else if (method_name.compare(kMethodRequestFocus) == 0) {
      if (view) {
        view->requestFocus();
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }
    // requestFocusIfNeeded -> bool: whether MoveFocus was sent. Skipped while
    // the WebView's input window already holds the Win32 focus.
    else if (method_name.compare(kMethodRequestFocusIfNeeded) == 0) {
      if (view) {
        return result->Success(flutter::EncodableValue(view->requestFocusIfNeeded()));
      }
      return result->Error(kErrorInvalidArgs);
    }
    // setFlutterViewId: int viewId - the widget moved to another Flutter view.
    else if (method_name.compare(kMethodSetFlutterViewId) == 0) {
      const auto args = method_call.arguments();
      if (view && flutterViewResolver_ && args &&
        (std::holds_alternative<int32_t>(*args) || std::holds_alternative<int64_t>(*args))) {
        const auto flutterViewHwnd = flutterViewResolver_(args->LongValue());
        if (!flutterViewHwnd) {
          return result->Error(kErrorInvalidArgs, "Unknown Flutter view id");
        }
        view->reparent(flutterViewHwnd);
        hwnd_ = view->hostWindow();
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }
    else if (method_name.compare(kMethodClearFocus) == 0) {
      if (view) {
        view->clearFocus();
        return result->Success();
      }
      return result->Error(kErrorInvalidArgs);
    }

    result->NotImplemented();
  }
}