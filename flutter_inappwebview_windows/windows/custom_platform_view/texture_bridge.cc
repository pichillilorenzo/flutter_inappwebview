#include "texture_bridge.h"

#include <windows.foundation.h>
#include <wrl/ftm.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <iostream>

#include "util/direct3d11.interop.h"
#include "../utils/timer.h"

namespace flutter_inappwebview_plugin
{
  const int kNumBuffers = 1;

  class TextureBridge::CaptureLock {
  public:
    explicit CaptureLock(TextureBridge* bridge)
      : bridge_(bridge), lock_(bridge->mutex_) {}
    ~CaptureLock()
    {
      std::vector<winrt::com_ptr<ABI::Windows::Foundation::IClosable>> retired;
      retired.swap(bridge_->retired_capture_);
      lock_.unlock();
      for (const auto& closable : retired) {
        closable->Close();
      }
    }

  private:
    TextureBridge* bridge_;
    std::unique_lock<std::mutex> lock_;
  };

  TextureBridge::TextureBridge(GraphicsContext* graphics_context,
    ABI::Windows::UI::Composition::IVisual* visual)
    : graphics_context_(graphics_context),
      frame_arrived_gate_(std::make_shared<FrameArrivedGate>()),
      hidden_trim_(
        [](std::function<void()> callback, uint32_t delay) {
          return Timer::setTimeout(std::move(callback), delay);
        },
        [](DelayedTextureTrim::TimerId id) { Timer::clearTimeout(id); })
  {
    frame_arrived_gate_->bridge = this;
    capture_item_ =
      graphics_context_->CreateGraphicsCaptureItemFromVisual(visual);
    assert(capture_item_);

    capture_item_->add_Closed(
      Microsoft::WRL::Callback<ABI::Windows::Foundation::ITypedEventHandler<
      ABI::Windows::Graphics::Capture::GraphicsCaptureItem*,
      IInspectable*>>(
        [](ABI::Windows::Graphics::Capture::IGraphicsCaptureItem* item,
          IInspectable* args) -> HRESULT
        {
          std::cerr << "Capture item was closed." << std::endl;
          return S_OK;
        })
      .Get(),
          &on_closed_token_);
  }

  TextureBridge::~TextureBridge()
  {
    Shutdown();
  }

  void TextureBridge::Shutdown()
  {
    {
      // The handler takes the gate before |mutex_|; so must this.
      const std::lock_guard<std::mutex> gate_lock(frame_arrived_gate_->mutex);
      frame_arrived_gate_->bridge = nullptr;
    }
    const CaptureLock lock(this);
    StopInternal();
    if (capture_item_) {
      capture_item_->remove_Closed(on_closed_token_);
      capture_item_ = nullptr;
    }
  }

  HRESULT TextureBridge::ProbeCapture(
    const GraphicsContext* graphics_context,
    ABI::Windows::UI::Composition::IVisual* visual, const char** failed_stage)
  {
    const auto item = graphics_context->CreateGraphicsCaptureItemFromVisual(visual);
    if (!item) {
      *failed_stage = "CreateGraphicsCaptureItemFromVisual";
      return E_FAIL;
    }
    const auto pool = graphics_context->CreateCaptureFramePool(
      graphics_context->device(),
      static_cast<ABI::Windows::Graphics::DirectX::DirectXPixelFormat>(
        kPixelFormat),
      kNumBuffers, { 1, 1 });
    if (!pool) {
      *failed_stage = "CreateCaptureFramePool";
      return E_FAIL;
    }
    winrt::com_ptr<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession>
      session;
    const HRESULT hr = pool->CreateCaptureSession(item.get(), session.put());
    for (const auto closable :
         { session.try_as<ABI::Windows::Foundation::IClosable>(),
           pool.try_as<ABI::Windows::Foundation::IClosable>() }) {
      if (closable) {
        closable->Close();
      }
    }
    if (FAILED(hr)) {
      *failed_stage = "CreateCaptureSession";
    }
    return hr;
  }

  bool TextureBridge::Start()
  {
    const CaptureLock lock(this);
    if (is_running_ || !capture_item_) {
      return false;
    }
    if (!capture_suspended_ && !StartCapture()) {
      return false;
    }
    is_running_ = true;
    if (capture_suspended_) {
      ScheduleHiddenTrim();
    }
    return true;
  }

  void TextureBridge::SetCaptureSuspended(bool suspended)
  {
    const CaptureLock lock(this);
    if (capture_suspended_ == suspended) {
      return;
    }
    capture_suspended_ = suspended;
    if (!suspended) {
      hidden_trim_.CancelPending();
    }
    if (!is_running_) {
      return;
    }
    if (suspended) {
      StopCapture();
      last_frame_ = nullptr;
      OnCaptureSuspended();
      ScheduleHiddenTrim();
    }
    else if (!StartCapture()) {
      // Keep the bridge running and retain the last published frame. A later
      // visibility transition can retry StartCapture without requiring a
      // surface resize to call Start() again.
    }
  }

