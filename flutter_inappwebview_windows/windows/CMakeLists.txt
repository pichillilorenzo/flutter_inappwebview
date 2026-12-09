# The Flutter tooling requires that developers have a version of Visual Studio
# installed that includes CMake 3.14 or later. You should not increase this
# version, as doing so will cause the plugin to fail to compile for some
# customers of the plugin.
cmake_minimum_required(VERSION 3.14)

set(WIL_VERSION "1.0.260126.7")
set(WEBVIEW_VERSION "1.0.4078.44")
set(NLOHMANN_JSON_VERSION "3.12.0")
set(CPP_WINRT_VERSION "2.0.250303.1")

message(VERBOSE "CMake system version is ${CMAKE_SYSTEM_VERSION} (using SDK ${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION})")

# Project-level configuration.
set(PROJECT_NAME "flutter_inappwebview_windows")
project(${PROJECT_NAME} LANGUAGES CXX)

# Explicitly opt in to modern CMake behaviors to avoid warnings with recent
# versions of CMake.
cmake_policy(VERSION 3.14...3.25)

# This value is used when generating builds using this plugin, so it must
# not be changed
set(PLUGIN_NAME "flutter_inappwebview_windows_plugin")

find_program(NUGET nuget)
if(NOT NUGET)
  message(NOTICE "Nuget is not installed! The flutter_inappwebview_windows plugin requires it. Check https://inappwebview.dev/docs/intro#setup-windows")
endif()

add_custom_target(${PROJECT_NAME}_DEPS ALL)
add_custom_command(
  TARGET ${PROJECT_NAME}_DEPS PRE_BUILD
  COMMAND ${NUGET} install Microsoft.Windows.ImplementationLibrary -Version ${WIL_VERSION} -ExcludeVersion -OutputDirectory ${CMAKE_BINARY_DIR}/packages
  COMMAND ${NUGET} install Microsoft.Windows.CppWinRT -Version ${CPP_WINRT_VERSION} -ExcludeVersion -OutputDirectory ${CMAKE_BINARY_DIR}/packages
  COMMAND ${NUGET} install Microsoft.Web.WebView2 -Version ${WEBVIEW_VERSION} -ExcludeVersion -OutputDirectory ${CMAKE_BINARY_DIR}/packages
  COMMAND ${NUGET} install nlohmann.json -Version ${NLOHMANN_JSON_VERSION} -ExcludeVersion -OutputDirectory ${CMAKE_BINARY_DIR}/packages
)

