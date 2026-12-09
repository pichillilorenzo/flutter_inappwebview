#include "texture_bridge_fallback.h"

#include <iostream>
#include <new>

#include "util/direct3d11.interop.h"
#include "util/swizzle.h"

namespace flutter_inappwebview_plugin
{
  TextureBridgeFallback::TextureBridgeFallback(
    GraphicsContext* graphics_context,
    ABI::Windows::UI::Composition::IVisual* visual)
    : TextureBridge(graphics_context, visual)
  {}

  TextureBridgeFallback::~TextureBridgeFallback()
  {
    Shutdown();
  }

  bool TextureBridgeFallback::AcceptFrame(
    const winrt::com_ptr<ID3D11Texture2D>& frame)
  {
    // Once a slot is spare no new consumer can lease it. Skip this frame if
    // Flutter still owns the old pixels; never wait for a raster callback.
    if (spare_ && spare_->readers.load(std::memory_order_acquire) != 0) {
      return false;
    }

    D3D11_TEXTURE2D_DESC desc = {};
    frame->GetDesc(&desc);
    const size_t width = desc.Width;
    const size_t height = desc.Height;
    bool is_exact_size;
    if (!EnsureStagingTexture(desc.Width, desc.Height, is_exact_size)) {
      return false;
    }
    if (!spare_ || spare_->width != width || spare_->height != height) {
      spare_.reset();
      try {
        spare_ = std::make_shared<PixelFrame>(width, height);
      }
      catch (const std::bad_alloc&) {
        return false;
      }
    }

    // WGC owns the source surface only until this capture frame is returned.
    // Finish readback here; Flutter's raster callback never touches the pool.
    auto context = graphics_context_->d3d_device_context();
    auto staging = staging_texture_.get();
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    {
      const std::lock_guard<std::mutex> lock(graphics_context_->device_context_mutex());
      if (is_exact_size) {
        context->CopyResource(staging, frame.get());
      }
      else {
        const D3D11_BOX region = { 0, 0, 0, desc.Width, desc.Height, 1 };
        context->CopySubresourceRegion(staging, 0, 0, 0, 0, frame.get(), 0, &region);
      }
      if (FAILED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
      }
    }
    // The mapped resource belongs to this bridge. Other views may submit
    // commands to their own resources while its pixels are converted.
    RGBA_to_BGRA(spare_->pixels.get(), static_cast<const uint32_t*>(mapped.pData),
      static_cast<int>(height), static_cast<int>(mapped.RowPitch / 4),
      static_cast<int>(width));
    {
      const std::lock_guard<std::mutex> lock(graphics_context_->device_context_mutex());
      context->Unmap(staging, 0);
    }
    const std::lock_guard<std::mutex> lock(published_mutex_);
    published_.swap(spare_);
    return true;
  }

  bool TextureBridgeFallback::EnsureStagingTexture(uint32_t width,
    uint32_t height,
    bool& is_exact_size)
  {
    // Only recreate an existing texture if it's too small.
    if (!staging_texture_ || staging_texture_size_.width < width ||
      staging_texture_size_.height < height) {
      D3D11_TEXTURE2D_DESC dstDesc = {};
      dstDesc.ArraySize = 1;
      dstDesc.MipLevels = 1;
      dstDesc.BindFlags = 0;
      dstDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      dstDesc.Format = static_cast<DXGI_FORMAT>(kPixelFormat);
      dstDesc.Width = width;
      dstDesc.Height = height;
      dstDesc.MiscFlags = 0;
      dstDesc.SampleDesc.Count = 1;
      dstDesc.SampleDesc.Quality = 0;
      dstDesc.Usage = D3D11_USAGE_STAGING;

      staging_texture_ = nullptr;
      staging_texture_size_ = { 0, 0 };
      if (!SUCCEEDED(graphics_context_->d3d_device()->CreateTexture2D(
        &dstDesc, nullptr, staging_texture_.put()))) {
        std::cerr << "Creating dst texture failed" << std::endl;
        return false;
      }

      staging_texture_size_ = { width, height };
    }

    is_exact_size = staging_texture_size_.width == width &&
      staging_texture_size_.height == height;
    return true;
  }

  bool TextureBridgeFallback::TrimHiddenResources(
    std::vector<winrt::com_ptr<ID3D11Texture2D>>& retired)
  {
    // The last published frame remains readable while hidden.
    spare_.reset();
    if (staging_texture_) {
      retired.push_back(std::move(staging_texture_));
      staging_texture_size_ = { 0, 0 };
    }
    return false;
  }

  const FlutterDesktopPixelBuffer* TextureBridgeFallback::CopyPixelBuffer(
    size_t, size_t)
  {
    std::shared_ptr<PixelFrame> frame;
    {
      const std::lock_guard<std::mutex> lock(published_mutex_);
      if (!is_running_ || !published_) {
        return nullptr;
      }
      frame = published_;
      frame->readers.fetch_add(1, std::memory_order_relaxed);
    }
    struct Lease {
      std::shared_ptr<PixelFrame> frame;
      FlutterDesktopPixelBuffer descriptor;
    };
    auto* lease = new (std::nothrow) Lease{};
    if (!lease) {
      frame->readers.fetch_sub(1, std::memory_order_release);
      return nullptr;
    }
    lease->frame = std::move(frame);
    lease->descriptor.width = lease->frame->width;
    lease->descriptor.height = lease->frame->height;
    lease->descriptor.buffer = reinterpret_cast<const uint8_t*>(lease->frame->pixels.get());
    lease->descriptor.release_context = lease;
    lease->descriptor.release_callback = [](void* opaque) {
      const std::unique_ptr<Lease> held(static_cast<Lease*>(opaque));
      // Synchronize Flutter's last read with the producer's reuse check.
      held->frame->readers.fetch_sub(1, std::memory_order_release);
    };
    return &lease->descriptor;
  }

  void TextureBridgeFallback::StopInternal()
  {
    TextureBridge::StopInternal();
    std::shared_ptr<PixelFrame> retired;
    {
      const std::lock_guard<std::mutex> lock(published_mutex_);
      retired.swap(published_);
    }
    spare_.reset();
  }
}
