#include <DispatcherQueue.h>
#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>

#include "../in_app_webview/in_app_webview_settings.h"
#include "../proxy_manager.h"
#include "../utils/flutter.h"
#include "../utils/log.h"
#include "../utils/string.h"
#include "../utils/timer.h"
#include "../utils/vector.h"
#include "webview_environment_manager.h"

namespace flutter_inappwebview_plugin
{
  WebViewEnvironmentManager::WebViewEnvironmentManager(const FlutterInappwebviewWindowsPlugin* plugin)
    : plugin(plugin),
    ChannelDelegate(plugin->registrar->messenger(), WebViewEnvironmentManager::METHOD_CHANNEL_NAME)
  {
    windowClass_.lpszClassName = WebViewEnvironmentManager::CLASS_NAME;
    windowClass_.lpfnWndProc = &DefWindowProc;

    RegisterClass(&windowClass_);

    hwnd_ = CreateWindowEx(0, windowClass_.lpszClassName, L"", 0, 0,
      0, 0, 0,
      plugin->registrar->GetView()->GetNativeWindow(),
      nullptr,
      windowClass_.hInstance, nullptr);
  }

  void WebViewEnvironmentManager::HandleMethodCall(const flutter::MethodCall<flutter::EncodableValue>& method_call,
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result)
  {
    auto* arguments = std::get_if<flutter::EncodableMap>(method_call.arguments());
    auto& methodName = method_call.method_name();

    if (string_equals(methodName, "create")) {
      auto id = get_fl_map_value<std::string>(*arguments, "id");
      auto settingsMap = get_optional_fl_map_value<flutter::EncodableMap>(*arguments, "settings");
      auto settings = settingsMap.has_value() ? std::make_unique<WebViewEnvironmentSettings>(settingsMap.value()) : nullptr;
      createWebViewEnvironment(id, std::move(settings), std::move(result));
    }
    else if (string_equals(methodName, "getAvailableVersion")) {
      auto browserExecutableFolder = get_optional_fl_map_value<std::string>(*arguments, "browserExecutableFolder");
      result->Success(make_fl_value(getAvailableVersion(browserExecutableFolder)));
    }
    else if (string_equals(methodName, "compareBrowserVersions")) {
      auto version1 = get_fl_map_value<std::string>(*arguments, "version1");
      auto version2 = get_fl_map_value<std::string>(*arguments, "version2");
      result->Success(make_fl_value(compareBrowserVersions(version1, version2)));
    }
    else {
      result->NotImplemented();
    }
  }

  void WebViewEnvironmentManager::createWebViewEnvironment(const std::string& id, std::unique_ptr<WebViewEnvironmentSettings> settings, std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result)
  {
    auto result_ = std::shared_ptr<flutter::MethodResult<flutter::EncodableValue>>(std::move(result));

    auto webViewEnvironment = std::make_unique<WebViewEnvironment>(plugin, id);
    webViewEnvironment->create(std::move(settings),
      [this, id, result_](HRESULT errorCode)
      {
        if (succeededOrLog(errorCode)) {
          result_->Success(true);
        }
        else {
          result_->Error("0", "Cannot create WebViewEnvironment: " + getHRMessage(errorCode));
          if (map_contains(webViewEnvironments, id)) {
            webViewEnvironments.erase(id);
          }
        }
      });
    webViewEnvironments.insert({ id, std::move(webViewEnvironment) });
  }

  void WebViewEnvironmentManager::createOrGetDefaultWebViewEnvironment(const std::function<void(WebViewEnvironment*)> completionHandler)
  {
    // The default environment is being created or replaced after a proxy change: answer once it is ready.
    if (retiringEnvironment_ || (defaultEnvironment_ && !defaultEnvironment_->getEnvironment())) {
      waitingForDefaultEnvironment_.push_back(completionHandler);
      return;
    }

    if (defaultEnvironment_) {
      auto [proxyServer, proxyBypassList] = currentProxyArgs();
      if (defaultEnvironment_->hasProxyArgs(proxyServer, proxyBypassList)) {
        if (completionHandler) {
          completionHandler(defaultEnvironment_.get());
        }
        return;
      }
      // Proxy changes keep this from happening; still never hand out an environment with stale proxy args.
      if (defaultEnvironment_->isBrowserProcessRunning()) {
        debugLog("WebViewEnvironmentManager: the default environment has stale proxy args and is still running");
        if (completionHandler) {
          completionHandler(nullptr);
        }
        return;
      }
      releaseEnvironment(std::move(defaultEnvironment_));
    }

    defaultEnvironment_ = std::make_unique<WebViewEnvironment>(plugin, "-1");
    defaultEnvironment_->create(nullptr, [this, completionHandler](HRESULT errorCode)
      {
        auto created = succeededOrLog(errorCode);
        if (!created) {
          releaseEnvironment(std::move(defaultEnvironment_));
        }
        if (completionHandler) {
          completionHandler(created ? defaultEnvironment_.get() : nullptr);
        }
        answerWaitingRequests();
      });
  }