# Any new source files that you add to the plugin should be added here.
list(APPEND PLUGIN_SOURCES
  "flutter_inappwebview_windows_plugin.cpp"
  "flutter_inappwebview_windows_plugin.h"
  "utils/log.h"
  "utils/defer.h"
  "utils/timer.h"
  "utils/strconv.h"
  "utils/map.h"
  "utils/vector.h"
  "utils/string.h"
  "utils/util.h"
  "utils/flutter.h"
  "utils/base64.cpp"
  "utils/base64.h"
  "utils/uri.h"
  "utils/uuid.h"
  "types/channel_delegate.cpp"
  "types/channel_delegate.h"
  "types/base_callback_result.h"
  "types/one_shot_callback.h"
  "types/pending_resource_creation.h"
  "in_app_webview/webview_lifecycle_state.h"
  "custom_platform_view/surface_pool_slot.h"
  "custom_platform_view/delayed_texture_trim.h"
  "custom_platform_view/shared_texture_surface_pool.h"
  "custom_platform_view/async_resource_build.h"
  "custom_platform_view/background_probe.h"
  "custom_platform_view/module_probe_launcher.h"
  "types/lifetime_token.h"
  "types/url_request.cpp"
  "types/url_request.h"
  "types/navigation_action.cpp"
  "types/navigation_action.h"
  "types/web_resource_error.cpp"
  "types/web_resource_error.h"
  "types/web_resource_request.cpp"
  "types/web_resource_request.h"
  "types/web_resource_response.cpp"
  "types/web_resource_response.h"
  "types/web_history.cpp"
  "types/web_history.h"
  "types/web_history_item.cpp"
  "types/web_history_item.h"
  "types/content_world.cpp"
  "types/content_world.h"
  "types/user_script.cpp"
  "types/user_script.h"
  "types/plugin_script.cpp"
  "types/plugin_script.h"
  "types/size_2d.cpp"
  "types/size_2d.h"
  "types/rect.cpp"
  "types/rect.h"
  "types/callbacks_complete.h"
  "types/screenshot_configuration.cpp"
  "types/screenshot_configuration.h"
  "types/create_window_action.cpp"
  "types/create_window_action.h"
  "types/new_window_requested_args.cpp"
  "types/new_window_requested_args.h"
  "types/window_features.cpp"
  "types/window_features.h"
  "types/ssl_certificate.cpp"
  "types/ssl_certificate.h"
  "types/permission_response.cpp"
  "types/permission_response.h"
  "types/custom_scheme_response.cpp"
  "types/custom_scheme_response.h"
  "types/custom_scheme_registration.cpp"
  "types/custom_scheme_registration.h"
  "types/javascript_handler_function_data.cpp"
  "types/javascript_handler_function_data.h"
  "types/ssl_error.cpp"
  "types/ssl_error.h"
  "types/url_credential.cpp"
  "types/url_credential.h"
  "types/url_protection_space.cpp"
  "types/url_protection_space.h"
  "types/url_authentication_challenge.cpp"
  "types/url_authentication_challenge.h"
  "types/http_authentication_challenge.cpp"
  "types/http_authentication_challenge.h"
  "types/http_auth_response.cpp"
  "types/http_auth_response.h"
  "types/client_cert_challenge.cpp"
  "types/client_cert_challenge.h"
  "types/client_cert_response.cpp"
  "types/client_cert_response.h"
  "types/server_trust_challenge.cpp"
  "types/server_trust_challenge.h"
  "types/server_trust_auth_response.cpp"
  "types/server_trust_auth_response.h"
  "types/security_origin.cpp"
  "types/security_origin.h"
  "types/frame_info.cpp"
  "types/frame_info.h"
  "types/process_failed_detail.cpp"
  "types/process_failed_detail.h"
  "types/render_process_gone_detail.cpp"
  "types/render_process_gone_detail.h"
  "types/download_start_request.cpp"
  "types/download_start_request.h"
  "types/download_start_response.cpp"
  "types/download_start_response.h"
  "types/favicon_changed_request.cpp"
  "types/favicon_changed_request.h"
  "types/favicon_image_format.h"
  "types/launching_external_uri_scheme_request.cpp"
  "types/launching_external_uri_scheme_request.h"
  "types/launching_external_uri_scheme_response.cpp"
  "types/launching_external_uri_scheme_response.h"
  "types/text_direction_kind.h"
  "types/notification_received_request.cpp"
  "types/notification_received_request.h"
  "types/notification_received_response.cpp"
  "types/notification_received_response.h"
  "types/save_as_kind.h"
  "types/save_as_ui_showing_request.cpp"
  "types/save_as_ui_showing_request.h"
  "types/save_as_ui_showing_response.cpp"
  "types/save_as_ui_showing_response.h"
  "types/save_file_security_check_starting_request.cpp"
  "types/save_file_security_check_starting_request.h"
  "types/save_file_security_check_starting_response.cpp"
  "types/save_file_security_check_starting_response.h"
  "types/screen_capture_starting_request.cpp"
  "types/screen_capture_starting_request.h"
  "types/screen_capture_starting_response.cpp"
  "types/screen_capture_starting_response.h"
  "types/web_notification.cpp"
  "types/web_notification.h"
  "types/browser_process_exited_detail.cpp"
  "types/browser_process_exited_detail.h"
  "types/browser_process_info.cpp"
  "types/browser_process_info.h"
  "types/browser_process_infos_changed_detail.cpp"
  "types/browser_process_infos_changed_detail.h"
  "types/physical_key_status.cpp"
  "types/physical_key_status.h"
  "types/accelerator_key_pressed_detail.cpp"
  "types/accelerator_key_pressed_detail.h"
  "custom_platform_view/custom_platform_view.cc"
  "custom_platform_view/webview_drop_target.cc"
  "custom_platform_view/webview_drop_target.h"
  "custom_platform_view/custom_platform_view.h"
  "custom_platform_view/texture_bridge.cc"
  "custom_platform_view/texture_bridge.h"
  "custom_platform_view/graphics_context.cc"
  "custom_platform_view/graphics_context.h"
  "custom_platform_view/util/direct3d11.interop.cc"
  "custom_platform_view/util/direct3d11.interop.h"
  "custom_platform_view/util/rohelper.cc"
  "custom_platform_view/util/rohelper.h"
  "custom_platform_view/util/string_converter.cc"
  "custom_platform_view/util/string_converter.h"
  "custom_platform_view/util/swizzle.h"
  "plugin_scripts_js/plugin_scripts_util.h"
  "plugin_scripts_js/javascript_bridge_js.h"
  "plugin_scripts_js/web_message_channel_js.h"
  "plugin_scripts_js/web_message_listener_js.h"
  "find_interaction/find_interaction_channel_delegate.cpp"
  "find_interaction/find_interaction_channel_delegate.h"
  "find_interaction/find_interaction_controller.cpp"
  "find_interaction/find_interaction_controller.h"
  "web_notification/web_notification_channel_delegate.cpp"
  "web_notification/web_notification_channel_delegate.h"
  "web_notification/web_notification_controller.cpp"
  "web_notification/web_notification_controller.h"
  "print_job/print_job_channel_delegate.cpp"
  "print_job/print_job_channel_delegate.h"
  "print_job/print_job_controller.cpp"
  "print_job/print_job_controller.h"
  "print_job/print_job_info.cpp"
  "print_job/print_job_info.h"
  "print_job/print_job_manager.cpp"
  "print_job/print_job_manager.h"
  "print_job/print_job_settings.cpp"
  "print_job/print_job_settings.h"
  "web_message/web_message_channel.cpp"
  "web_message/web_message_channel.h"
  "web_message/web_message_listener.cpp"
  "web_message/web_message_listener.h"
  "web_message/web_message_listener_channel_delegate.cpp"
  "web_message/web_message_listener_channel_delegate.h"
  "webview_environment/webview_environment_settings.cpp"
  "webview_environment/webview_environment_settings.h"
  "webview_environment/webview_environment.cpp"
  "webview_environment/webview_environment.h"
  "webview_environment/process_infos_result.h"
  "webview_environment/webview_environment_manager.cpp"
  "webview_environment/webview_environment_manager.h"
  "webview_environment/prewarm_operation.h"
  "webview_environment/webview_environment_channel_delegate.cpp"
  "webview_environment/webview_environment_channel_delegate.h"
  "in_app_webview/user_content_controller.cpp"
  "in_app_webview/user_content_controller.h"
  "in_app_webview/in_app_webview_settings.cpp"
  "in_app_webview/in_app_webview_settings.h"
  "in_app_webview/in_app_webview.cpp"
  "in_app_webview/in_app_webview.h"
  "in_app_webview/webview_visibility_state.h"
  "in_app_webview/native_focus.h"
  "in_app_webview/in_app_webview_manager.cpp"
  "in_app_webview/in_app_webview_manager.h"
  "in_app_webview/webview_channel_delegate.cpp"
  "in_app_webview/webview_channel_delegate.h"
  "headless_in_app_webview/headless_in_app_webview.cpp"
  "headless_in_app_webview/headless_in_app_webview.h"
  "headless_in_app_webview/headless_in_app_webview_manager.cpp"
  "headless_in_app_webview/headless_in_app_webview_manager.h"
  "headless_in_app_webview/headless_webview_channel_delegate.cpp"
  "headless_in_app_webview/headless_webview_channel_delegate.h"
  "in_app_browser/in_app_browser_settings.cpp"
  "in_app_browser/in_app_browser_settings.h"
  "in_app_browser/in_app_browser_manager.cpp"
  "in_app_browser/in_app_browser_manager.h"
  "in_app_browser/in_app_browser.cpp"
  "in_app_browser/in_app_browser.h"
  "in_app_browser/in_app_browser_channel_delegate.cpp"
  "in_app_browser/in_app_browser_channel_delegate.h"
  "cookie_manager.cpp"
  "cookie_manager.h"
  "platform_util.cpp"
  "file_drop/file_drop_manager.h"
  "file_drop/file_drop_manager.cpp"
  "platform_util.h"
)

