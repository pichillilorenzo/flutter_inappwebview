package com.pichillilorenzo.flutter_inappwebview_android.webview.in_app_webview;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import android.os.Build;
import android.os.Looper;
import android.webkit.WebResourceResponse;

import com.pichillilorenzo.flutter_inappwebview_android.InAppWebViewFlutterPlugin;
import com.pichillilorenzo.flutter_inappwebview_android.content_blocker.ContentBlocker;
import com.pichillilorenzo.flutter_inappwebview_android.content_blocker.ContentBlockerAction;
import com.pichillilorenzo.flutter_inappwebview_android.content_blocker.ContentBlockerTrigger;
import com.pichillilorenzo.flutter_inappwebview_android.content_blocker.ContentBlockerTriggerResourceType;
import com.pichillilorenzo.flutter_inappwebview_android.types.CustomSchemeResponse;
import com.pichillilorenzo.flutter_inappwebview_android.types.WebResourceRequestExt;
import com.pichillilorenzo.flutter_inappwebview_android.webview.WebViewChannelDelegate;

import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.LooperMode;
import org.robolectric.util.ReflectionHelpers;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.Charset;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

import io.flutter.plugin.common.BinaryMessenger;
import io.flutter.plugin.common.MethodChannel;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 28)
@LooperMode(LooperMode.Mode.PAUSED)
public class CustomSchemeResponseTest {
  private final List<InAppWebView> views = new ArrayList<>();

  private InAppWebView view(Map<String, Object> response) {
    InAppWebView view = new InAppWebView(RuntimeEnvironment.getApplication());
    view.plugin = new InAppWebViewFlutterPlugin();
    view.customSettings.resourceCustomSchemes = Collections.singletonList("plugin-asset");
    view.channelDelegate = new WebViewChannelDelegate(view, new MethodChannel(new EmptyMessenger(), "scheme-test")) {
      @Override public CustomSchemeResponse onLoadResourceWithCustomScheme(WebResourceRequestExt request) {
        return CustomSchemeResponse.fromMap(response);
      }
    };
    views.add(view);
    return view;
  }

  private WebResourceResponse intercept(boolean compat, InAppWebView view) {
    WebResourceRequestExt request = new WebResourceRequestExt(
            "plugin-asset://owner/resource", null, false, false, true, "GET");
    return compat ? new InAppWebViewClientCompat(null).shouldInterceptRequest(view, request)
            : new InAppWebViewClient(null).shouldInterceptRequest(view, request);
  }

  private Map<String, Object> response(byte[] data, String type, String encoding, Map<String, String> headers) {
    Map<String, Object> response = new HashMap<>();
    response.put("data", data);
    response.put("contentType", type);
    response.put("contentEncoding", encoding);
    response.put("headers", headers);
    return response;
  }

  private byte[] bytes(WebResourceResponse response) throws IOException {
    assertNotNull(response);
    assertNotNull(response.getData());
    ByteArrayOutputStream result = new ByteArrayOutputStream();
    byte[] buffer = new byte[32];
    int read;
    while ((read = response.getData().read(buffer)) != -1) result.write(buffer, 0, read);
    response.getData().close();
    return result.toByteArray();
  }

  @After public void dispose() {
    for (InAppWebView view : views) {
      view.dispose();
      view.destroy();
    }
    org.robolectric.Shadows.shadowOf(Looper.getMainLooper()).idle();
  }

  @Test public void bothClientsPreserveCspHeadersAndCharacterEncoding() throws Exception {
    String text = "שלום";
    byte[] encoded = text.getBytes(Charset.forName("windows-1255"));
    Map<String, String> headers = Collections.singletonMap("Content-Security-Policy", "default-src 'none'");
    for (boolean compat : Arrays.asList(false, true)) {
      WebResourceResponse result = intercept(compat, view(response(encoded, "text/plain", "windows-1255", headers)));
      assertEquals(headers, result.getResponseHeaders());
      assertEquals("text/plain", result.getMimeType());
      assertEquals("windows-1255", result.getEncoding());
      assertEquals(text, new String(bytes(result), result.getEncoding()));
      assertEquals(200, result.getStatusCode());
    }
  }

  @Test public void explicitContentTypeAndCharsetOverrideDerivedValues() throws Exception {
    Map<String, String> headers = new HashMap<>();
    headers.put("cOnTeNt-TyPe", "text/javascript; ChArSeT=\"utf-16le\"");
    headers.put("Content-Security-Policy", "default-src 'none'");
    byte[] data = "export {};".getBytes(Charset.forName("utf-16le"));
    for (boolean compat : Arrays.asList(false, true)) {
      WebResourceResponse result = intercept(compat, view(response(data, "text/plain", "utf-8", headers)));
      assertEquals("text/javascript", result.getMimeType());
      assertEquals("utf-16le", result.getEncoding());
      assertEquals(headers, result.getResponseHeaders());
      assertArrayEquals(data, bytes(result));
    }
  }

