package dev.piroam.companion;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Insets;
import android.os.Build;
import android.os.Bundle;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.webkit.CookieManager;
import android.webkit.WebStorage;
import android.widget.Button;
import android.widget.EditText;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * The start screen: opens Radius in the app, or a saved Pi in the browser. It keeps only names and checked origins, and ignores what
 * its intent carries.
 */
public final class MainActivity extends Activity {
    private static final String PREFERENCES = "connections";
    private static final String SAVED = "saved";
    private static final int COLUMN_DP = 520;
    private static final int MARGIN_DP = 20;

    private static final String STATE_FORM = "form";
    private static final String STATE_NAME_ERROR = "nameError";
    private static final String STATE_ADDRESS_ERROR = "addressError";
    private static final String STATE_REMOVED_LABEL = "removedLabel";
    private static final String STATE_REMOVED_ORIGIN = "removedOrigin";
    private static final String STATE_REMOVED_INDEX = "removedIndex";

    private static final class Pi {
        final String label;
        final String origin;

        Pi(String label, String origin) {
            this.label = label;
            this.origin = origin;
        }

        String host() {
            return origin.substring("https://".length());
        }
    }

    private final List<Pi> pis = new ArrayList<>();
    /** What Undo brings back, or null. */
    private Pi removed;
    private int removedIndex;

    private View content;
    private ViewGroup list;
    private View empty;
    private View notice;
    private TextView noticeText;
    private View undo;
    private View add;
    private View form;
    private EditText name;
    private TextView nameError;
    private EditText address;
    private TextView addressError;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        setContentView(R.layout.activity_main);
        content = findViewById(R.id.content);
        list = findViewById(R.id.pis);
        empty = findViewById(R.id.empty);
        notice = findViewById(R.id.notice);
        noticeText = findViewById(R.id.notice_text);
        undo = findViewById(R.id.undo);
        add = findViewById(R.id.add);
        form = findViewById(R.id.form);
        name = findViewById(R.id.name);
        nameError = findViewById(R.id.name_error);
        address = findViewById(R.id.address);
        addressError = findViewById(R.id.address_error);

        fitWindow();
        list.setClipToOutline(true);
        connectError(name, nameError);
        connectError(address, addressError);

        findViewById(R.id.open_radius).setOnClickListener(v -> PiActivity.open(this, Connections.RADIUS + "/"));
        findViewById(R.id.sign_out).setOnClickListener(v -> askSignOut());
        add.setOnClickListener(v -> openForm());
        findViewById(R.id.cancel).setOnClickListener(v -> closeForm());
        findViewById(R.id.save).setOnClickListener(v -> save());
        undo.setOnClickListener(v -> undoRemove());
        address.setOnEditorActionListener(
                (v, action, event) -> {
                    if (action != EditorInfo.IME_ACTION_DONE) return false;
                    save();
                    return true;
                });

