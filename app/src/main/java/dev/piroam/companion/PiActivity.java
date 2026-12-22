package dev.piroam.companion;

import android.Manifest;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Message;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.webkit.CookieManager;
import android.webkit.PermissionRequest;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.TextView;
import android.widget.Toast;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;

/** Radius and the Pis in it, filling the screen. Links to other sites go to the browser. */
public final class PiActivity extends Activity {
    private static final String PREFERENCES = "radius";
    private static final String LAST = "last";
    private static final String ADDRESS = "address";
    private static final int CHOOSE_FILES = 1;
    private static final int ASK_MICROPHONE = 2;

    private WebView web;
    private Saves saves;
    private View offline;
    private View site;
    private TextView siteHost;
    private ValueCallback<Uri[]> choosing;
    private PermissionRequest microphone;
    private boolean failed;

    static void open(Activity from, String address) {
        from.startActivity(new Intent(from, PiActivity.class).putExtra(ADDRESS, address));
    }

    /** The Pi's page last open, or null. */
    static String last(Context context) {
        return Shell.remembered(preferences(context).getString(LAST, null));
    }

    static void forget(Context context) {
        preferences(context).edit().remove(LAST).apply();
    }

    private static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences(PREFERENCES, MODE_PRIVATE);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        setContentView(R.layout.activity_pi);
        offline = findViewById(R.id.offline);
        site = findViewById(R.id.site);
        siteHost = findViewById(R.id.site_host);
        findViewById(R.id.retry).setOnClickListener(v -> web.reload());
        findViewById(R.id.site_close).setOnClickListener(v -> web.loadUrl(Connections.RADIUS + "/"));
        if (Build.VERSION.SDK_INT >= 30) {
            findViewById(R.id.root).setOnApplyWindowInsetsListener((view, insets) -> {
                Insets edges = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                view.setPadding(edges.left, edges.top, edges.right, edges.bottom);
                return WindowInsets.CONSUMED;
            });
        }

        web = new WebView(this);
        web.setId(R.id.web);
        web.setBackgroundColor(getColor(R.color.pi_paper));
        ((ViewGroup) findViewById(R.id.page)).addView(web, 0, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        WebSettings settings = web.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setSupportMultipleWindows(true);
        settings.setJavaScriptCanOpenWindowsAutomatically(true);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setAllowFileAccess(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        CookieManager.getInstance().setAcceptCookie(true);
        // A Pi's page is another site than the Radius page it is framed in, and its access is a cookie.
        CookieManager.getInstance().setAcceptThirdPartyCookies(web, true);
        web.setWebViewClient(new Pages());
        web.setWebChromeClient(new Chrome());
        connectSaves();

        if (state == null || web.restoreState(state) == null) {
            String address = getIntent().getStringExtra(ADDRESS);
            web.loadUrl(Shell.isRadius(address) ? address : Connections.RADIUS + "/");
        }
    }

    private void connectSaves() {
        saves = new Saves(this);
        if (!WebViewFeature.isFeatureSupported(WebViewFeature.WEB_MESSAGE_LISTENER)
                || !WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT)) return;
        Set<String> origins = new HashSet<>(Arrays.asList(Connections.RADIUS, "https://*.rdtun.com"));
        WebViewCompat.addWebMessageListener(web, "piRoamSaves", origins, saves);
        try (InputStream in = getAssets().open("saves.js")) {
            ByteArrayOutputStream script = new ByteArrayOutputStream();
            byte[] piece = new byte[4096];
            for (int n = in.read(piece); n > 0; n = in.read(piece)) script.write(piece, 0, n);
            WebViewCompat.addDocumentStartJavaScript(web, script.toString("UTF-8"), origins);
        } catch (IOException missing) {
            throw new IllegalStateException(missing);
        }
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        web.saveState(state);
    }

    @Override
    protected void onPause() {
        super.onPause();
        CookieManager.getInstance().flush();
    }

    @Override
    protected void onDestroy() {
        if (choosing != null) choosing.onReceiveValue(null);
        saves.close();
        ((ViewGroup) web.getParent()).removeView(web);
        web.destroy();
        super.onDestroy();
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        if (web.canGoBack()) web.goBack();
        else super.onBackPressed();
    }

