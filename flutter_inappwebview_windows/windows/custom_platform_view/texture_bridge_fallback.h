#pragma once

#include <flutter/texture_registrar.h>

#include <atomic>
#include <memory>
#include <mutex>

#include "texture_bridge.h"

namespace flutter_inappwebview_plugin
{
  class TextureBridgeFallback : public TextureBridge {
  public:
    TextureBridgeFallback(GraphicsContext* graphics_context,
      ABI::Windows::UI::Composition::IVisual* visual);
    ~TextureBridgeFallback() override;

    const FlutterDesktopPixelBuffer* CopyPixelBuffer(size_t width, size_t height);

  protected:
    bool AcceptFrame(const winrt::com_ptr<ID3D11Texture2D>& frame) override;
    void StopInternal() override;
    bool TrimHiddenResources(
      std::vector<winrt::com_ptr<ID3D11Texture2D>>& retired) override;

  private:
    Size staging_texture_size_ = { 0, 0 };
    winrt::com_ptr<ID3D11Texture2D> staging_texture_{ nullptr };
    struct PixelFrame {
      PixelFrame(size_t width, size_t height)
        : width(width), height(height), pixels(new uint32_t[width * height]) {}
      const size_t width;
      const size_t height;
      std::unique_ptr<uint32_t[]> pixels;
      std::atomic<size_t> readers{ 0 };
    };
    // Capture writes only to its spare. Flutter holds read-only leases on
    // published frames, which can outlive the bridge and release on any thread.
    std::mutex published_mutex_;
    std::shared_ptr<PixelFrame> published_;
    std::shared_ptr<PixelFrame> spare_;

    bool EnsureStagingTexture(uint32_t width, uint32_t height,
      bool& is_exact_size);
  };
}