# Define the plugin library target. Its name must not be changed (see comment
# on PLUGIN_NAME above).
add_library(${PLUGIN_NAME} SHARED
  "include/flutter_inappwebview_windows/flutter_inappwebview_windows_plugin_c_api.h"
  "flutter_inappwebview_windows_plugin_c_api.cpp"
  ${PLUGIN_SOURCES}
)

if(NOT FLUTTER_WEBVIEW_WINDOWS_USE_TEXTURE_FALLBACK)
  message(STATUS "Building with D3D texture support.")
  target_compile_definitions("${PLUGIN_NAME}" PRIVATE
    HAVE_FLUTTER_D3D_TEXTURE
  )
  target_sources("${PLUGIN_NAME}" PRIVATE
    "custom_platform_view/texture_bridge_gpu.cc"
    "custom_platform_view/texture_bridge_gpu.h"
    "custom_platform_view/frame_compare_cs.h"
  )
else()
  message(STATUS "Building with fallback PixelBuffer texture.")
  target_sources("${PLUGIN_NAME}" PRIVATE
    "custom_platform_view/texture_bridge_fallback.cc"
    "custom_platform_view/texture_bridge_fallback.h"
    "custom_platform_view/util/cpuid/cpuinfo.cc"
    "custom_platform_view/util/cpuid/cpuinfo.h"
  )
  # Enable AVX2 for pixel buffer conversions
  if(MSVC)
    target_compile_options(${PLUGIN_NAME} PRIVATE "/arch:AVX2")
  endif()
