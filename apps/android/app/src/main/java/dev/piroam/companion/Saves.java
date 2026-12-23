package dev.piroam.companion;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.MediaStore;
import android.util.Base64;
import android.webkit.MimeTypeMap;
import android.webkit.WebView;
import android.widget.Toast;
import androidx.webkit.JavaScriptReplyProxy;
import androidx.webkit.WebMessageCompat;
import androidx.webkit.WebViewCompat;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Semaphore;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Writes the files a page saves, sent piece by piece by {@code assets/saves.js}. The page fetches them, not Android's
 * download manager: a Pi's download address works once, and a picture's is the page's own.
 */
final class Saves implements WebViewCompat.WebMessageListener {
    private static final class Save {
        JavaScriptReplyProxy sender;
        int bytes;
        String name;
        Uri uri;
        File file;
        OutputStream out;
    }

    private final PiActivity activity;
    private final Context context;
    // The page normally waits for each acknowledgement. Bound work even if it doesn't.
    private final Semaphore slots = new Semaphore(8);
    private final Map<String, Save> open = new HashMap<>();
    private final ExecutorService disk = Executors.newSingleThreadExecutor();
    private final Handler main = new Handler(Looper.getMainLooper());

    Saves(PiActivity activity) {
        this.activity = activity;
        this.context = activity.getApplicationContext();
    }

    @Override
    public void onPostMessage(
            WebView view, WebMessageCompat message, Uri origin, boolean mainFrame, JavaScriptReplyProxy reply) {
        String source = origin.toString();
        if (!Shell.canRequest(view.getUrl(), source) || message.getType() != WebMessageCompat.TYPE_STRING) return;
        String text = message.getData();
        if (text == null || text.length() > 270_000 || disk.isShutdown() || !slots.tryAcquire()) return;
        disk.execute(() -> {
            try {
                JSONObject data = new JSONObject(text);
                String id = data.getString("id");
                if (id.length() > 64) return;
                if ("start".equals(data.getString("kind"))) {
                    String name = Shell.fileName(data.optString("name"));
                    main.post(() -> {
                        if (disk.isShutdown()) return;
                        activity.confirm(context.getString(R.string.ask_download, Shell.host(source), name), allowed -> {
                            if (allowed && !disk.isShutdown() && Shell.canRequest(view.getUrl(), source)) {
                                disk.execute(() -> take(id, data, reply));
                            } else {
                                answer(reply, id, false);
                            }
                        });
                    });
                } else {
                    take(id, data, reply);
                }
            } catch (JSONException | RuntimeException malformed) {
                // No valid request to answer.
            } finally {
                slots.release();
            }
        });
    }

    /** Drops what is half written. */
    void close() {
        disk.execute(() -> {
            for (Save save : open.values()) drop(save);
            open.clear();
        });
        disk.shutdown();
    }

    private void take(String id, JSONObject message, JavaScriptReplyProxy reply) {
        Save save = open.get(id);
        // The reply proxy identifies the JS object in one frame, unlike a page-supplied id.
        if (save != null && save.sender != reply) {
            answer(reply, id, false);
            return;
        }
        try {
            switch (message.getString("kind")) {
                case "start":
                    if (save != null || open.size() >= 4) throw new IOException("busy");
                    save = new Save();
                    save.sender = reply;
                    save.name = Shell.fileName(message.optString("name"));
                    open.put(id, save);
                    start(save);
                    tell(context.getString(R.string.saving, save.name));
                    break;
                case "piece":
                    if (save == null) throw new IOException("no such save");
                    byte[] piece = Base64.decode(message.getString("data"), Base64.DEFAULT);
                    save.bytes += piece.length;
                    if (save.bytes > 256 * 1024 * 1024) throw new IOException("too large");
                    save.out.write(piece);
                    break;
                case "end":
                    if (save == null) throw new IOException("no such save");
                    finish(save);
                    open.remove(id);
                    break;
                default:
                    throw new IOException("failed in the page");
            }
            answer(reply, id, true);
        } catch (IOException | JSONException | RuntimeException error) {
            open.remove(id);
            if (save != null) {
                drop(save);
                tell(context.getString(R.string.save_failed, save.name));
            }
            answer(reply, id, false);
        }
    }

    private void start(Save save) throws IOException {
        if (Build.VERSION.SDK_INT >= 29) {
            int dot = save.name.lastIndexOf('.');
            String type = dot < 0 ? null : MimeTypeMap.getSingleton()
                    .getMimeTypeFromExtension(save.name.substring(dot + 1).toLowerCase(java.util.Locale.ROOT));
            ContentValues row = new ContentValues();
            row.put(MediaStore.Downloads.DISPLAY_NAME, save.name);
            row.put(MediaStore.Downloads.MIME_TYPE, type == null ? "application/octet-stream" : type);
            row.put(MediaStore.Downloads.IS_PENDING, 1);
            ContentResolver files = context.getContentResolver();
            save.uri = files.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, row);
            if (save.uri == null) throw new IOException("no place for it");
            save.out = files.openOutputStream(save.uri);
        } else {
            File folder = context.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
            if (folder == null) throw new IOException("no storage");
            save.file = new File(folder, save.name);
            for (int i = 1; save.file.exists(); i++) save.file = new File(folder, i + "-" + save.name);
            save.out = new FileOutputStream(save.file);
        }
        if (save.out == null) throw new IOException("can't write");
    }

    private void finish(Save save) throws IOException {
        save.out.close();
        if (Build.VERSION.SDK_INT >= 29) {
            ContentValues row = new ContentValues();
            row.put(MediaStore.Downloads.IS_PENDING, 0);
            context.getContentResolver().update(save.uri, row, null, null);
            tell(context.getString(R.string.saved_file, save.name));
        } else {
            tell(context.getString(R.string.saved_file_private, save.name));
        }
    }

    private void drop(Save save) {
        try {
            if (save.out != null) save.out.close();
        } catch (IOException ignored) {
            // It is deleted next.
        }
        if (save.uri != null) context.getContentResolver().delete(save.uri, null, null);
        if (save.file != null && !save.file.delete()) save.file.deleteOnExit();
    }

    private void answer(JavaScriptReplyProxy reply, String id, boolean ok) {
        String text = (ok ? "ok " : "no ") + id;
        main.post(() -> {
            try {
                reply.postMessage(text);
            } catch (RuntimeException gone) {
                // The page left meanwhile.
            }
        });
    }

    private void tell(String text) {
        main.post(() -> Toast.makeText(context, text, Toast.LENGTH_SHORT).show());
    }
}
