package com.pichillilorenzo.flutter_inappwebview_android.webview.in_app_webview;

import android.webkit.CookieManager;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Writes cookies to disk without blocking the main thread.
 *
 * {@link CookieManager#flush()} blocks its caller until the write is done, which
 * caused ANRs when it was called directly from onPageFinished.
 */
final class CookieFlusher {
  private static final ExecutorService EXECUTOR = Executors.newSingleThreadExecutor(runnable -> {
    Thread thread = new Thread(runnable, "IAWebViewCookieFlush");
    thread.setDaemon(true);
    return thread;
  });

  private CookieFlusher() {}

  /** Must be called once the WebView is initialized, e.g. from a WebViewClient callback. */
  static void flushInBackground() {
    // Resolved on the calling thread, so that only the blocking write moves off it.
    final CookieManager cookieManager = CookieManager.getInstance();
    EXECUTOR.execute(cookieManager::flush);
  }
}
