package dev.piroam.companion;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Message;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.webkit.ConsoleMessage;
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
import androidx.webkit.WebMessageCompat;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;
import java.util.function.Consumer;
import org.json.JSONException;
import org.json.JSONObject;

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
    private boolean picking;
    private AlertDialog prompt;
    private PermissionRequest microphone;
    private boolean askingAndroid;
    private boolean failed;
    private int top;
    private int bottom;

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
        top = bottom = getColor(R.color.pi_paper);
        findViewById(R.id.retry).setOnClickListener(v -> web.reload());
        findViewById(R.id.site_close).setOnClickListener(v -> web.loadUrl(Connections.RADIUS + "/"));
        if (Build.VERSION.SDK_INT >= 30) {
            findViewById(R.id.root).setOnApplyWindowInsetsListener((view, insets) -> {
                Insets edges = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                view.setPadding(edges.left, edges.top, edges.right, edges.bottom);
                showBars();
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
        settings.setAllowContentAccess(false);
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
        WebViewCompat.addWebMessageListener(web, "piRoamLook", origins, (view, message, origin, mainFrame, reply) -> {
            if (Shell.canRequest(view.getUrl(), origin.toString()) && message.getType() == WebMessageCompat.TYPE_STRING) {
                String text = message.getData();
                if (text != null && text.length() <= 256) look(text);
            }
        });
        addScript("saves.js", origins);
        addScript("look.js", origins);
    }

    private void addScript(String name, Set<String> origins) {
        try (InputStream in = getAssets().open(name)) {
            ByteArrayOutputStream script = new ByteArrayOutputStream();
            byte[] piece = new byte[4096];
            for (int n = in.read(piece); n > 0; n = in.read(piece)) script.write(piece, 0, n);
            WebViewCompat.addDocumentStartJavaScript(web, script.toString("UTF-8"), origins);
        } catch (IOException missing) {
            throw new IllegalStateException(missing);
        }
    }

    /** Colors the bars as the page is at its top and bottom: what a frame covers, the page in the frame says. */
    private void look(String text) {
        try {
            JSONObject look = new JSONObject(text);
            if (look.has("top")) top = 0xFF000000 | look.getInt("top");
            if (look.has("bottom")) bottom = 0xFF000000 | look.getInt("bottom");
        } catch (JSONException | RuntimeException malformed) {
            return;
        }
        showBars();
    }

    @SuppressWarnings("deprecation")
    private void showBars() {
        boolean own = site.getVisibility() == View.VISIBLE || offline.getVisibility() == View.VISIBLE;
        int paper = getColor(R.color.pi_paper);
        int above = own ? paper : top;
        int below = offline.getVisibility() == View.VISIBLE ? paper : bottom;
        // The bars are clear from Android 15 and these views show behind them; before, the bars have a color.
        getWindow().setStatusBarColor(above);
        getWindow().setNavigationBarColor(below);
        View root = findViewById(R.id.root);
        LayerDrawable halves = new LayerDrawable(new Drawable[] {new ColorDrawable(below), new ColorDrawable(above)});
        halves.setLayerGravity(1, Gravity.TOP | Gravity.FILL_HORIZONTAL);
        halves.setLayerHeight(1, root.getPaddingTop());
        int[] padding = {root.getPaddingLeft(), root.getPaddingTop(), root.getPaddingRight(), root.getPaddingBottom()};
        root.setBackground(halves);
        // A background may bring padding of its own.
        root.setPadding(padding[0], padding[1], padding[2], padding[3]);
        View decor = getWindow().getDecorView();
        int flags = decor.getSystemUiVisibility()
                & ~(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        if (Color.luminance(above) > 0.4f) flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
        if (Color.luminance(below) > 0.4f) flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        decor.setSystemUiVisibility(flags);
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
        cancelRequests();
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
            cancelRequests();
            failed = false;
            boolean other = !Shell.isRadius(url);
            site.setVisibility(other ? View.VISIBLE : View.GONE);
            siteHost.setText(Shell.host(url));
            showBars();
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            if (failed) return;
            offline.setVisibility(View.GONE);
            web.setVisibility(View.VISIBLE);
            showBars();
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
            showBars();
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
        // Console errors can contain one-time URLs. Don't forward page output to logcat.
        @Override
        public boolean onConsoleMessage(ConsoleMessage message) {
            return true;
        }

        @Override
        public boolean onCreateWindow(WebView view, boolean dialog, boolean gesture, Message result) {
            if (!gesture) return false;
            // The new window's address arrives only once it loads: this one waits for it, and never shows.
            WebView window = new WebView(PiActivity.this);
            window.getSettings().setAllowFileAccess(false);
            window.getSettings().setAllowContentAccess(false);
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
            // WebChromeClient exposes the top URL, not the requesting frame. Always use the system picker.
            if (picking || !Shell.isRadius(view.getUrl())) return false;
            choosing = callback;
            Intent choose = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE)
                    .setType("*/*")
                    .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, params.getMode() == FileChooserParams.MODE_OPEN_MULTIPLE);
            String[] types = Arrays.stream(params.getAcceptTypes()).filter(t -> t.contains("/")).toArray(String[]::new);
            if (types.length > 0 && types.length == params.getAcceptTypes().length) {
                choose.putExtra(Intent.EXTRA_MIME_TYPES, types);
            }
            try {
                startActivityForResult(choose, CHOOSE_FILES);
                picking = true;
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
            String origin = request.getOrigin().toString();
            if (!audioOnly || microphone != null || askingAndroid || !Shell.canRequest(web.getUrl(), origin)) {
                request.deny();
                return;
            }
            // The Android grant belongs to the whole app. It says nothing about this particular Pi.
            microphone = request;
            confirm(getString(R.string.ask_microphone, Shell.host(origin)), allowed -> {
                if (microphone != request) return;
                if (allowed && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                    askingAndroid = true;
                    requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, ASK_MICROPHONE);
                } else {
                    finishMicrophone(allowed);
                }
            });
        }

        @Override
        public void onPermissionRequestCanceled(PermissionRequest request) {
            if (microphone != request) return;
            microphone = null;
            if (!askingAndroid && prompt != null) prompt.cancel();
        }
    }

    /** One native confirmation at a time. A page cannot approve its own request. */
    void confirm(String message, Consumer<Boolean> answer) {
        if (prompt != null || askingAndroid || !hasWindowFocus() || isFinishing() || isDestroyed()) {
            answer.accept(false);
            return;
        }
        prompt = new AlertDialog.Builder(this)
                .setMessage(message)
                .setNegativeButton(R.string.cancel, (dialog, which) -> answer.accept(false))
                .setPositiveButton(android.R.string.ok, (dialog, which) -> answer.accept(true))
                .setOnCancelListener(dialog -> answer.accept(false))
                .setOnDismissListener(dialog -> { if (prompt == dialog) prompt = null; })
                .show();
    }

    private void cancelRequests() {
        if (prompt != null) prompt.cancel();
        finishMicrophone(false);
        if (choosing != null) choosing.onReceiveValue(null);
        choosing = null;
    }

    private void finishMicrophone(boolean allowed) {
        PermissionRequest request = microphone;
        microphone = null;
        if (request == null) return;
        if (allowed && Shell.canRequest(web.getUrl(), request.getOrigin().toString())) {
            request.grant(new String[] {PermissionRequest.RESOURCE_AUDIO_CAPTURE});
        } else {
            request.deny();
        }
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if (code != ASK_MICROPHONE || !askingAndroid) return;
        askingAndroid = false;
        boolean granted = results.length > 0 && results[0] == PackageManager.PERMISSION_GRANTED;
        if (!granted) Toast.makeText(this, R.string.no_microphone, Toast.LENGTH_LONG).show();
        finishMicrophone(granted);
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code != CHOOSE_FILES) return;
        picking = false;
        if (choosing == null) return;
        Uri[] files = null;
        if (result == RESULT_OK && data != null && Shell.isRadius(web.getUrl())) {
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
                if (file == null || !"content".equals(file.getScheme())) {
                    files = null;
                    break;
                }
            }
        }
        choosing.onReceiveValue(files);
        choosing = null;
    }
}
