#include <DispatcherQueue.h>
#include <commctrl.h>
#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>
#include <algorithm>
#include <cassert>
#include <shlobj.h>
#include <windows.foundation.h>
#include <windows.graphics.capture.h>

#include "../in_app_webview/in_app_webview_settings.h"
#include "../plugin_scripts_js/javascript_bridge_js.h"
#include "../types/url_request.h"
#include "../types/user_script.h"
#include "../utils/flutter.h"
#include "../utils/flutter_view_hwnd.h"
#include "../file_drop/file_drop_manager.h"
#include "../utils/log.h"
#include "../utils/string.h"
#include "../utils/vector.h"
#include "../webview_environment/webview_environment_manager.h"
#include "in_app_webview_manager.h"
#include "../custom_platform_view/module_probe_launcher.h"

#pragma comment(lib, "Comctl32.lib")

namespace flutter_inappwebview_plugin
{
  namespace
  {
    constexpr UINT_PTR kFlutterViewSubclassId = 0x49415756;

    // Test hook: hosts every new InAppWebView in its child HWND.
    bool isHwndModeForced()
    {
      wchar_t value[2] = {};
      return GetEnvironmentVariableW(L"FLUTTER_INAPPWEBVIEW_WINDOWS_FORCE_HWND", value, 2) == 1 &&
        value[0] == L'1';
    }
  }

  InAppWebViewManager::InAppWebViewManager(const FlutterInappwebviewWindowsPlugin* plugin)
    : plugin(plugin),
    ChannelDelegate(plugin->registrar->messenger(), InAppWebViewManager::METHOD_CHANNEL_NAME)
  {
    {
      const std::lock_guard<std::mutex> lock(shared_resources_mutex_);
      ++instance_count_;

      if (!isHwndModeForced()) {
        startCaptureSupportProbe();
      }
    }

    windowClass_.lpszClassName = CustomPlatformView::CLASS_NAME;
    windowClass_.lpfnWndProc = &DefWindowProc;
    windowClass_.style |= CS_NOCLOSE;

    RegisterClass(&windowClass_);
  }

  void InAppWebViewManager::HandleMethodCall(const flutter::MethodCall<flutter::EncodableValue>& method_call,
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result)
  {
    auto* arguments = std::get_if<flutter::EncodableMap>(method_call.arguments());
    auto& methodName = method_call.method_name();

    if (string_equals(methodName, "createInAppWebView")) {
      createInAppWebView(arguments, std::move(result));
    }
    else if (string_equals(methodName, "cancelInAppWebViewCreation")) {
      const auto alive = alive_.weak();
      const auto requestId = arguments
        ? get_optional_fl_map_value<std::string>(*arguments, "creationRequestId") : std::nullopt;
      const bool cancelled = requestId && cancelPendingCreation(*requestId);
      if (!alive.expired()) {
        result->Success(flutter::EncodableValue(cancelled));
      }
    }
    else if (string_equals(methodName, "dispose")) {
      auto id = get_fl_map_value<int64_t>(*arguments, "id");
      if (map_contains(webViews, (uint64_t)id)) {
        auto platformView = webViews.at(id).get();
        if (platformView) {
          platformView->UnregisterMethodCallHandler();
        }
        webViews.erase(id);
      }
      result->Success();
    }
    else if (string_equals(methodName, "disposeKeepAlive")) {
      auto keepAliveId = get_fl_map_value<std::string>(*arguments, "keepAliveId");
      disposeKeepAlive(keepAliveId);
      result->Success();
    }
    else if (string_equals(methodName, "setJavaScriptBridgeName")) {
      auto bridgeName = get_fl_map_value<std::string>(*arguments, "bridgeName");
      JavaScriptBridgeJS::set_JAVASCRIPT_BRIDGE_NAME(bridgeName);
      result->Success();
    }
    else if (string_equals(methodName, "getJavaScriptBridgeName")) {
      result->Success(JavaScriptBridgeJS::get_JAVASCRIPT_BRIDGE_NAME());
    }
    else {
      result->NotImplemented();
    }
  }