        // From the launcher, straight back to the Pi last open. Back from it comes here, as does the shortcut.
        String last = PiActivity.last(this);
        if (state == null && last != null && getIntent().hasCategory(Intent.CATEGORY_LAUNCHER)) {
            PiActivity.open(this, last);
        }
    }

    private void askSignOut() {
        new AlertDialog.Builder(this)
                .setMessage(R.string.sign_out_ask)
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(R.string.sign_out_yes, (dialog, which) -> signOut())
                .show();
    }

    private void signOut() {
        PiActivity.forget(this);
        CookieManager.getInstance().removeAllCookies(null);
        CookieManager.getInstance().flush();
        WebStorage.getInstance().deleteAllData();
        removed = null;
        showNotice(getString(R.string.signed_out));
    }

    /** Another window of the app may have changed the list, so it is read each time this one shows. */
    @Override
    protected void onStart() {
        super.onStart();
        load();
        showList();
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putBoolean(STATE_FORM, form.getVisibility() == View.VISIBLE);
        state.putString(STATE_NAME_ERROR, nameError.getText().toString());
        state.putString(STATE_ADDRESS_ERROR, addressError.getText().toString());
        if (removed != null) {
            state.putString(STATE_REMOVED_LABEL, removed.label);
            state.putString(STATE_REMOVED_ORIGIN, removed.origin);
            state.putInt(STATE_REMOVED_INDEX, removedIndex);
        }
    }

    @Override
    protected void onRestoreInstanceState(Bundle state) {
        // Puts the text back into the fields, which clears their errors, so the errors come after.
        super.onRestoreInstanceState(state);
        showForm(state.getBoolean(STATE_FORM));
        showError(name, nameError, state.getString(STATE_NAME_ERROR, ""));
        showError(address, addressError, state.getString(STATE_ADDRESS_ERROR, ""));
        String origin = state.getString(STATE_REMOVED_ORIGIN);
        if (origin != null) {
            removed = new Pi(state.getString(STATE_REMOVED_LABEL, ""), origin);
            removedIndex = state.getInt(STATE_REMOVED_INDEX);
            showNotice(getString(R.string.removed, removed.label));
        }
    }

    private void fitWindow() {
        float density = getResources().getDisplayMetrics().density;
        int side = Math.max(MARGIN_DP, (getResources().getConfiguration().screenWidthDp - COLUMN_DP) / 2);
        int padding = Math.round(side * density);
        content.setPadding(padding, content.getPaddingTop(), padding, content.getPaddingBottom());

        // From Android 15 the app draws behind the system bars. Before it the system keeps content clear of them, and
        // the insets that arrive here are zero.
        if (Build.VERSION.SDK_INT >= 30) {
            findViewById(R.id.root)
                    .setOnApplyWindowInsetsListener(
                            (view, insets) -> {
                                Insets edges =
                                        insets.getInsets(
                                                WindowInsets.Type.systemBars()
                                                        | WindowInsets.Type.displayCutout()
                                                        | WindowInsets.Type.ime());
                                view.setPadding(edges.left, edges.top, edges.right, edges.bottom);
                                return insets;
                            });
        }
        if (Build.VERSION.SDK_INT == 26 && getResources().getBoolean(R.bool.light_system_bars)) {
            // The theme's windowLightNavigationBar starts at 27: without this the buttons are white on ivory.
            View decor = getWindow().getDecorView();
            decor.setSystemUiVisibility(decor.getSystemUiVisibility() | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        }
    }

    // The list

    private void load() {
        pis.clear();
        try {
            JSONArray saved = new JSONArray(getSharedPreferences(PREFERENCES, MODE_PRIVATE).getString(SAVED, "[]"));
            for (int i = 0; i < saved.length(); i++) {
                JSONObject entry = saved.optJSONObject(i);
                if (entry == null) continue;
                try {
                    Pi pi = new Pi(
                            Connections.label(entry.optString("label")),
                            Connections.origin(entry.optString("origin")));
                    if (find(pi.origin) == null) pis.add(pi);
                } catch (IllegalArgumentException invalid) {
                    // Saved under older rules: an entry that may not be opened is not offered.
                }
            }
        } catch (JSONException | ClassCastException damaged) {
            pis.clear();
        }
    }

    private void store() {
        JSONArray saved = new JSONArray();
        try {
            for (Pi pi : pis) saved.put(new JSONObject().put("label", pi.label).put("origin", pi.origin));
        } catch (JSONException impossible) {
            throw new IllegalStateException(impossible);
        }
        SharedPreferences.Editor editor = getSharedPreferences(PREFERENCES, MODE_PRIVATE).edit();
        editor.putString(SAVED, saved.toString()).apply();
    }

    private Pi find(String origin) {
        for (Pi pi : pis) if (pi.origin.equals(origin)) return pi;
        return null;
    }

    private void showList() {
        list.removeAllViews();
        for (Pi pi : pis) {
            View row = getLayoutInflater().inflate(R.layout.row_pi, list, false);
            ((TextView) row.findViewById(R.id.label)).setText(pi.label);
            ((TextView) row.findViewById(R.id.host)).setText(pi.host());
            View open = row.findViewById(R.id.open);
            open.setContentDescription(getString(R.string.open_pi, pi.label, pi.host()));
            open.setOnClickListener(v -> BrowserLauncher.open(this, pi.origin));
            Button remove = row.findViewById(R.id.remove);
            remove.setContentDescription(getString(R.string.remove_pi, pi.label));
            remove.setOnClickListener(v -> remove(pi));
            list.addView(row);
        }
        list.setVisibility(pis.isEmpty() ? View.GONE : View.VISIBLE);
        empty.setVisibility(pis.isEmpty() ? View.VISIBLE : View.GONE);
    }

    private void remove(Pi pi) {
        int index = pis.indexOf(pi);
        if (index < 0) return;
        pis.remove(index);
        store();
        showList();
        removed = pi;
        removedIndex = index;
        showNotice(getString(R.string.removed, pi.label));
    }

    private void undoRemove() {
        if (removed == null) return;
        if (find(removed.origin) == null) {
            pis.add(Math.min(removedIndex, pis.size()), removed);
            store();
            showList();
        }
        removed = null;
        notice.setVisibility(View.GONE);
    }

    /** Shows {@code text} under the list, with Undo while there is something to bring back. */
    private void showNotice(String text) {
        notice.setVisibility(View.VISIBLE);
        undo.setVisibility(removed == null ? View.GONE : View.VISIBLE);
        noticeText.setText(text);
    }

    // The form

    private void openForm() {
        removed = null;
        notice.setVisibility(View.GONE);
        showForm(true);
        name.requestFocus();
        keyboard().showSoftInput(name, InputMethodManager.SHOW_IMPLICIT);
    }

    private void closeForm() {
        keyboard().hideSoftInputFromWindow(form.getWindowToken(), 0);
        name.setText("");
        address.setText("");
        showForm(false);
    }

    private void showForm(boolean open) {
        form.setVisibility(open ? View.VISIBLE : View.GONE);
        add.setVisibility(open ? View.GONE : View.VISIBLE);
    }

    private void save() {
        String label = null;
        String origin = null;
        String labelProblem = "";
        String addressProblem = "";
        try {
            label = Connections.label(name.getText().toString());
        } catch (IllegalArgumentException error) {
            labelProblem = error.getMessage();
        }
        String typed = address.getText().toString().trim();
        // A bare host name means HTTPS; any scheme that was typed is judged as it is.
        if (!typed.isEmpty() && !typed.contains("://")) typed = "https://" + typed;
        try {
            if (isRadius(typed)) throw new IllegalArgumentException(getString(R.string.address_radius));
            origin = Connections.origin(typed);
            if (isRadius(origin)) throw new IllegalArgumentException(getString(R.string.address_radius));
            Pi same = find(origin);
            if (same != null) throw new IllegalArgumentException(getString(R.string.address_saved, same.label));
        } catch (IllegalArgumentException error) {
            addressProblem = error.getMessage();
        }
        showError(name, nameError, labelProblem);
        showError(address, addressError, addressProblem);
        if (!labelProblem.isEmpty()) {
            name.requestFocus();
            return;
        }
        if (!addressProblem.isEmpty()) {
            address.requestFocus();
            return;
        }
        pis.add(new Pi(label, origin));
        store();
        showList();
        closeForm();
        showNotice(getString(R.string.saved, label));
    }

    /** Whether {@code address} is Radius or a link there. A saved Pi has no path, so neither would open a Pi. */
    private static boolean isRadius(String address) {
        String text = address.toLowerCase(Locale.ROOT);
        return text.equals(Connections.RADIUS) || text.startsWith(Connections.RADIUS + "/");
    }

    private static void showError(EditText field, TextView view, String message) {
        view.setText(message);
        view.setVisibility(message.isEmpty() ? View.GONE : View.VISIBLE);
        field.setActivated(!message.isEmpty());
    }

    /** Clears a field's error as the person types, and tells screen readers the error belongs to the field. */
    private static void connectError(EditText field, TextView view) {
        field.addTextChangedListener(
                new TextWatcher() {
                    @Override
                    public void beforeTextChanged(CharSequence text, int start, int count, int after) {}

                    @Override
                    public void onTextChanged(CharSequence text, int start, int before, int count) {}

                    @Override
                    public void afterTextChanged(Editable text) {
                        showError(field, view, "");
                    }
                });
        field.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        if (view.length() == 0) return;
                        info.setContentInvalid(true);
                        info.setError(view.getText());
                    }
                });
    }

    private InputMethodManager keyboard() {
        return getSystemService(InputMethodManager.class);
    }
}
