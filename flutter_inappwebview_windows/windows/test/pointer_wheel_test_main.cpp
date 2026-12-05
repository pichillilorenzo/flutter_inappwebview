using flutter_inappwebview_plugin::InAppWebView;

void check(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

int main() {
  try {
    Composition composition;
    InAppWebView view;
    // HWND receives native input directly, so forwarding must be a no-op.
    view.setScrollDelta(120, -120, true);
    view.webViewCompositionController = &composition;
    view.settings->scrollMultiplier = 3;
    view.virtualKeys_.keys = 1;  // A held mouse button must survive zoom input.
    view.setScrollDelta(5, -7);
    check(composition.inputs.size() == 2, "both scroll axes must be forwarded");
    check(composition.inputs[0].kind == COREWEBVIEW2_MOUSE_EVENT_KIND_HORIZONTAL_WHEEL &&
          composition.inputs[0].data == 15, "horizontal scroll keeps its sign and multiplier");
    check(composition.inputs[1].kind == COREWEBVIEW2_MOUSE_EVENT_KIND_WHEEL &&
          composition.inputs[1].data == static_cast<UINT32>(int32_t{-21}),
          "negative wheel data must be sign extended to UINT32");
    view.setScrollDelta(0, 120, true);
    check(composition.inputs.back().data == 120, "pinch must ignore scrollMultiplier");
    check(composition.inputs.back().keys == 9, "pinch adds Ctrl and preserves held buttons");
    check(view.virtualKeys_.keys == 1, "synthetic Ctrl must not stick after pinch");
    check(composition.inputs.back().point.x == 40 && composition.inputs.back().point.y == 60,
          "wheel must use the cursor position already mapped to device pixels");
    view.setScrollDelta(0, 1);
    check(composition.inputs.back().keys == 1, "subsequent scrolling must not inherit Ctrl");

    view.settings->scrollMultiplier = 1;
    view.setScrollDelta(1e100, -1e100);
    check(composition.inputs[composition.inputs.size() - 2].data == 32767,
          "large positive deltas must saturate without integer overflow");
    check(composition.inputs.back().data == static_cast<UINT32>(int32_t{-32768}),
          "large negative deltas must saturate without changing sign");
    auto count = composition.inputs.size();
    view.setScrollDelta(std::numeric_limits<double>::infinity(),
                        std::numeric_limits<double>::quiet_NaN());
    check(composition.inputs.size() == count, "non-finite wheel input must be ignored");
    view.settings->scrollMultiplier = std::numeric_limits<double>::infinity();
    view.setScrollDelta(0, 120, true);
    check(composition.inputs.back().data == 120, "pinch must not use an invalid scroll multiplier");

    view.settings->pinchZoomEnabled = false;
    count = composition.inputs.size();
    view.setScrollDelta(0, 120, true);
    check(composition.inputs.size() == count, "disabled pinch must not become Ctrl+wheel zoom");
    view.settings->scrollMultiplier = 1;
    view.virtualKeys_.keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_CONTROL;
    view.setScrollDelta(0, -120);
    check(composition.inputs.size() == count + 1 && composition.inputs.back().keys == 9,
          "disabling pinch must preserve physical Ctrl+wheel input");
    view.settings->pinchZoomEnabled = true;
    view.setScrollDelta(0, 120, true);
    check(composition.inputs.size() == count + 2, "re-enabling pinch must take effect immediately");
    std::cout << "production pointer wheel forwarding: PASS\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