  namespace
  {
    flutter::EncodableValue creationResult(const int64_t id, const bool hostedInWindow,
      const std::string& fallbackStage, const HRESULT fallbackHr)
    {
      flutter::EncodableMap result = {
        { flutter::EncodableValue("id"), flutter::EncodableValue(id) },
        { flutter::EncodableValue("renderMode"), flutter::EncodableValue(hostedInWindow ? "hwnd" : "composition") },
      };
      if (!fallbackStage.empty()) {
        result.insert({ flutter::EncodableValue("fallbackStage"), flutter::EncodableValue(fallbackStage) });
        result.insert({ flutter::EncodableValue("fallbackHresult"), flutter::EncodableValue(static_cast<int64_t>(fallbackHr)) });
      }
      return flutter::EncodableValue(result);
    }
  }

  HWND InAppWebViewManager::createHostWindow(const HWND parent)
  {
    if (!IsWindow(parent)) return nullptr;
    const auto alive = alive_.weak();
    RECT bounds = {};
    GetClientRect(parent, &bounds);
    const DWORD windowStyle = WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
    const auto hwnd = CreateWindowEx(0, windowClass_.lpszClassName, L"", windowStyle, 0,
      0, bounds.right - bounds.left, bounds.bottom - bounds.top, parent,
      nullptr, windowClass_.hInstance, nullptr);
    if (alive.expired()) {
      if (hwnd) DestroyWindow(hwnd);
      return nullptr;
    }
    if (hwnd) pendingWebViewHosts_.insert(hwnd);
    return hwnd;
  }

  bool InAppWebViewManager::cancelPendingCreation(const std::string& requestId)
  {
    const auto it = std::find_if(pendingCreations_.begin(), pendingCreations_.end(),
      [&requestId](const auto& creation) { return creation->requestId == requestId; });
    if (it == pendingCreations_.end() || !(*it)->host.pending()) {
      return false;
    }
    const auto alive = alive_.weak();
    const auto creation = *it;
    pendingCreations_.erase(it);
    auto result = std::move(creation->result);
    auto windowRequest = std::move(creation->windowRequest);
    const bool cancelled = creation->host.cancel();
    if (windowRequest) {
      windowRequest->complete();
    }
    if (!alive.expired() && result) {
      result->Error("WEBVIEW_CREATION_CANCELLED", "InAppWebView creation was cancelled.");
    }
    return cancelled;
  }

