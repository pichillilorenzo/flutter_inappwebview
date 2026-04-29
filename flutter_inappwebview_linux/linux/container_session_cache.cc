#include "container_session_cache.h"

#include <system_error>

#include "proxy_manager.h"
#include "utils/util.h"

namespace flutter_inappwebview_plugin {

std::unordered_map<std::string, WebKitNetworkSession*>&
container_session_cache() {
  static std::unordered_map<std::string, WebKitNetworkSession*> cache;
  return cache;
}

// Containers live under the app's own ID, as the credential database and the
// content filters do: $XDG_DATA_HOME/flutter_inappwebview/<app-id>/containers
// and the same under $XDG_CACHE_HOME. Without the app ID every app on the
// plugin would share one folder, so two apps naming a container alike would
// share its cookies and storage.
std::filesystem::path container_data_root() {
  return std::filesystem::path(g_get_user_data_dir()) / "flutter_inappwebview" /
         resolve_application_id_sanitized() / "containers";
}

std::filesystem::path container_cache_root() {
  return std::filesystem::path(g_get_user_cache_dir()) /
         "flutter_inappwebview" / resolve_application_id_sanitized() /
         "containers";
}

WebKitNetworkSession* get_or_create_container_session(const std::string& id) {
  auto& cache = container_session_cache();
  auto it = cache.find(id);
  if (it != cache.end()) return it->second;

  const auto data_dir = container_data_root() / id / "data";
  const auto cache_dir = container_cache_root() / id / "cache";
  std::error_code ec;
  std::filesystem::create_directories(data_dir, ec);
  std::filesystem::create_directories(cache_dir, ec);

  WebKitNetworkSession* session =
      webkit_network_session_new(data_dir.c_str(), cache_dir.c_str());
  if (session == nullptr) return nullptr;

  // A fresh session starts in WEBKIT_NETWORK_PROXY_MODE_DEFAULT (system
  // proxy), and ProxyManager only reaches the sessions cached when
  // setProxyOverride ran. This session is created lazily, the first time a
  // WebView joins this container, so it picks its proxy up here.
  //
  // The container's own pin wins over the process-wide override: a site that
  // chose a proxy gets that proxy, and only a site that chose none follows
  // the global one.
  apply_container_proxy(id, session);

  // The cache holds the canonical reference. Each call site that uses
  // the returned session takes its own ref via g_object_new's
  // "network-session" property handling.
  cache.emplace(id, session);
  return session;
}

}  // namespace flutter_inappwebview_plugin
