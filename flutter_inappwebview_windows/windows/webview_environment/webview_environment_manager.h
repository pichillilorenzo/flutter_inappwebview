#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_WEBVIEW_ENVIRONMENT_MANAGER_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_WEBVIEW_ENVIRONMENT_MANAGER_H_

#include <flutter/method_channel.h>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <winrt/base.h>

#include "../flutter_inappwebview_windows_plugin.h"
#include "../types/channel_delegate.h"
#include "webview_environment.h"

namespace flutter_inappwebview_plugin
{
  class WebViewEnvironmentManager : public ChannelDelegate
  {
  public:
    static inline const wchar_t* CLASS_NAME = L"WebViewEnvironmentManager";
    static inline const std::string METHOD_CHANNEL_NAME = "com.pichillilorenzo/flutter_webview_environment";

    const FlutterInappwebviewWindowsPlugin* plugin;
    std::map<std::string, std::unique_ptr<WebViewEnvironment>> webViewEnvironments;

    WebViewEnvironmentManager(const FlutterInappwebviewWindowsPlugin* plugin);
    ~WebViewEnvironmentManager();

    void HandleMethodCall(
      const flutter::MethodCall<flutter::EncodableValue>& method_call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

    void createWebViewEnvironment(const std::string& id, std::unique_ptr<WebViewEnvironmentSettings> settings, std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
    // Gives the default environment only if it was created with the current proxy settings.
    // While it is being created or replaced after a proxy change, the request waits for that to finish.
    void createOrGetDefaultWebViewEnvironment(const std::function<void(WebViewEnvironment*)> completionHandler);
    // Brings the default environment in line with the current ProxyManager settings.
    // A running environment with other proxy args is replaced only after its browser
    // process exits; on timeout it stays in use and completionHandler gets an error,
    // so the caller restores its previous settings.
    void applyProxyToDefaultEnvironment(const std::function<void(const std::optional<std::string>& error)> completionHandler);
    HWND getHWND()
    {
      return hwnd_;
    }

    static std::optional<std::string> getAvailableVersion(std::optional<std::string> browserExecutableFolder);
    static std::optional<int> compareBrowserVersions(std::string version1, std::string version2);
  private:
    static constexpr uint32_t PROXY_CHANGE_TIMEOUT_MS = 5000;

    std::unique_ptr<WebViewEnvironment> defaultEnvironment_;
    std::unique_ptr<WebViewEnvironment> retiringEnvironment_;
    std::function<void(const std::optional<std::string>&)> pendingProxyChange_;
    UINT_PTR proxyChangeTimer_ = 0;
    std::vector<std::function<void(WebViewEnvironment*)>> waitingForDefaultEnvironment_;
    // Kept until the plugin goes away: async cookie and process-info callbacks hold raw pointers to them.
    std::vector<std::unique_ptr<WebViewEnvironment>> releasedEnvironments_;
    WNDCLASS windowClass_ = {};
    HWND hwnd_ = nullptr;

    std::pair<std::optional<std::string>, std::optional<std::string>> currentProxyArgs() const;
    void releaseEnvironment(std::unique_ptr<WebViewEnvironment> environment);
    void completeProxyChange(const std::optional<std::string>& error);
    void answerWaitingRequests();
  };
}
#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_WEBVIEW_ENVIRONMENT_MANAGER_H_