  void WebViewEnvironmentManager::applyProxyToDefaultEnvironment(const std::function<void(const std::optional<std::string>& error)> completionHandler)
  {
    if (pendingProxyChange_) {
      completionHandler("A proxy change is already in progress");
      return;
    }

    auto [proxyServer, proxyBypassList] = currentProxyArgs();
    if (!defaultEnvironment_ || defaultEnvironment_->hasProxyArgs(proxyServer, proxyBypassList)) {
      completionHandler(std::nullopt);
      return;
    }
    if (!defaultEnvironment_->getEnvironment()) {
      completionHandler("The default WebView2 environment is still being created");
      return;
    }
    if (!defaultEnvironment_->isBrowserProcessRunning()) {
      releaseEnvironment(std::move(defaultEnvironment_));
      completionHandler(std::nullopt);
      return;
    }
    if (!defaultEnvironment_->canObserveBrowserProcessExit()) {
      completionHandler("The WebView2 runtime cannot report browser process exit, close all WebViews and restart the app");
      return;
    }

    // WebView2 refuses another environment with different browser arguments while
    // this browser process runs (ERROR_INVALID_STATE), so wait until it exits.
    retiringEnvironment_ = std::move(defaultEnvironment_);
    pendingProxyChange_ = completionHandler;
    auto retiring = retiringEnvironment_.get();
    retiring->onBrowserProcessExited = [this, retiring]()
      {
        if (retiringEnvironment_.get() != retiring) {
          return;
        }
        Timer::clearTimeout(proxyChangeTimer_);
        proxyChangeTimer_ = 0;
        releaseEnvironment(std::move(retiringEnvironment_));
        completeProxyChange(std::nullopt);
      };
    proxyChangeTimer_ = Timer::setTimeout([this]()
      {
        proxyChangeTimer_ = 0;
        if (!retiringEnvironment_) {
          return;
        }
        // The old browser process is still running (another WebView is open): keep using it.
        defaultEnvironment_ = std::move(retiringEnvironment_);
        completeProxyChange("Timed out waiting for WebViews with the previous proxy to close");
      }, PROXY_CHANGE_TIMEOUT_MS);
  }

  std::pair<std::optional<std::string>, std::optional<std::string>> WebViewEnvironmentManager::currentProxyArgs() const
  {
    if (!plugin->proxyManager) {
      return { std::nullopt, std::nullopt };
    }
    return { plugin->proxyManager->getProxyServerArg(), plugin->proxyManager->getProxyBypassListArg() };
  }

  void WebViewEnvironmentManager::completeProxyChange(const std::optional<std::string>& error)
  {
    // The caller restores its previous proxy args on error before waiting requests are answered.
    auto completionHandler = std::move(pendingProxyChange_);
    pendingProxyChange_ = nullptr;
    if (completionHandler) {
      completionHandler(error);
    }
    answerWaitingRequests();
  }

  void WebViewEnvironmentManager::answerWaitingRequests()
  {
    auto waiting = std::move(waitingForDefaultEnvironment_);
    waitingForDefaultEnvironment_.clear();
    for (const auto& completionHandler : waiting) {
      createOrGetDefaultWebViewEnvironment(completionHandler);
    }
  }

  void WebViewEnvironmentManager::releaseEnvironment(std::unique_ptr<WebViewEnvironment> environment)
  {
    releasedEnvironments_.push_back(std::move(environment));
  }

  std::optional<std::string> WebViewEnvironmentManager::getAvailableVersion(std::optional<std::string> browserExecutableFolder)
  {
    wil::unique_cotaskmem_string versionInfo;
    if (succeededOrLog(GetAvailableCoreWebView2BrowserVersionString(browserExecutableFolder.has_value() ? utf8_to_wide(browserExecutableFolder.value()).c_str() : nullptr, &versionInfo))) {
      return wide_to_utf8(versionInfo.get());
    }
    return std::nullopt;
  }

  std::optional<int> WebViewEnvironmentManager::compareBrowserVersions(std::string version1, std::string version2)
  {
    int result = 0;
    if (succeededOrLog(CompareBrowserVersions(utf8_to_wide(version1).c_str(), utf8_to_wide(version2).c_str(), &result))) {
      return result;
    }
    return std::nullopt;
  }

  WebViewEnvironmentManager::~WebViewEnvironmentManager()
  {
    debugLog("dealloc WebViewEnvironmentManager");
    Timer::clearTimeout(proxyChangeTimer_);
    pendingProxyChange_ = nullptr;
    waitingForDefaultEnvironment_.clear();
    webViewEnvironments.clear();
    defaultEnvironment_ = nullptr;
    retiringEnvironment_ = nullptr;
    releasedEnvironments_.clear();
    plugin = nullptr;
    if (hwnd_) {
      DestroyWindow(hwnd_);
    }
  }
}