endif()

# Apply a standard set of build settings that are configured in the
# application-level CMakeLists.txt. This can be removed for plugins that want
# full control over build settings.
# apply_standard_settings(${PLUGIN_NAME})
#
# IMPORTANT: The apply_standard_settings function is not used here because it
# is causing the plugin to fail to compile because of the usage of /WX flag.
# So, creating here a custom function to apply the standard settings without the /WX flag.
# Also, added /bigobj flag.
function(FLUTTER_INAPPWEBVIEW_WINDOWS_APPLY_STANDARD_SETTINGS TARGET)
  target_compile_features(${TARGET} PUBLIC cxx_std_17)
  target_compile_options(${TARGET} PRIVATE /W4 /wd"4100" /wd"4458")
  target_compile_options(${TARGET} PRIVATE /EHsc)
  # Newer MSVC releases reject code that permissive mode still accepts.
  target_compile_options(${TARGET} PRIVATE /permissive-)
  target_compile_options(${TARGET} PRIVATE /bigobj)
  target_compile_definitions(${TARGET} PRIVATE "_HAS_EXCEPTIONS=0")
  target_compile_definitions(${TARGET} PRIVATE "$<$<CONFIG:Debug>:_DEBUG>")
endfunction()
flutter_inappwebview_windows_apply_standard_settings(${PLUGIN_NAME})

# C++/WinRT still includes <experimental/coroutine> in C++17 mode. Newer MSVC
# releases require this compatibility opt-in until the plugin moves to C++20.
target_compile_definitions(${PLUGIN_NAME} PRIVATE
  "_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS")

target_link_libraries(${PLUGIN_NAME} PRIVATE ${CMAKE_BINARY_DIR}/packages/Microsoft.Web.WebView2/build/native/Microsoft.Web.WebView2.targets)
target_link_libraries(${PLUGIN_NAME} PRIVATE ${CMAKE_BINARY_DIR}/packages/Microsoft.Windows.ImplementationLibrary/build/native/Microsoft.Windows.ImplementationLibrary.targets)
target_link_libraries(${PLUGIN_NAME} PRIVATE ${CMAKE_BINARY_DIR}/packages/nlohmann.json/build/native/nlohmann.json.targets)

