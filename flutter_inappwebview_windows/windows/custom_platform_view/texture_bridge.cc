#include "texture_bridge.h"

#include <windows.foundation.h>
#include <wrl/ftm.h>

#include <algorithm>
#include <iostream>
#include <utility>

#include "util/direct3d11.interop.h"
#include "../utils/timer.h"

namespace flutter_inappwebview_plugin
{
  const int kNumBuffers = 1;

  void TextureBridge::Capture::Close()
  {
    if (pool && frame_arrived_token) {
      pool->remove_FrameArrived(*frame_arrived_token);
    }
    if (auto closable = session.try_as<ABI::Windows::Foundation::IClosable>()) {
      closable->Close();
    }
    if (auto closable = pool.try_as<ABI::Windows::Foundation::IClosable>()) {
      closable->Close();
    }
  }

  class TextureBridge::CaptureLock {
  public:
    explicit CaptureLock(TextureBridge* bridge)
      : bridge_(bridge), lock_(bridge->mutex_) {}
    ~CaptureLock()
    {
      auto retired = std::exchange(bridge_->retired_capture_, Capture{});
      lock_.unlock();
      retired.Close();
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
    if (!capture_item_) {
      return;
    }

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
    // Flutter calls Start for every setSize. A running capture may be copying
    // a frame in the driver. Its next frame uses the requested pixel size.
    if (is_running_) {
      return false;
    }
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
    auto size = requested_size_.load();
    if (size.Width == 0 && (FAILED(capture_item_->get_Size(&size)) ||
      size.Width <= 0 || size.Height <= 0)) {
      return false;
    }
    capture_.pool = graphics_context_->CreateCaptureFramePool(
      graphics_context_->device(),
      static_cast<ABI::Windows::Graphics::DirectX::DirectXPixelFormat>(kPixelFormat),
      kNumBuffers, size);
    if (!capture_.pool) {
      return false;
    }
    pool_size_ = size;

    // Make the delegate agile so the worker can invoke it directly even when
    // the platform thread that registered it belongs to an STA.
    EventRegistrationToken token{};
    const auto generation = ++capture_generation_;
    auto handler =
      Microsoft::WRL::Callback<Microsoft::WRL::Implements<
      Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
      ABI::Windows::Foundation::ITypedEventHandler<
      ABI::Windows::Graphics::Capture::Direct3D11CaptureFramePool*,
      IInspectable*>,
      Microsoft::WRL::FtmBase>>(
        [gate = frame_arrived_gate_, generation](
          ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool*,
          IInspectable*) -> HRESULT
        {
          const std::lock_guard<std::mutex> gate_lock(gate->mutex);
          if (gate->bridge) {
            gate->bridge->OnFrameArrived(generation);
          }
          return S_OK;
        });
    if (!handler || FAILED(capture_.pool->add_FrameArrived(handler.Get(), &token))) {
      std::cerr << "Registering the capture frame handler failed." << std::endl;
      StopCapture();
      return false;
    }
    capture_.frame_arrived_token = token;

    if (FAILED(capture_.pool->CreateCaptureSession(capture_item_.get(),
      capture_.session.put()))) {
      std::cerr << "Creating capture session failed." << std::endl;
      StopCapture();
      return false;
    }

    if (FAILED(capture_.session->StartCapture())) {
      StopCapture();
      return false;
    }
    return true;
  }

  void TextureBridge::StopCapture()
  {
    // The registration, session and pool stay alive until CaptureLock drops
    // mutex_. Both unsubscription and Close can then drain queued callbacks.
    retired_capture_ = std::exchange(capture_, Capture{});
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

  void TextureBridge::OnFrameArrived(uint64_t generation)
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    // An old pool may still deliver a queued event after suspend/resume.
    if (!is_running_ || !capture_.pool || generation != capture_generation_) {
      return;
    }

    winrt::com_ptr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFrame> frame;
    if (FAILED(capture_.pool->TryGetNextFrame(frame.put())) || !frame) {
      return;
    }

    // Some composition captures keep reporting their old ContentSize until
    // Recreate. Use the physical bounds from the most recent setSize call.
    auto size = requested_size_.load();
    if (size.Width == 0 && (FAILED(frame->get_ContentSize(&size)) ||
      size.Width <= 0 || size.Height <= 0)) {
      return;
    }
    if (size.Width != pool_size_.Width || size.Height != pool_size_.Height) {
      // This buffer was allocated at the old size. Return it before Recreate
      // and keep the last published image until a correctly sized frame arrives.
      frame = nullptr;
      if (SUCCEEDED(capture_.pool->Recreate(graphics_context_->device(),
        static_cast<ABI::Windows::Graphics::DirectX::DirectXPixelFormat>(kPixelFormat),
        kNumBuffers, size))) {
        pool_size_ = size;
      }
      return;
    }
    if (ShouldDropFrame()) {
      return;
    }
    winrt::com_ptr<ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface> surface;
    if (SUCCEEDED(frame->get_Surface(surface.put())) && surface) {
      const auto texture = TryGetDXGIInterfaceFromObject<ID3D11Texture2D>(surface);
      if (texture && AcceptFrame(texture) && frame_available_) {
        frame_available_();
      }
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
