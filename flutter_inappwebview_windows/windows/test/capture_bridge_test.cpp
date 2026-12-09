// Capture an in-process composition visual, just as the WebView host does.
// The solid brush makes the rendered pixels independent of WebView2 and Flutter.
#include <gtest/gtest.h>
#include <d3d11_4.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.UI.Composition.h>

#include <atomic>
#include <chrono>
#include <iostream>

#include "custom_platform_view/util/d3dutil.h"
#include "utils/defer.h"

#ifdef HAVE_FLUTTER_D3D_TEXTURE
#include "custom_platform_view/texture_bridge_gpu.h"
#else
#include "custom_platform_view/texture_bridge_fallback.h"
#endif

namespace flutter_inappwebview_plugin {
namespace {

using namespace std::chrono_literals;
using winrt::Windows::UI::Color;
using winrt::Windows::UI::Composition::Compositor;

#ifdef HAVE_FLUTTER_D3D_TEXTURE
using Bridge = TextureBridgeGpu;

// Read one pixel from the texture leased to Flutter, holding the lease until
// the read has completed. A transparent or stale texture must fail the test.
bool HasImage(Bridge& bridge, GraphicsContext& graphics, UINT width,
              UINT height, BYTE gray) {
  const auto* frame = bridge.GetSurfaceDescriptor(width, height);
  if (!frame) {
    return false;
  }
  auto read_pixel = [&] {
    if (frame->width != width || frame->height != height) {
      return false;
    }
    auto device = graphics.d3d_device();
    winrt::com_ptr<ID3D11Texture2D> source;
    winrt::check_hresult(device->OpenSharedResource(
        frame->handle, __uuidof(ID3D11Texture2D), source.put_void()));
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    desc.Width = desc.Height = 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> pixel;
    winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, pixel.put()));