    /** Opens {@code uri} outside the app. Never an {@code intent:} address, which could name any app's insides. */
    private void openOutside(Uri uri) {
        String scheme = uri.getScheme() == null ? "" : uri.getScheme().toLowerCase(java.util.Locale.ROOT);
        if (!Arrays.asList("https", "http", "mailto", "tel").contains(scheme)) return;
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, uri).addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (ActivityNotFoundException | SecurityException error) {
            Toast.makeText(this, R.string.no_app, Toast.LENGTH_LONG).show();
        }
    }

    private final class Pages extends WebViewClient {
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            if (!request.isForMainFrame()) return false;
            String url = request.getUrl().toString();
            if (Shell.isRadius(url)) return false;
            // Signing in may lead through another service: Radius sends the page there, and that service on.
            boolean signingIn = request.isRedirect() || !Shell.isTrusted(view.getUrl());
            if (signingIn && !Shell.host(url).isEmpty()) return false;
            openOutside(request.getUrl());
            return true;
        }

        @Override
        public void onPageStarted(WebView view, String url, Bitmap icon) {
            failed = false;
            boolean other = !Shell.isRadius(url);
            site.setVisibility(other ? View.VISIBLE : View.GONE);
            siteHost.setText(Shell.host(url));
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            if (failed) return;
            offline.setVisibility(View.GONE);
            web.setVisibility(View.VISIBLE);
        }

        @Override
        public void doUpdateVisitedHistory(WebView view, String url, boolean reload) {
            String last = Shell.remembered(url);
            if (last != null) preferences(PiActivity.this).edit().putString(LAST, last).apply();
        }

        @Override
        public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
            if (!request.isForMainFrame()) return;
            failed = true;
            offline.setVisibility(View.VISIBLE);
            web.setVisibility(View.INVISIBLE);
        }

        @Override
        public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
            // Android took the page's memory, or it crashed: open it again where it was.
            String last = last(PiActivity.this);
            finish();
            open(PiActivity.this, last == null ? Connections.RADIUS + "/" : last);
            return true;
        }
    }

    private final class Chrome extends WebChromeClient {
        @Override
        public boolean onCreateWindow(WebView view, boolean dialog, boolean gesture, Message result) {
            if (!gesture) return false;
            // The new window's address arrives only once it loads: this one waits for it, and never shows.
            WebView window = new WebView(PiActivity.this);
            window.setWebViewClient(new WebViewClient() {
                private boolean done;

                private void go(Uri uri) {
                    if (done || "about".equals(uri.getScheme())) return;
                    done = true;
                    if (Shell.isRadius(uri.toString())) web.loadUrl(uri.toString());
                    else openOutside(uri);
                    web.post(window::destroy);
                }

                @Override
                public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                    go(request.getUrl());
                    return true;
                }

                @Override
                public void onPageStarted(WebView view, String url, Bitmap icon) {
                    if (url != null) go(Uri.parse(url));
                }
            });
            ((WebView.WebViewTransport) result.obj).setWebView(window);
            result.sendToTarget();
            return true;
        }

        @Override
        public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback, FileChooserParams params) {
            if (choosing != null) choosing.onReceiveValue(null);
            choosing = callback;
            Intent choose = new Intent(Intent.ACTION_GET_CONTENT)
                    .addCategory(Intent.CATEGORY_OPENABLE)
                    .setType("*/*")
                    .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, params.getMode() == FileChooserParams.MODE_OPEN_MULTIPLE);
            String[] types = Arrays.stream(params.getAcceptTypes()).filter(t -> t.contains("/")).toArray(String[]::new);
            if (types.length > 0 && types.length == params.getAcceptTypes().length) {
                choose.putExtra(Intent.EXTRA_MIME_TYPES, types);
            }
            try {
                startActivityForResult(choose, CHOOSE_FILES);
                return true;
            } catch (ActivityNotFoundException error) {
                choosing = null;
                return false;
            }
        }

        @Override
        public void onPermissionRequest(PermissionRequest request) {
            boolean audioOnly = Arrays.equals(
                    request.getResources(), new String[] {PermissionRequest.RESOURCE_AUDIO_CAPTURE});
            if (!audioOnly || !Shell.isTrusted(request.getOrigin().toString())) {
                request.deny();
            } else if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) {
                request.grant(request.getResources());
            } else {
                if (microphone != null) microphone.deny();
                microphone = request;
                requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, ASK_MICROPHONE);
            }
        }

        @Override
        public void onPermissionRequestCanceled(PermissionRequest request) {
            if (microphone == request) microphone = null;
        }
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if (code != ASK_MICROPHONE || microphone == null) return;
        if (results.length > 0 && results[0] == PackageManager.PERMISSION_GRANTED) {
            microphone.grant(microphone.getResources());
        } else {
            microphone.deny();
            Toast.makeText(this, R.string.no_microphone, Toast.LENGTH_LONG).show();
        }
        microphone = null;
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code != CHOOSE_FILES || choosing == null) return;
        Uri[] files = null;
        if (result == RESULT_OK && data != null) {
            ClipData several = data.getClipData();
            if (several != null) {
                files = new Uri[several.getItemCount()];
                for (int i = 0; i < files.length; i++) files[i] = several.getItemAt(i).getUri();
            } else if (data.getData() != null) {
                files = new Uri[] {data.getData()};
            }
        }
        if (files != null) {
            for (Uri file : files) {
                // Only files another app offers, never one of this app's own.
                if (!"content".equals(file.getScheme())) files = null;
                if (files == null) break;
            }
        }
        choosing.onReceiveValue(files);
        choosing = null;
    }
}
