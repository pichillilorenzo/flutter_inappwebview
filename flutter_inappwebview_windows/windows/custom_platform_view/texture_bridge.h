#pragma once

#include <windows.graphics.capture.h>
#include <wrl.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "delayed_texture_trim.h"
#include "graphics_context.h"

namespace flutter_inappwebview_plugin
{
  typedef struct {
    size_t width;
    size_t height;
  } Size;

  class TextureBridge {
  public:
    typedef std::function<void()> FrameAvailableCallback;
    typedef std::chrono::duration<double, std::milli> FrameDuration;

    TextureBridge(GraphicsContext* graphics_context,
      ABI::Windows::UI::Composition::IVisual* visual);
    virtual ~TextureBridge();

    // Opens and closes a capture session on |visual|, so a view that could
    // never be captured is found before it is handed to Flutter.
    static HRESULT ProbeCapture(const GraphicsContext* graphics_context,
                                ABI::Windows::UI::Composition::IVisual* visual,
                                const char** failed_stage);

    bool Start();
    void Stop();
    // Stops for good and drops the capture item on the owner thread, so a
    // bridge later destroyed on Flutter's raster thread releases no WinRT state.
    void Shutdown();
    // Closes the capture session while the WebView is hidden and reopens it
    // when shown. Flutter keeps the last frame meanwhile.
    void SetCaptureSuspended(bool suspended);

    void SetOnFrameAvailable(FrameAvailableCallback callback)
    {
      frame_available_ = std::move(callback);
    }

    // Composition can report the old ContentSize until the pool is resized.
    // Pass the actual pixel bounds without waiting for a capture in progress.
    void NotifySurfaceSizeChanged(ABI::Windows::Graphics::SizeInt32 size)
    {
      if (size.Width > 0 && size.Height > 0) {
        requested_size_.store(size);
      }
    }

    void SetFpsLimit(std::optional<int> max_fps);

  protected:
    std::atomic<bool> is_running_ = false;
    bool capture_suspended_ = false;

    const GraphicsContext* graphics_context_;
    std::mutex mutex_;
    std::optional<FrameDuration> frame_duration_ = std::nullopt;

    FrameAvailableCallback frame_available_;
    std::optional<std::chrono::high_resolution_clock::time_point>
      last_frame_timestamp_;

    winrt::com_ptr<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem>
      capture_item_;
    struct Capture {
      winrt::com_ptr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool> pool;
      winrt::com_ptr<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession> session;
      std::optional<EventRegistrationToken> frame_arrived_token;
      void Close();
    };
    Capture capture_;
    uint64_t capture_generation_ = 0;
    std::atomic<ABI::Windows::Graphics::SizeInt32> requested_size_{ { 0, 0 } };
    ABI::Windows::Graphics::SizeInt32 pool_size_ = { 0, 0 };

    EventRegistrationToken on_closed_token_ = {};

    // FrameArrived may run on a capture worker thread. Shutdown clears |bridge|
    // under |mutex| so no handler can still enter a destroyed bridge.
    struct FrameArrivedGate {
      std::mutex mutex;
      TextureBridge* bridge = nullptr;
    };
    std::shared_ptr<FrameArrivedGate> frame_arrived_gate_;
    // Closed only after |mutex_| is released: closing may wait for a
    // FrameArrived handler that is itself waiting for |mutex_|.
    Capture retired_capture_;
    class CaptureLock;

    virtual void StopInternal();
    // Called under |mutex_| after a suspend closed the capture session.
    virtual void OnCaptureSuspended();
    // Detach only resources not held by Flutter. |retired| is destroyed after
    // |mutex_| is released, so final driver releases cannot hold a raster lock.
    // Return true to retry later when a consumer still holds a spare resource.
    virtual bool TrimHiddenResources(
      std::vector<winrt::com_ptr<ID3D11Texture2D>>& retired);
    // Called under |mutex_| for every captured frame that survived the fps
    // limit. Returning false skips the frame: Flutter is not notified and the
    // frame is not drawn. The base bridge accepts everything; the GPU bridge
    // rejects frames whose pixels equal the frame Flutter already shows, since
    // Windows.Graphics.Capture delivers a frame on every compositor tick even
    // when the captured visual has not changed.
    virtual bool AcceptFrame(const winrt::com_ptr<ID3D11Texture2D>& frame);
    void OnFrameArrived(uint64_t generation);
    bool ShouldDropFrame();
    bool StartCapture();
    void StopCapture();

    // corresponds to DXGI_FORMAT_B8G8R8A8_UNORM
    static constexpr auto kPixelFormat = ABI::Windows::Graphics::DirectX::
      DirectXPixelFormat::DirectXPixelFormat_B8G8R8A8UIntNormalized;

  private:
    void ScheduleHiddenTrim();
    DelayedTextureTrim hidden_trim_;
  };
}
