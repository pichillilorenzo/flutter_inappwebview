#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using UINT32 = uint32_t;
struct POINT { int32_t x; int32_t y; };
enum COREWEBVIEW2_MOUSE_EVENT_KIND {
  COREWEBVIEW2_MOUSE_EVENT_KIND_HORIZONTAL_WHEEL,
  COREWEBVIEW2_MOUSE_EVENT_KIND_WHEEL,
};
constexpr int COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_CONTROL = 8;

struct MouseInput {
  COREWEBVIEW2_MOUSE_EVENT_KIND kind;
  int keys;
  UINT32 data;
  POINT point;
};
struct Composition {
  std::vector<MouseInput> inputs;
  void SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND kind, int keys,
                      UINT32 data, POINT point) {
    inputs.push_back({kind, keys, data, point});
  }
};

namespace flutter_inappwebview_plugin {
class InAppWebView {
public:
  Composition* webViewCompositionController = nullptr;
  struct Settings {
    double scrollMultiplier = 1;
    bool pinchZoomEnabled = true;
  } settingsValue;
  Settings* settings = &settingsValue;
  struct {
    int keys = 0;
    int state() const { return keys; }
  } virtualKeys_;
  POINT lastCursorPos_{40, 60};
  void sendScroll(double delta, bool horizontal, bool ctrlKey = false);
  void setScrollDelta(double delta_x, double delta_y, bool ctrlKey = false);
};
}
