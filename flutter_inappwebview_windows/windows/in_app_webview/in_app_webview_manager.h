#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_IN_APP_WEBVIEW_MANAGER_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_IN_APP_WEBVIEW_MANAGER_H_

#include <flutter/method_channel.h>
#include <flutter/standard_message_codec.h>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <wil/com.h>
#include <winrt/base.h>

#include "../custom_platform_view/background_probe.h"
#include "../custom_platform_view/custom_platform_view.h"
#include "../custom_platform_view/graphics_context.h"
#include "../custom_platform_view/util/rohelper.h"
#include "../flutter_inappwebview_windows_plugin.h"
#include "../types/channel_delegate.h"
#include "../types/lifetime_token.h"
#include "../types/new_window_requested_args.h"
#include "../types/pending_resource_creation.h"
#include "windows.ui.composition.h"

namespace flutter_inappwebview_plugin
{
  class InAppWebViewManager : public ChannelDelegate
  {
  public:
    static inline const std::string METHOD_CHANNEL_NAME = "com.pichillilorenzo/flutter_inappwebview_manager";

    const FlutterInappwebviewWindowsPlugin* plugin;
    std::map<uint64_t, std::unique_ptr<CustomPlatformView>> webViews;
    std::map<std::string, std::unique_ptr<CustomPlatformView>> keepAliveWebViews;
    std::map<int64_t, std::shared_ptr<NewWindowRequestedArgs>> windowWebViews;
    int64_t windowAutoincrementId = 0;

    // Composition resources are created on first use, on the calling (UI) thread.
    bool isSupported()
    {
      ensureCompositionResources();
      return valid_;
    }
    GraphicsContext* graphics_context()
    {
      ensureCompositionResources();
      return graphics_context_;
    };
    winrt::com_ptr<ABI::Windows::UI::Composition::ICompositor> compositor()
    {
      ensureCompositionResources();
      winrt::com_ptr<ABI::Windows::UI::Composition::ICompositor> compositor;
      if (compositor_) {
        compositor.copy_from(compositor_);
      }
      return compositor;
    }

    InAppWebViewManager(const FlutterInappwebviewWindowsPlugin* plugin);
    ~InAppWebViewManager();
    std::weak_ptr<void> aliveToken() const { return alive_.weak(); }

    void HandleMethodCall(
      const flutter::MethodCall<flutter::EncodableValue>& method_call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

    // The top-level window moved; webviews must update popup placement.
    void notifyWindowMoved(HWND topLevelHwnd) const;
    void createInAppWebView(const flutter::EncodableMap* arguments, std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
    void disposeKeepAlive(const std::string& keepAliveId);
    void setWindowMinimized(HWND topLevelHwnd, bool minimized);
    // Parks webview hosts and drops file-drop sinks when the view is destroyed.
    void watchFlutterView(HWND flutterViewHwnd);
  private:
    struct PendingCreation
    {
      explicit PendingCreation(std::function<void(HWND)> release) : host(std::move(release)) {}
      PendingResourceCreation<HWND> host;
      std::optional<std::string> requestId;
      std::shared_ptr<flutter::MethodResult<flutter::EncodableValue>> result;
      std::shared_ptr<NewWindowRequestedArgs> windowRequest;
    };

    inline static rx::RoHelper* rohelper_ = nullptr;
    inline static ABI::Windows::System::IDispatcherQueueController* dispatcher_queue_controller_ = nullptr;
    inline static GraphicsContext* graphics_context_ = nullptr;
    inline static ABI::Windows::UI::Composition::ICompositor* compositor_ = nullptr;
    WNDCLASS windowClass_ = {};
    std::set<HWND> watchedFlutterViews_;
    std::set<HWND> pendingWebViewHosts_;
    std::set<std::shared_ptr<PendingCreation>> pendingCreations_;
    std::map<HWND, bool> windowMinimizedStates_;
    HWND parkingWindow_ = nullptr;
    LifetimeToken alive_;
    inline static bool valid_ = false;
    inline static bool compositionInitialized_ = false;
    // Process-wide: IsSupported can block in RPC for seconds (Otzaria/otzaria#3756).
    inline static std::unique_ptr<BackgroundProbe<bool>> captureSupportProbe_;
    // The step that left composition unavailable; new views use HWND mode.
    inline static std::string compositionUnavailableStage_;
    inline static std::size_t instance_count_ = 0;
    inline static std::mutex shared_resources_mutex_;

    static bool isTopLevelMinimized(HWND hwnd);
    static void startCaptureSupportProbe();
    static void ensureCompositionResources();
    static bool isGraphicsCaptureSessionSupported(rx::RoHelper& rohelper);
    std::function<HWND(int64_t)> flutterViewResolver();
    void onFlutterViewDestroyed(HWND flutterViewHwnd);
    HWND parkingWindow();
    static LRESULT CALLBACK FlutterViewSubclassProc(HWND hwnd, UINT message,
      WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR refData);
    HWND createHostWindow(HWND parent);
    bool cancelPendingCreation(const std::string& requestId);
    static ABI::Windows::System::IDispatcherQueueController* detachSharedResourcesForShutdown();
    static void shutdownDispatcherQueue(ABI::Windows::System::IDispatcherQueueController* dispatcherQueueController);
  };
}
#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_IN_APP_WEBVIEW_MANAGER_H_