    const UINT x = width - 3, y = height - 3;
    const D3D11_BOX box{x, y, 0, x + 1, y + 1, 1};
    std::lock_guard<std::mutex> lock(graphics.device_context_mutex());
    auto context = graphics.d3d_device_context();
    context->CopySubresourceRegion(pixel.get(), 0, 0, 0, 0, source.get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    winrt::check_hresult(context->Map(pixel.get(), 0, D3D11_MAP_READ, 0, &mapped));
    const auto* p = static_cast<const BYTE*>(mapped.pData);
    const bool matches = p[0] == gray && p[1] == gray && p[2] == gray && p[3] == 255;
    context->Unmap(pixel.get(), 0);
    return matches;
  };
  const auto release = defer(frame->release_context, frame->release_callback);
  return read_pixel();
}
#else
using Bridge = TextureBridgeFallback;

bool HasImage(Bridge& bridge, GraphicsContext&, UINT width, UINT height, BYTE gray) {
  const auto* frame = bridge.CopyPixelBuffer(width, height);
  if (!frame) {
    return false;
  }
  const auto release = defer(frame->release_context, frame->release_callback);
  if (frame->width != width || frame->height != height || !frame->buffer) {
    return false;
  }
  const auto* p = frame->buffer + 4 * ((height - 3) * width + width - 3);
  return p[0] == gray && p[1] == gray && p[2] == gray && p[3] == 255;
}
#endif

// Keep the STA's dispatcher running while composing the visual. A callback
// marshalled back to this thread can run, but fails the thread-ID assertion.
template <typename Predicate>
bool PumpUntil(Predicate ready, std::chrono::milliseconds timeout) {
  const auto end = std::chrono::steady_clock::now() + timeout;
  do {
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    if (ready()) {
      return true;
    }
    MsgWaitForMultipleObjectsEx(0, nullptr, 10, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
  } while (std::chrono::steady_clock::now() < end);
  return ready();
}

class CaptureBridge : public testing::TestWithParam<bool> {
protected:
  // Both drivers use the same UI apartment and queue, as do WebViews in a
  // Flutter application. Keep COM alive until all composition objects die.
  static inline std::unique_ptr<rx::RoHelper> ro;
  static inline winrt::com_ptr<ABI::Windows::System::IDispatcherQueueController> queue;

  static void SetUpTestSuite() {
    ro = std::make_unique<rx::RoHelper>(RO_INIT_SINGLETHREADED);
    ASSERT_TRUE(ro->WinRtAvailable());
    if (winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) {
      const DispatcherQueueOptions options{sizeof(DispatcherQueueOptions),
                                           DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
      ASSERT_HRESULT_SUCCEEDED(ro->CreateDispatcherQueueController(options, queue.put()));
    }
  }

  static void TearDownTestSuite() {
    if (queue) {
      DrainQueue();
      queue = nullptr;
    }
    winrt::clear_factory_cache();
    ro.reset();
  }

private:
  static void DrainQueue() {
    using namespace ABI::Windows::Foundation;
    winrt::com_ptr<IAsyncAction> action;
    ASSERT_HRESULT_SUCCEEDED(queue->ShutdownQueueAsync(action.put()));
    auto info = action.try_as<IAsyncInfo>();
    ASSERT_TRUE(info);
    AsyncStatus status = AsyncStatus::Started;
    HRESULT hr = S_OK;
    ASSERT_TRUE(PumpUntil([&] {
      hr = info->get_Status(&status);
      return FAILED(hr) || status != AsyncStatus::Started;
    }, 8s)) << "Dispatcher queue shutdown timed out";
    ASSERT_HRESULT_SUCCEEDED(hr);
    EXPECT_EQ(AsyncStatus::Completed, status);
  }
};

TEST_P(CaptureBridge, DeliversChangedAndResizedPixelsOffTheOwnerThread) {
  if (!queue) {
    GTEST_SKIP() << "Windows reports GraphicsCaptureSession unsupported in this session.";
  }
  std::optional<GraphicsContext> graphics_context;
  if (GetParam()) {
    winrt::com_ptr<ID3D11Device> warp;
    ASSERT_HRESULT_SUCCEEDED(CreateD3DDevice(D3D_DRIVER_TYPE_WARP, warp));
    graphics_context.emplace(ro.get(), std::move(warp));
  } else {
    graphics_context.emplace(ro.get());
  }
  auto& graphics = *graphics_context;
  ASSERT_TRUE(graphics.IsValid());
  auto context = graphics.d3d_device_context();
  winrt::com_ptr<ID3D11Multithread> multithread;
  ASSERT_HRESULT_SUCCEEDED(context->QueryInterface(
      __uuidof(ID3D11Multithread), multithread.put_void()));
  ASSERT_TRUE(multithread->GetMultithreadProtected());

  winrt::com_ptr<IDXGIAdapter> adapter;
  winrt::com_ptr<IDXGIDevice> dxgi;
  ASSERT_HRESULT_SUCCEEDED(graphics.d3d_device()->QueryInterface(
      __uuidof(IDXGIDevice), dxgi.put_void()));
  ASSERT_HRESULT_SUCCEEDED(dxgi->GetAdapter(adapter.put()));
  DXGI_ADAPTER_DESC info{};
  ASSERT_HRESULT_SUCCEEDED(adapter->GetDesc(&info));
  std::wcout << L"Capture adapter: " << info.Description << std::endl;

  Compositor compositor;
  auto visual = compositor.CreateSpriteVisual();
  auto brush = compositor.CreateColorBrush(Color{255, 255, 255, 255});
  visual.Size({48, 32});
  visual.Brush(brush);
  auto abi_visual = visual.as<ABI::Windows::UI::Composition::IVisual>();
  const char* failed_stage = "";
  const HRESULT probe = TextureBridge::ProbeCapture(&graphics, abi_visual.get(), &failed_stage);
  ASSERT_HRESULT_SUCCEEDED(probe) << failed_stage;

  std::atomic<unsigned> frames{0};
  std::atomic<bool> received_on_owner{false};
  const auto owner_thread = GetCurrentThreadId();
  Bridge bridge(&graphics, abi_visual.get());
  bridge.SetOnFrameAvailable([&] {
    if (GetCurrentThreadId() == owner_thread) {
      received_on_owner = true;
    }
    ++frames;
  });
  auto wait_for_image = [&](UINT width, UINT height, BYTE gray) {
    unsigned last_checked = 0;
    return PumpUntil([&] {
      const auto current = frames.load();
      if (current == last_checked) {
        return false;
      }
      last_checked = current;
      return HasImage(bridge, graphics, width, height, gray);
    }, 8s);
  };
  ASSERT_TRUE(bridge.Start());
  ASSERT_TRUE(wait_for_image(48, 32, 255)) << "No white frame at startup";
  brush.Color(Color{255, 0, 0, 0});
  ASSERT_TRUE(wait_for_image(48, 32, 0)) << "No updated frame";
  auto resize = [&](int width, int height) {
    visual.Size({static_cast<float>(width), static_cast<float>(height)});
    bridge.NotifySurfaceSizeChanged({width, height});
  };
  const auto frames_before_resize = frames.load();
  // The tested pixel at (77, 49) lies outside the original 48x32 visual.
  resize(80, 52);
  ASSERT_TRUE(wait_for_image(80, 52, 0)) << "No correctly resized frame after "
                                        << frames.load() - frames_before_resize
                                        << " additional frame notifications";

  resize(96, 64);
  resize(112, 68);
  resize(28, 18);
  ASSERT_TRUE(wait_for_image(28, 18, 0)) << "Rapid resize did not publish the final size";

  bridge.SetCaptureSuspended(true);
  const auto suspended_count = frames.load();
  brush.Color(Color{255, 255, 255, 255});
  EXPECT_FALSE(PumpUntil([&] { return frames.load() != suspended_count; }, 150ms));
  bridge.SetCaptureSuspended(false);
  ASSERT_TRUE(wait_for_image(28, 18, 255)) << "No frame after resume";
  EXPECT_FALSE(received_on_owner.load());

  bridge.Shutdown();
  const auto stopped_count = frames.load();
  brush.Color(Color{255, 0, 0, 0});
  EXPECT_FALSE(PumpUntil([&] { return frames.load() != stopped_count; }, 150ms));
}

INSTANTIATE_TEST_SUITE_P(Direct3D, CaptureBridge, testing::Bool(),
    [](const testing::TestParamInfo<bool>& p) { return p.param ? "Warp" : "Default"; });

}  // namespace
}  // namespace flutter_inappwebview_plugin
