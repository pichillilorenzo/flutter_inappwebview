#pragma once
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using LONG = long;
using HWND = int;
struct POINT { LONG x = 0; LONG y = 0; };
struct SIZE { LONG cx = 0; LONG cy = 0; };
struct RECT { LONG left; LONG top; LONG right; LONG bottom; };
struct FloatSize { double width; double height; };
constexpr int S_OK = 0;
constexpr int FALSE = 0;
constexpr int SWP_NOZORDER = 1, SWP_NOMOVE = 2, SWP_NOACTIVATE = 4, SWP_NOSIZE = 8;
constexpr int COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS = 0;
#define SUCCEEDED(value) ((value) >= 0)
#define IID_PPV_ARGS(value) (value)

struct WindowChange { HWND window; int x; int y; int width; int height; int flags; };
inline std::vector<WindowChange> windowChanges;
inline void SetWindowPos(HWND window, std::nullptr_t, int x, int y, int width, int height, int flags) {
  windowChanges.push_back({window, x, y, width, height, flags});
}
inline bool succeededOrLog(int result) { return result >= 0; }
inline void failedLog(int) {}

struct ICoreWebView2Controller3 {
  RECT bounds{};
  double rasterScale = 1;
  bool detectMonitorScale = true;
  int rasterChanges = 0;
  int put_BoundsMode(int) { return S_OK; }
  int put_ShouldDetectMonitorScaleChanges(int value) { detectMonitorScale = value; return S_OK; }
  int put_RasterizationScale(double value) { rasterScale = value; rasterChanges++; return S_OK; }
  int put_Bounds(RECT value) { bounds = value; return S_OK; }
  int QueryInterface(ICoreWebView2Controller3** out) { *out = this; return S_OK; }
  int get_ParentWindow(HWND* out) { *out = 7; return S_OK; }
};
namespace wil {
template <typename T> struct com_ptr {
  T* value = nullptr;
  T** operator&() { return &value; }
  T* operator->() const { return value; }
};
}
enum class COREWEBVIEW2_MOUSE_EVENT_KIND { COREWEBVIEW2_MOUSE_EVENT_KIND_MOVE };
struct Composition {
  POINT cursor{};
  void SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND, int, int, POINT point) { cursor = point; }
};
struct Surface {
  FloatSize size{};
  void put_Size(FloatSize value) { size = value; }
};

namespace flutter_inappwebview_plugin {
class InAppWebView {
public:
  ICoreWebView2Controller3* webViewController = nullptr;
  Composition* webViewCompositionController = nullptr;
  Surface* surface_ = nullptr;
  HWND hostWindow_ = 0;
  SIZE surfaceSize_{};
  float scaleFactor_ = 1;
  float surfaceScaleFactor_ = 0;
  POINT widgetOffset_{};
  POINT lastCursorPos_{};
  bool hostWindowPlaced_ = false;
  std::function<void(size_t, size_t)> surfaceSizeChangedCallback_;
  struct { int state() const { return 0; } } virtualKeys_;
  void syncHostWindowVisibility() {}
  void notifyParentWindowMoved() {}
  void setSurfaceSize(size_t width, size_t height, float scale_factor);
  void setPosition(size_t x, size_t y, float scale_factor);
  void setCursorPos(double x, double y);
};
}