  @Test public void binaryAndEmptyBodiesRemainSuccessfulAndIndependent() throws Exception {
    for (boolean compat : Arrays.asList(false, true)) {
      for (byte[] data : new byte[][]{new byte[0], {0, 1, (byte) 255}}) {
        InAppWebView owner = view(response(data, "application/octet-stream", "", Collections.singletonMap("X-Owner", "A")));
        InAppWebView peer = view(response(new byte[]{42}, "application/octet-stream", "", Collections.singletonMap("X-Owner", "B")));
        WebResourceResponse result = intercept(compat, owner);
        WebResourceResponse peerResult = intercept(compat, peer);
        assertArrayEquals(data, bytes(result));
        assertArrayEquals(new byte[]{42}, bytes(peerResult));
        assertEquals("A", result.getResponseHeaders().get("X-Owner"));
        assertEquals("B", peerResult.getResponseHeaders().get("X-Owner"));
      }
    }
  }

  @Test public void missingHeadersKeepTheSeparateMimeAndEncoding() throws Exception {
    for (boolean compat : Arrays.asList(false, true)) {
      WebResourceResponse result = intercept(compat, view(response(new byte[]{65}, "text/plain", "utf-8", null)));
      assertEquals("text/plain", result.getMimeType());
      assertEquals("utf-8", result.getEncoding());
      assertArrayEquals(new byte[]{65}, bytes(result));
      assertNull(result.getResponseHeaders());
      assertNull(intercept(compat, view(null)));
    }
  }

  @Test public void contentBlockersUseTheEffectiveMimeTypeInBothClients() throws Exception {
    ContentBlocker scriptBlocker = new ContentBlocker(new ContentBlockerTrigger(
            "plugin-asset://.*", true,
            Collections.singletonList(ContentBlockerTriggerResourceType.SCRIPT),
            null, null, null, null, null),
            ContentBlockerAction.fromMap(Collections.singletonMap("type", "block")));
    for (boolean compat : Arrays.asList(false, true)) {
      InAppWebView script = view(response(new byte[]{65}, "text/plain", "utf-8",
              Collections.singletonMap("Content-Type", "application/javascript")));
      script.customSettings.contentBlockers = new ArrayList<>();
      script.contentBlockerHandler.setRuleList(Collections.singletonList(scriptBlocker));
      WebResourceResponse blocked = intercept(compat, script);
      assertNotNull(blocked);
      assertNull(blocked.getData());

      InAppWebView plain = view(response(new byte[]{65}, "application/javascript", "utf-8",
              Collections.singletonMap("Content-Type", "text/plain")));
      plain.customSettings.contentBlockers = new ArrayList<>();
      plain.contentBlockerHandler.setRuleList(Collections.singletonList(scriptBlocker));
      WebResourceResponse allowed = intercept(compat, plain);
      assertEquals("text/plain", allowed.getMimeType());
      assertArrayEquals(new byte[]{65}, bytes(allowed));
    }
  }

  @Test public void preLollipopKeepsTheLegacyResponseWithoutCallingHeaderApis() throws Exception {
    // Select the guarded API-19 path while retaining the test runner's supported SDK.
    int originalSdk = Build.VERSION.SDK_INT;
    InAppWebView platform = view(response(new byte[]{65}, "text/plain", "utf-8",
            Collections.singletonMap("Content-Type", "application/javascript")));
    InAppWebView compatView = view(response(new byte[]{65}, "text/plain", "utf-8",
            Collections.singletonMap("Content-Type", "application/javascript")));
    try {
      ReflectionHelpers.setStaticField(Build.VERSION.class, "SDK_INT", 19);
      for (boolean compat : Arrays.asList(false, true)) {
        WebResourceResponse result = intercept(compat, compat ? compatView : platform);
        assertEquals("text/plain", result.getMimeType());
        assertEquals("utf-8", result.getEncoding());
        assertArrayEquals(new byte[]{65}, bytes(result));
        assertNull(result.getResponseHeaders());
      }
    } finally {
      ReflectionHelpers.setStaticField(Build.VERSION.class, "SDK_INT", originalSdk);
    }
  }

  private static final class EmptyMessenger implements BinaryMessenger {
    @Override public void send(String channel, ByteBuffer message) { send(channel, message, null); }
    @Override public void send(String channel, ByteBuffer message, BinaryReply reply) { if (reply != null) reply.reply(null); }
    @Override public void setMessageHandler(String channel, BinaryMessageHandler handler) {}
  }
}