# Symbols are hidden by default to reduce the chance of accidental conflicts
# between plugins. This should not be removed; any symbols that should be
# exported should be explicitly exported with the FLUTTER_PLUGIN_EXPORT macro.
set_target_properties(${PLUGIN_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(${PLUGIN_NAME} PRIVATE FLUTTER_PLUGIN_IMPL)

# Source include directories and library dependencies. Add any plugin-specific
# dependencies here.
target_include_directories(${PLUGIN_NAME} INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(${PLUGIN_NAME} PRIVATE flutter flutter_wrapper_plugin)
# OLE drag and drop (RegisterDragDrop/OleInitialize) for WebViewDropTarget.
target_link_libraries(${PLUGIN_NAME} PRIVATE ole32)

# List of absolute paths to libraries that should be bundled with the plugin.
# This list could contain prebuilt libraries, or libraries created by an
# external build triggered from this build file.
set(flutter_inappwebview_windows_bundled_libraries
  PARENT_SCOPE
)

# === Tests ===
# These unit tests can be run from a terminal after building the example, or
# from Visual Studio after opening the generated solution file.

# Only enable test builds when building the example (which sets this variable)
# so that plugin clients aren't building the tests.
if (${include_${PROJECT_NAME}_tests})
set(TEST_RUNNER "${PROJECT_NAME}_test")
enable_testing()

# Add the Google Test dependency.
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
# Disable install commands for gtest so it doesn't end up in the bundle.
set(INSTALL_GTEST OFF CACHE BOOL "Disable installation of googletest" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(${TEST_RUNNER}
  test/flutter_inappwebview_windows_plugin_test.cpp
  test/pending_resource_creation_test.cpp
  custom_platform_view/util/rohelper.cc
  types/custom_scheme_registration.cpp
  types/new_window_requested_args.cpp
)
# A real dynamically loaded DLL exercises the background callback's module lease.
add_library(probe_fixture SHARED test/module_probe_launcher_fixture.cpp)
apply_standard_settings(probe_fixture)
add_dependencies(${TEST_RUNNER} probe_fixture)
apply_standard_settings(${TEST_RUNNER})
target_include_directories(${TEST_RUNNER} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(${TEST_RUNNER} PRIVATE flutter flutter_wrapper_plugin gtest_main)
target_link_libraries(${TEST_RUNNER} PRIVATE ${CMAKE_BINARY_DIR}/packages/Microsoft.Web.WebView2/build/native/Microsoft.Web.WebView2.targets)
target_link_libraries(${TEST_RUNNER} PRIVATE ${CMAKE_BINARY_DIR}/packages/Microsoft.Windows.ImplementationLibrary/build/native/Microsoft.Windows.ImplementationLibrary.targets)
target_link_libraries(${TEST_RUNNER} PRIVATE ole32)
target_link_libraries(${TEST_RUNNER} PRIVATE ${CMAKE_BINARY_DIR}/packages/nlohmann.json/build/native/nlohmann.json.targets)

# Enable automatic test discovery. The default 5s DISCOVERY_TIMEOUT is
# marginal on cold CI runners (antivirus scans the fresh executable) and
# was observed killing --gtest_list_tests mid-print.
include(GoogleTest)
gtest_discover_tests(${TEST_RUNNER} DISCOVERY_TIMEOUT 60
  PROPERTIES TIMEOUT 30)

# Exercise the shipped bytecode on software Direct3D, independently of Flutter
# and of whether the build uses the GPU or PixelBuffer bridge.
# MSVC repeats the target name in intermediate manifest paths. Including the
# full plugin name here exceeds MAX_PATH in the example's nested CI build.
set(SHADER_TEST_RUNNER "inappwebview_frame_compare_test")
add_executable(${SHADER_TEST_RUNNER}
  test/frame_compare_shader_test.cpp
  test/shared_texture_surface_pool_test.cpp
)
apply_standard_settings(${SHADER_TEST_RUNNER})
target_include_directories(${SHADER_TEST_RUNNER} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(${SHADER_TEST_RUNNER} PRIVATE d3d11 gtest_main)
target_link_libraries(${SHADER_TEST_RUNNER} PRIVATE windowsapp)
target_compile_definitions(${SHADER_TEST_RUNNER} PRIVATE
  "_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS")
gtest_discover_tests(${SHADER_TEST_RUNNER} DISCOVERY_TIMEOUT 60)

# Run the actual configured bridge against a live Windows.Graphics.Capture
# session. The existing CI matrix exercises the GPU and PixelBuffer variants.
set(CAPTURE_TEST_RUNNER "capture_bridge_test")
add_executable(${CAPTURE_TEST_RUNNER}
  test/capture_bridge_test.cpp
  custom_platform_view/texture_bridge.cc
  custom_platform_view/graphics_context.cc
  custom_platform_view/util/direct3d11.interop.cc
  custom_platform_view/util/rohelper.cc
)
if(FLUTTER_WEBVIEW_WINDOWS_USE_TEXTURE_FALLBACK)
  target_sources(${CAPTURE_TEST_RUNNER} PRIVATE
    custom_platform_view/texture_bridge_fallback.cc
    custom_platform_view/util/cpuid/cpuinfo.cc)
  target_compile_options(${CAPTURE_TEST_RUNNER} PRIVATE "/arch:AVX2")
else()
  target_sources(${CAPTURE_TEST_RUNNER} PRIVATE custom_platform_view/texture_bridge_gpu.cc)
  target_compile_definitions(${CAPTURE_TEST_RUNNER} PRIVATE HAVE_FLUTTER_D3D_TEXTURE)
endif()
flutter_inappwebview_windows_apply_standard_settings(${CAPTURE_TEST_RUNNER})
target_compile_definitions(${CAPTURE_TEST_RUNNER} PRIVATE
  "_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS")
target_include_directories(${CAPTURE_TEST_RUNNER} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(${CAPTURE_TEST_RUNNER} PRIVATE
  flutter flutter_wrapper_plugin d3d11 ole32 windowsapp gtest_main)
gtest_discover_tests(${CAPTURE_TEST_RUNNER} DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 60)
endif()