  void InAppWebViewManager::createInAppWebView(const flutter::EncodableMap* arguments, std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result)
  {
    auto result_ = std::shared_ptr<flutter::MethodResult<flutter::EncodableValue>>(std::move(result));

    if (!plugin || alive_.expired()) {
      result_->Error("0", "Cannot create the InAppWebView instance!");
      return;
    }

    auto settingsMap = get_fl_map_value<flutter::EncodableMap>(*arguments, "initialSettings");
    auto urlRequestMap = get_optional_fl_map_value<flutter::EncodableMap>(*arguments, "initialUrlRequest");
    auto initialFile = get_optional_fl_map_value<std::string>(*arguments, "initialFile");
    auto initialDataMap = get_optional_fl_map_value<flutter::EncodableMap>(*arguments, "initialData");
    auto initialUserScriptList = get_optional_fl_map_value<flutter::EncodableList>(*arguments, "initialUserScripts");
    auto hasConsoleMessageListener = get_optional_fl_map_value<bool>(*arguments, "hasConsoleMessageListener").value_or(true);
    auto webViewEnvironmentId = get_optional_fl_map_value<std::string>(*arguments, "webViewEnvironmentId");
    auto keepAliveId = get_optional_fl_map_value<std::string>(*arguments, "keepAliveId");
    auto windowId = get_optional_fl_map_value<int64_t>(*arguments, "windowId");
    const auto requestId = get_optional_fl_map_value<std::string>(*arguments, "creationRequestId");
    if (requestId && std::any_of(pendingCreations_.begin(), pendingCreations_.end(),
      [&requestId](const auto& creation) { return creation->requestId == requestId; })) {
      result_->Error("0", "An InAppWebView creation already uses this request ID.");
      return;
    }

    const auto flutterViewId = get_optional_fl_map_value<int64_t>(*arguments, "flutterViewId");
    const auto flutterViewHwnd = ResolveFlutterViewHwnd(plugin->registrar, flutterViewId);
    if (!flutterViewHwnd) {
      result_->Error("0", "Cannot create the InAppWebView instance! No Flutter view.");
      return;
    }
    watchFlutterView(flutterViewHwnd);

    if (keepAliveId.has_value() && map_contains(keepAliveWebViews, keepAliveId.value())) {
      // The old wrapper must detach its visibility and cursor callbacks
      // before reparenting can dispatch events for this retained WebView.
      auto webView = keepAliveWebViews.at(keepAliveId.value())->view;
      keepAliveWebViews.erase(keepAliveId.value());
      webView->setHasConsoleMessageListener(hasConsoleMessageListener);
      webView->reparent(flutterViewHwnd);
      const auto hostHwnd = webView->hostWindow();
      const bool hostedInWindow = webView->isHostedInWindow();
      auto customPlatformView = std::make_unique<CustomPlatformView>(plugin->registrar->messenger(),
        plugin->registrar->texture_registrar(),
        hostedInWindow ? nullptr : graphics_context(),
        hostHwnd,
        std::move(webView),
        flutterViewResolver());
      auto textureId = customPlatformView->texture_id();
      keepAliveWebViews.insert({ keepAliveId.value(), std::move(customPlatformView) });
      result_->Success(creationResult(textureId, hostedInWindow, "", S_OK));
      return;
    }

    const auto alive = alive_.weak();
    const auto creation = std::make_shared<PendingCreation>([this, alive](HWND host) {
      if (!alive.expired()) {
        pendingWebViewHosts_.erase(host);
        DestroyWindow(host);
      }
    });
    creation->result = std::move(result_);
    creation->requestId = requestId;
    if (windowId && map_contains(windowWebViews, *windowId)) {
      creation->windowRequest = std::move(windowWebViews.at(*windowId));
      windowWebViews.erase(*windowId);
    }
    pendingCreations_.insert(creation);
    const auto cancelled = [alive, creation]() { return alive.expired() || !creation->host.pending(); };
    const auto fail = [this, alive, creation, cancelled](const std::string& message) {
      if (cancelled()) return;
      pendingCreations_.erase(creation);
      auto reply = std::move(creation->result);
      auto windowRequest = std::move(creation->windowRequest);
      creation->host.complete();
      if (windowRequest) windowRequest->complete();
      if (!alive.expired() && reply) reply->Error("0", message);
    };
    const auto createHost = [this, creation, cancelled](HWND parent) -> HWND {
      if (cancelled()) return nullptr;
      const auto host = createHostWindow(parent);
      return creation->host.attach(host) ? host : nullptr;
    };
    const auto hwnd = createHost(flutterViewHwnd);
    if (!hwnd) {
      fail("Cannot create the InAppWebView host window!");
      return;
    }

    auto initialSettings = std::make_shared<InAppWebViewSettings>(settingsMap);
    const auto creationParams = [initialSettings, initialUserScriptList, hasConsoleMessageListener]()
      {
        std::optional<std::vector<std::shared_ptr<UserScript>>> initialUserScripts = initialUserScriptList.has_value() ?
          functional_map(initialUserScriptList.value(), [](const flutter::EncodableValue& map) { return std::make_shared<UserScript>(std::get<flutter::EncodableMap>(map)); }) :
          std::optional<std::vector<std::shared_ptr<UserScript>>>{};

        return InAppWebViewCreationParams{ "", initialSettings, initialUserScripts, hasConsoleMessageListener };
      };
    // Looked up per attempt: the environment may be disposed between them.
    const auto environment = [this, webViewEnvironmentId]() -> WebViewEnvironment*
      {
        return plugin && webViewEnvironmentId.has_value() && map_contains(plugin->webViewEnvironmentManager->webViewEnvironments, webViewEnvironmentId.value())
          ? plugin->webViewEnvironmentManager->webViewEnvironments.at(webViewEnvironmentId.value()).get() : nullptr;
      };

    const auto finish = [=](std::unique_ptr<InAppWebView> inAppWebView, const HWND hostWindow,
      const std::string& fallbackStage, const HRESULT fallbackHr)
      {
        if (cancelled()) return;
        pendingCreations_.erase(creation);
        auto reply = std::move(creation->result);
        auto windowRequest = std::move(creation->windowRequest);
        PendingResourceCreation<std::shared_ptr<NewWindowRequestedArgs>> windowRequestCleanup(
          [](const auto& request) { request->complete(); });
        windowRequestCleanup.attach(windowRequest);
        // Commit before calls into COM: a later dispose uses the completed ID.
        creation->host.complete();
        inAppWebView->setHostWindowMinimized(
          GetParent(hostWindow) == parkingWindow_ || isTopLevelMinimized(hostWindow));
        if (alive.expired()) return;
        std::optional<std::shared_ptr<URLRequest>> urlRequest = urlRequestMap.has_value() ? std::make_shared<URLRequest>(urlRequestMap.value()) : std::optional<std::shared_ptr<URLRequest>>{};
        if (urlRequest.has_value()) {
          inAppWebView->loadUrl(urlRequest.value());
        }
        else if (initialFile.has_value()) {
          inAppWebView->loadFile(initialFile.value());
        }
        else if (initialDataMap.has_value()) {
          inAppWebView->loadData(get_fl_map_value<std::string>(initialDataMap.value(), "data"));
        }

        if (alive.expired()) return;
        if (windowRequest) {
          windowRequest->complete(inAppWebView->webView.get());
        }
        if (alive.expired()) return;

        const bool hostedInWindow = inAppWebView->isHostedInWindow();
        auto customPlatformView = std::make_unique<CustomPlatformView>(plugin->registrar->messenger(),
          plugin->registrar->texture_registrar(),
          hostedInWindow ? nullptr : graphics_context(),
          hostWindow,
          std::move(inAppWebView),
          flutterViewResolver());

        auto textureId = customPlatformView->texture_id();
        if (alive.expired()) return;

        if (keepAliveId.has_value()) {
          customPlatformView->view->initChannel(keepAliveId.value(), std::nullopt);
          if (alive.expired()) return;
          keepAliveWebViews.insert({ keepAliveId.value(), std::move(customPlatformView) });
        }
        else {
          customPlatformView->view->initChannel(textureId, std::nullopt);
          if (alive.expired()) return;
          webViews.insert({ textureId, std::move(customPlatformView) });
        }
        if (!alive.expired() && reply) {
          reply->Success(creationResult(textureId, hostedInWindow, fallbackStage, fallbackHr));
        }
      };

    // HWND mode: a regular windowed controller renders into |hostWindow|.
    const auto createInWindow = [=](const HWND hostWindow,
      const std::string& fallbackStage, const HRESULT fallbackHr)
      {
        if (cancelled()) return;
        if (!IsWindow(hostWindow)) {
          fail("Cannot create the InAppWebView host window!");
          return;
        }
        auto windowedFailureStage = std::make_shared<std::string>();
        InAppWebView::createInAppWebViewEnv(hostWindow, false, environment(), initialSettings,
          [=](HRESULT errorCode,
            wil::com_ptr<ICoreWebView2Environment> webViewEnv,
            wil::com_ptr<ICoreWebView2Controller> webViewController,
            wil::com_ptr<ICoreWebView2CompositionController>)
          {
            if (cancelled()) {
              if (webViewController) {
                failedLog(webViewController->Close());
              }
              return;
            }
            std::unique_ptr<InAppWebView> inAppWebView;
            if (plugin && webViewEnv && webViewController && IsWindow(hostWindow)) {
              const auto ownedHost = creation->host.take(hostWindow);
              if (!ownedHost) {
                failedLog(webViewController->Close());
                return;
              }
              pendingWebViewHosts_.erase(hostWindow);
              PendingResourceCreation<HWND> handoff([](HWND host) { DestroyWindow(host); });
              handoff.attach(ownedHost);
              inAppWebView = std::make_unique<InAppWebView>(plugin, creationParams(), hostWindow,
                std::move(webViewEnv), std::move(webViewController), nullptr,
                GetParent(hostWindow) == parkingWindow_ || isTopLevelMinimized(hostWindow));
              inAppWebView->setHostWindow(hostWindow);
              handoff.take(hostWindow);
            }
            if (cancelled()) return;
            if (!inAppWebView || !inAppWebView->webView) {
              if (webViewController) {
                failedLog(webViewController->Close());
              }
              const std::string stage = windowedFailureStage->empty() ? "" : *windowedFailureStage + ", ";
              inAppWebView.reset();
              fail("Cannot create the InAppWebView instance (" + stage + "HWND fallback after " +
                fallbackStage + " HRESULT " + getHRErrorString(fallbackHr) + ")! HRESULT " + getHRErrorString(errorCode));
              return;
            }
            finish(std::move(inAppWebView), hostWindow, fallbackStage, fallbackHr);
          },
          windowedFailureStage, cancelled);
      };

    if (isHwndModeForced()) {
      createInWindow(hwnd, "forced", S_OK);
      return;
    }
    if (!isSupported()) {
      createInWindow(hwnd, compositionUnavailableStage_, HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
      return;
    }

    auto failureStage = std::make_shared<std::string>();

    InAppWebView::createInAppWebViewEnv(hwnd, true, environment(), initialSettings,
      [=](HRESULT errorCode,
        wil::com_ptr<ICoreWebView2Environment> webViewEnv,
        wil::com_ptr<ICoreWebView2Controller> webViewController,
        wil::com_ptr<ICoreWebView2CompositionController> webViewCompositionController)
      {
        if (cancelled()) {
          if (webViewController) {
            failedLog(webViewController->Close());
          }
          return;
        }
        if (plugin && webViewEnv && webViewController && webViewCompositionController && IsWindow(hwnd)) {
          const auto ownedHost = creation->host.take(hwnd);
          if (!ownedHost) {
            failedLog(webViewController->Close());
            return;
          }
          pendingWebViewHosts_.erase(hwnd);
          PendingResourceCreation<HWND> handoff([](HWND host) { DestroyWindow(host); });
          handoff.attach(ownedHost);
          auto inAppWebView = std::make_unique<InAppWebView>(plugin, creationParams(), hwnd,
            std::move(webViewEnv), std::move(webViewController),
            std::move(webViewCompositionController),
            GetParent(hwnd) == parkingWindow_ || isTopLevelMinimized(hwnd));
          handoff.take(hwnd);
          if (cancelled()) return;
          if (!inAppWebView->webView) {
            inAppWebView.reset();
            fail("Cannot create the InAppWebView surface!");
            return;
          }

          const char* captureStage = "createSurface";
          const HRESULT captureHr = inAppWebView->surface()
            ? TextureBridge::ProbeCapture(graphics_context(), inAppWebView->surface(), &captureStage)
            : E_FAIL;
          if (cancelled()) return;
          if (FAILED(captureHr)) {
            // A source view may have closed while creation was pending.
            const auto parent = GetParent(hwnd);
            inAppWebView.reset();
            if (!cancelled()) {
              createInWindow(createHost(parent), captureStage, captureHr);
            }
            return;
          }
          finish(std::move(inAppWebView), hwnd, "", S_OK);
        }
        else if (plugin && failureStage->find("CompositionController") != std::string::npos) {
          if (webViewController) {
            failedLog(webViewController->Close());
          }
          createInWindow(hwnd, *failureStage, errorCode);
        }
        else {
          if (webViewController) {
            failedLog(webViewController->Close());
          }
          const std::string stage = failureStage->empty() ? "" : " (" + *failureStage + ")";
          fail("Cannot create the InAppWebView instance" + stage + "! HRESULT " + getHRErrorString(errorCode));
        }
      },
      failureStage, cancelled
    );
  }

  void InAppWebViewManager::disposeKeepAlive(const std::string& keepAliveId)
  {
    if (map_contains(keepAliveWebViews, keepAliveId)) {
      auto platformView = keepAliveWebViews.at(keepAliveId).get();
      if (platformView) {
        platformView->UnregisterMethodCallHandler();
      }
      keepAliveWebViews.erase(keepAliveId);
    }
  }

  // Hide WebView2's input windows on minimize without changing the requested
  // pause state or affecting webviews hosted by other top-level windows.
  void InAppWebViewManager::setWindowMinimized(const HWND topLevelHwnd, const bool minimized)
  {
    const auto [state, firstEvent] = windowMinimizedStates_.try_emplace(topLevelHwnd, minimized);
    if (!firstEvent && state->second == minimized) return;
    state->second = minimized;

    const auto applyWindowState = [topLevelHwnd, minimized](const std::unique_ptr<CustomPlatformView>& platformView)
      {
        const auto webView = platformView ? platformView->view.get() : nullptr;
        if (webView && webView->topLevelWindow() == topLevelHwnd) {
          webView->setHostWindowMinimized(minimized);
        }
      };

    for (const auto& [id, platformView] : webViews) {
      applyWindowState(platformView);
    }
    for (const auto& [keepAliveId, platformView] : keepAliveWebViews) {
      applyWindowState(platformView);
    }
  }

  bool InAppWebViewManager::isTopLevelMinimized(const HWND hwnd)
  {
    const auto topLevel = hwnd ? GetAncestor(hwnd, GA_ROOT) : nullptr;
    return topLevel && IsIconic(topLevel);
  }

  std::function<HWND(int64_t)> InAppWebViewManager::flutterViewResolver()
  {
    return [this](int64_t flutterViewId) -> HWND
      {
        const auto flutterViewHwnd = plugin
          ? ResolveFlutterViewHwnd(plugin->registrar, flutterViewId) : nullptr;
        if (flutterViewHwnd) {
          watchFlutterView(flutterViewHwnd);
        }
        return flutterViewHwnd;
      };
  }

  // A secondary window can be destroyed synchronously while its webviews are
  // only disposed later through the channel; park their hosts so they outlive it.
  void InAppWebViewManager::watchFlutterView(const HWND flutterViewHwnd)
  {
    if (!flutterViewHwnd || watchedFlutterViews_.count(flutterViewHwnd) > 0) {
      return;
    }
    // The implicit view lives as long as the app: keep its teardown as before.
    if (plugin && flutterViewHwnd == ResolveFlutterViewHwnd(plugin->registrar, std::nullopt)) {
      return;
    }
    if (SetWindowSubclass(flutterViewHwnd, &InAppWebViewManager::FlutterViewSubclassProc,
      kFlutterViewSubclassId, reinterpret_cast<DWORD_PTR>(this))) {
      watchedFlutterViews_.insert(flutterViewHwnd);
    }
  }

  LRESULT CALLBACK InAppWebViewManager::FlutterViewSubclassProc(HWND hwnd, UINT message,
    WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR refData)
  {
    auto manager = reinterpret_cast<InAppWebViewManager*>(refData);
    if (message == WM_DESTROY && manager) {
      // Children still exist here: move the hosts out before they die with us.
      manager->onFlutterViewDestroyed(hwnd);
    }
    else if (message == WM_NCDESTROY) {
      RemoveWindowSubclass(hwnd, &InAppWebViewManager::FlutterViewSubclassProc, subclassId);
      if (manager) {
        manager->watchedFlutterViews_.erase(hwnd);
      }
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
  }

  void InAppWebViewManager::onFlutterViewDestroyed(const HWND flutterViewHwnd)
  {
    windowMinimizedStates_.erase(GetAncestor(flutterViewHwnd, GA_ROOT));
    const auto parkIfHosted = [this, flutterViewHwnd](const std::unique_ptr<CustomPlatformView>& platformView)
      {
        const auto webView = platformView ? platformView->view.get() : nullptr;
        const auto host = webView ? webView->hostWindow() : nullptr;
        if (host && GetParent(host) == flutterViewHwnd) {
          webView->park(parkingWindow());
        }
      };

    for (const auto& [id, platformView] : webViews) {
      parkIfHosted(platformView);
    }
    for (const auto& [keepAliveId, platformView] : keepAliveWebViews) {
      parkIfHosted(platformView);
    }
    if (!pendingWebViewHosts_.empty()) {
      ParkPendingWebViewHosts(pendingWebViewHosts_, flutterViewHwnd, parkingWindow());
    }
    if (plugin && plugin->fileDropManager) {
      plugin->fileDropManager->onFlutterViewDestroyed(flutterViewHwnd);
    }
  }

  HWND InAppWebViewManager::parkingWindow()
  {
    if (!parkingWindow_ || !IsWindow(parkingWindow_)) {
      // Never shown; WebView2 does not accept HWND_MESSAGE as a parent.
      parkingWindow_ = CreateWindowEx(WS_EX_TOOLWINDOW, windowClass_.lpszClassName, L"",
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, nullptr, nullptr, windowClass_.hInstance, nullptr);
    }
    return parkingWindow_;
  }

  void InAppWebViewManager::notifyWindowMoved(const HWND topLevelHwnd) const
  {
    for (const auto& [id, platformView] : webViews) {
      if (platformView && platformView->view && platformView->view->topLevelWindow() == topLevelHwnd) {
        platformView->view->notifyParentWindowMoved();
      }
    }
    for (const auto& [keepAliveId, platformView] : keepAliveWebViews) {
      if (platformView && platformView->view && platformView->view->topLevelWindow() == topLevelHwnd) {
        platformView->view->notifyParentWindowMoved();
      }
    }
  }

  void InAppWebViewManager::startCaptureSupportProbe()
  {
    // Caller holds shared_resources_mutex_. A forced-HWND registration skips
    // this entirely; removing the override later starts the probe on demand.
    if (!captureSupportProbe_) {
      captureSupportProbe_ = std::make_unique<BackgroundProbe<bool>>([]()
        {
          rx::RoHelper rohelper(RO_INIT_MULTITHREADED);
          return rohelper.WinRtAvailable() && isGraphicsCaptureSessionSupported(rohelper);
        }, ModuleProbeLauncher{});
    }
  }

  // The DispatcherQueue is bound to the calling thread, so this must run on the UI thread.
  void InAppWebViewManager::ensureCompositionResources()
  {
    const std::lock_guard<std::mutex> lock(shared_resources_mutex_);
    if (compositionInitialized_) {
      return;
    }
    startCaptureSupportProbe();
    const auto supported = captureSupportProbe_->tryGet();
    if (!supported.has_value()) {
      // Only this view falls back to HWND. Do not cache pending as unsupported:
      // a later view can initialize composition once the probe has completed.
      compositionUnavailableStage_ = "captureSupportProbePending";
      return;
    }
    compositionInitialized_ = true;
    compositionUnavailableStage_.clear();
    // Unsupported/failed probes need no UI-thread COM or graphics resources.
    if (!*supported) {
      compositionUnavailableStage_ = "isGraphicsCaptureSessionSupported";
      return;
    }
    rohelper_ = new rx::RoHelper(RO_INIT_SINGLETHREADED);

    if (rohelper_->WinRtAvailable()) {
      DispatcherQueueOptions options{ sizeof(DispatcherQueueOptions),
                                     DQTYPE_THREAD_CURRENT, DQTAT_COM_STA };

      if (FAILED(rohelper_->CreateDispatcherQueueController(
        options, &dispatcher_queue_controller_))) {
        std::cerr << "Creating DispatcherQueueController failed." << std::endl;
        compositionUnavailableStage_ = "CreateDispatcherQueueController";
      }
      else {
        graphics_context_ = new GraphicsContext(rohelper_);
        auto compositor = graphics_context_->CreateCompositor();
        compositor_ = compositor.detach();
        valid_ = graphics_context_->IsValid();
        if (!valid_) {
          compositionUnavailableStage_ = "GraphicsContext";
        }
      }
    }
    else {
      compositionUnavailableStage_ = "WinRtAvailable";
    }
  }

  bool InAppWebViewManager::isGraphicsCaptureSessionSupported(rx::RoHelper& rohelper)
  {
    HSTRING className;
    HSTRING_HEADER classNameHeader;

    if (FAILED(rohelper.GetStringReference(
      RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureSession,
      &className, &classNameHeader))) {
      return false;
    }

    ABI::Windows::Graphics::Capture::IGraphicsCaptureSessionStatics*
      capture_session_statics;
    if (FAILED(rohelper.GetActivationFactory(
      className,
      __uuidof(
        ABI::Windows::Graphics::Capture::IGraphicsCaptureSessionStatics),
      (void**)&capture_session_statics))) {
      return false;
    }

    boolean is_supported = false;
    const HRESULT hr = capture_session_statics->IsSupported(&is_supported);
    capture_session_statics->Release();
    return SUCCEEDED(hr) && is_supported;
  }

  ABI::Windows::System::IDispatcherQueueController* InAppWebViewManager::detachSharedResourcesForShutdown()
  {
    // These WinRT/Composition objects are intentionally process-lifetime
    // objects. Releasing them during Flutter engine teardown can call into
    // WinRT DLLs while they are unloading. Null the cached pointers so the
    // plugin won't use them again; the OS will reclaim them at process exit.
    valid_ = false;
    compositionInitialized_ = false;
    compositionUnavailableStage_.clear();
    const auto dispatcherQueueController = dispatcher_queue_controller_;
    dispatcher_queue_controller_ = nullptr;
    compositor_ = nullptr;
    graphics_context_ = nullptr;
    rohelper_ = nullptr;
    return dispatcherQueueController;
  }

  void InAppWebViewManager::shutdownDispatcherQueue(ABI::Windows::System::IDispatcherQueueController* dispatcherQueueController)
  {
    if (!dispatcherQueueController) {
      return;
    }

    ABI::Windows::Foundation::IAsyncAction* shutdownOperation = nullptr;
    failedLog(dispatcherQueueController->ShutdownQueueAsync(&shutdownOperation));
    // Do not release the async operation during shutdown; keep it alive for
    // the remaining process lifetime so it cannot race with queue shutdown.
    (void)shutdownOperation;
  }

  InAppWebViewManager::~InAppWebViewManager()
  {
    debugLog("dealloc InAppWebViewManager");
    alive_.expire();
    const auto pendingCreations = std::move(pendingCreations_);
    for (const auto& creation : pendingCreations) {
      creation->host.cancel();
      creation->result.reset();
    }
    for (const auto host : pendingWebViewHosts_) {
      DestroyWindow(host);
    }
    pendingWebViewHosts_.clear();
    webViews.clear();
    keepAliveWebViews.clear();
    for (const auto& creation : pendingCreations) {
      if (creation->windowRequest) creation->windowRequest->complete();
    }
    const auto windowRequests = std::move(windowWebViews);
    for (const auto& [id, request] : windowRequests) {
      request->complete();
    }
    for (const auto flutterViewHwnd : watchedFlutterViews_) {
      RemoveWindowSubclass(flutterViewHwnd, &InAppWebViewManager::FlutterViewSubclassProc, kFlutterViewSubclassId);
    }
    watchedFlutterViews_.clear();
    if (parkingWindow_) {
      DestroyWindow(parkingWindow_);
      parkingWindow_ = nullptr;
    }
    UnregisterClass(windowClass_.lpszClassName, nullptr);
    plugin = nullptr;

    ABI::Windows::System::IDispatcherQueueController* dispatcherQueueController = nullptr;
    {
      const std::lock_guard<std::mutex> lock(shared_resources_mutex_);
      assert(instance_count_ > 0);
      --instance_count_;
      if (instance_count_ == 0) {
        dispatcherQueueController = detachSharedResourcesForShutdown();
      }
    }

    shutdownDispatcherQueue(dispatcherQueueController);
  }
}
