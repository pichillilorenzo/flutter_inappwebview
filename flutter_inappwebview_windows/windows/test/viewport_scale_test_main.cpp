using flutter_inappwebview_plugin::InAppWebView;

void check(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void verifyScale(bool hwnd) {
  ICoreWebView2Controller3 controller;
  // The composition constructor already disables monitor-driven scale.
  controller.detectMonitorScale = hwnd;
  Composition composition;
  Surface surface;
  InAppWebView view;
  view.webViewController = &controller;
  view.webViewCompositionController = hwnd ? nullptr : &composition;
  if (hwnd) view.hostWindow_ = 7;
  else view.surface_ = &surface;
  view.setSurfaceSize(600, 400, 3);
  check(controller.bounds.right == 1800 && controller.bounds.bottom == 1200, "physical bounds must include UI scale and DPI");
  check(controller.rasterScale == 3 && !controller.detectMonitorScale, "HTML and popup rasterization must use the explicit surface scale");
  check(controller.bounds.right / controller.rasterScale == 600, "CSS viewport must retain the local layout width");
  check(controller.bounds.bottom / controller.rasterScale == 400, "CSS viewport must retain the local layout height");

  view.setPosition(45, 30, 2);
  check(view.widgetOffset_.x == 90 && view.widgetOffset_.y == 60, "global Flutter position must use window DPI once");
  // HWND input is delivered by Windows, not through SendMouseInput. Only the
  // composition path is exercised here; real HWND clicks belong in the smoke.
  if (!hwnd) {
    view.setCursorPos(40, 25);
    check(composition.cursor.x == 120 && composition.cursor.y == 75, "position updates must not overwrite the local pointer scale");
    view.setCursorPos(599, 399);
    check(composition.cursor.x == 1797 && composition.cursor.y == 1197, "bottom-right input must match the scaled content bounds");
    check(composition.cursor.x / controller.rasterScale == 599 && composition.cursor.y / controller.rasterScale == 399, "bottom-right input must round-trip to the original CSS point");
  }

  view.setSurfaceSize(720, 480, 2.5);
  check(controller.bounds.right == 1800 && controller.bounds.bottom == 1200, "runtime scale may leave physical bounds unchanged");
  check(controller.rasterScale == 2.5, "content scale must still update when physical bounds are unchanged");
  check(controller.bounds.right / controller.rasterScale == 720, "CSS viewport must follow the new logical width");
  view.setPosition(30, 20, 2);
  if (!hwnd) {
    view.setCursorPos(40, 20);
    check(composition.cursor.x == 100 && composition.cursor.y == 50, "pointer scale must follow runtime content scale");
    view.setCursorPos(718, 478);
    check(composition.cursor.x == 1795 && composition.cursor.y == 1195, "runtime bottom-right input must stay inside the same physical bounds");
    check(composition.cursor.x / controller.rasterScale == 718 && composition.cursor.y / controller.rasterScale == 478, "runtime input must round-trip with the updated content scale");
  }
  const auto updates = controller.rasterChanges;
  view.setSurfaceSize(720, 480, 2.5);
  check(controller.rasterChanges == updates, "unchanged frames must not repeat rasterization IPC");
}

int main() {
  auto failed = false;
  for (const auto hwnd : {true, false}) {
    try {
      verifyScale(hwnd);
      std::cout << (hwnd ? "HWND" : "composition") << ": PASS\n";
    } catch (const std::exception& error) {
      failed = true;
      std::cerr << (hwnd ? "HWND" : "composition") << ": " << error.what() << '\n';
    }
  }
  return failed ? 1 : 0;
}