  bool TextureBridge::StartCapture()
  {
    ABI::Windows::Graphics::SizeInt32 size;
    capture_item_->get_Size(&size);

    // Off the UI thread: copying a frame can wait seconds for the D3D lock
    // held by Flutter's raster thread (WARP, Otzaria/otzaria#6934).
    frame_pool_ = graphics_context_->CreateFreeThreadedCaptureFramePool(
      graphics_context_->device(),
      static_cast<ABI::Windows::Graphics::DirectX::DirectXPixelFormat>(
        kPixelFormat),
      kNumBuffers, size);
    if (!frame_pool_) {
      frame_pool_ = graphics_context_->CreateCaptureFramePool(
        graphics_context_->device(),
        static_cast<ABI::Windows::Graphics::DirectX::DirectXPixelFormat>(
          kPixelFormat),
        kNumBuffers, size);
    }
    if (!frame_pool_) {
      return false;
    }
    pool_size_ = size;

    // Agile (FtmBase): a plain WRL delegate is marshaled back to this
    // thread, and the free-threaded pool then delivers no frames.
    frame_pool_->add_FrameArrived(
      Microsoft::WRL::Callback<Microsoft::WRL::Implements<
      Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
      ABI::Windows::Foundation::ITypedEventHandler<
      ABI::Windows::Graphics::Capture::Direct3D11CaptureFramePool*,
      IInspectable*>,
      Microsoft::WRL::FtmBase>>(
        [gate = frame_arrived_gate_](
          ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool* pool,
          IInspectable* args) -> HRESULT
        {
          const std::lock_guard<std::mutex> gate_lock(gate->mutex);
          if (gate->bridge) {
            gate->bridge->OnFrameArrived();
          }
          return S_OK;
        })
      .Get(),
          &on_frame_arrived_token_);

    if (FAILED(frame_pool_->CreateCaptureSession(capture_item_.get(),
      capture_session_.put()))) {
      std::cerr << "Creating capture session failed." << std::endl;
      StopCapture();
      return false;
    }

    if (FAILED(capture_session_->StartCapture())) {
      StopCapture();
      return false;
    }
    // The new pool already has the current size.
    needs_update_ = false;
    return true;
  }

  void TextureBridge::StopCapture()
  {
    if (frame_pool_) {
      frame_pool_->remove_FrameArrived(on_frame_arrived_token_);
    }
    if (capture_session_) {
      auto closable =
        capture_session_.try_as<ABI::Windows::Foundation::IClosable>();
      assert(closable);
      retired_capture_.push_back(std::move(closable));
      capture_session_ = nullptr;
    }
    if (frame_pool_) {
      if (auto closable =
        frame_pool_.try_as<ABI::Windows::Foundation::IClosable>()) {
        retired_capture_.push_back(std::move(closable));
      }
      frame_pool_ = nullptr;
    }
  }

  void TextureBridge::Stop()
  {
    const CaptureLock lock(this);
    StopInternal();
  }

  void TextureBridge::StopInternal()
  {
    hidden_trim_.CancelPending();
    if (is_running_) {
      is_running_ = false;
      StopCapture();
    }
  }

  void TextureBridge::OnCaptureSuspended() {}

  bool TextureBridge::TrimHiddenResources(
    std::vector<winrt::com_ptr<ID3D11Texture2D>>&)
  {
    return false;
  }

  void TextureBridge::ScheduleHiddenTrim()
  {
    // Visibility, Stop and this timer run on the owning platform thread.
    hidden_trim_.Start([this] {
      std::vector<winrt::com_ptr<ID3D11Texture2D>> retired;
      // Allocate before the capture lock, also used by the CPU raster path.
      retired.reserve(2);
      bool retry = false;
      {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!is_running_ || !capture_suspended_) {
          return false;
        }
        retry = TrimHiddenResources(retired);
      }
      // The last published GPU texture / CPU pixel buffer was not detached.
      // Its consumer never waits for these final driver releases.
      return retry;
    });
  }

  void TextureBridge::OnFrameArrived()
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    // A frame already in flight when capture was suspended finds no pool.
    if (!is_running_ || !frame_pool_) {
      return;
    }

    bool has_frame = false;

    winrt::com_ptr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFrame>
      frame;
    auto hr = frame_pool_->TryGetNextFrame(frame.put());
    if (SUCCEEDED(hr) && frame) {
      winrt::com_ptr<
        ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface>
        frame_surface;

      if (SUCCEEDED(frame->get_Surface(frame_surface.put()))) {
        last_frame_ =
          TryGetDXGIInterfaceFromObject<ID3D11Texture2D>(frame_surface);
        has_frame = last_frame_ && !ShouldDropFrame() && AcceptFrame(last_frame_);
      }
    }

    // exchange: a resize notified during this block must not be lost.
    if (needs_update_.exchange(false)) {
      ABI::Windows::Graphics::SizeInt32 size;
      capture_item_->get_Size(&size);
      // A resize that ended at the pool's size needs no new buffers.
      if (size.Width != pool_size_.Width || size.Height != pool_size_.Height) {
        frame_pool_->Recreate(
          graphics_context_->device(),
          static_cast<ABI::Windows::Graphics::DirectX::DirectXPixelFormat>(
            kPixelFormat),
          kNumBuffers, size);
        pool_size_ = size;
      }
    }

    if (has_frame && frame_available_) {
      frame_available_();
    }
  }

  bool TextureBridge::AcceptFrame(const winrt::com_ptr<ID3D11Texture2D>&)
  {
    return true;
  }

  bool TextureBridge::ShouldDropFrame()
  {
    if (!frame_duration_.has_value()) {
      return false;
    }
    auto now = std::chrono::high_resolution_clock::now();

    bool should_drop_frame = false;
    if (last_frame_timestamp_.has_value()) {
      auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - last_frame_timestamp_.value());
      should_drop_frame = diff < frame_duration_.value();
    }

    if (!should_drop_frame) {
      last_frame_timestamp_ = now;
    }
    return should_drop_frame;
  }

  void TextureBridge::NotifySurfaceSizeChanged()
  {
    // Atomic, not |mutex_|: a frame copy may hold that lock for seconds.
    needs_update_ = true;
  }

  void TextureBridge::SetFpsLimit(std::optional<int> max_fps)
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    auto value = max_fps.value_or(0);
    if (value != 0) {
      frame_duration_ = FrameDuration(1000.0 / value);
    }
    else {
      frame_duration_.reset();
      last_frame_timestamp_.reset();
    }
  }
}
