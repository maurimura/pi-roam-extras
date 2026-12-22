package dev.piroam.companion;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;
import androidx.browser.customtabs.CustomTabsClient;
import androidx.browser.customtabs.CustomTabsIntent;

/**
 * Opens a Pi in the person's own browser, which keeps the sign-in, the sessions and the downloads. The app sees none
 * of them. Callers pass {@link Connections#RADIUS} or a saved origin, never anything from an incoming intent.
 */
public final class BrowserLauncher {
    private BrowserLauncher() {}

    /**
     * Opens {@code origin} in a Custom Tab of the default browser, or in a browser's own window when the default
     * browser has no Custom Tabs. Says so in a toast when it can't.
     */
    public static void open(Activity activity, String origin) {
        Uri uri;
        try {
            // Checked again here: what was saved may be older than the rules.
            uri = Uri.parse(Connections.origin(origin) + "/");
        } catch (IllegalArgumentException error) {
            tell(activity, error.getMessage());
            return;
        }
        if (openTab(activity, uri) || openBrowser(activity, uri)) return;
        tell(activity, "No browser could open this address. Install or turn on a browser, then try again.");
    }

    private static boolean openTab(Activity activity, Uri uri) {
        // The default browser if it has Custom Tabs, else null: another browser is never chosen for the person.
        String browser = CustomTabsClient.getPackageName(activity, null);
        if (browser == null) return false;
        CustomTabsIntent tab =
                new CustomTabsIntent.Builder()
                        .setShowTitle(true)
                        .setUrlBarHidingEnabled(false)
                        .setColorScheme(CustomTabsIntent.COLOR_SCHEME_SYSTEM)
                        .build();
        tab.intent.setPackage(browser);
        try {
            tab.launchUrl(activity, uri);
            return true;
        } catch (ActivityNotFoundException | SecurityException error) {
            return false;
        }
    }

    private static boolean openBrowser(Activity activity, Uri uri) {
        Intent view = new Intent(Intent.ACTION_VIEW, uri).addCategory(Intent.CATEGORY_BROWSABLE);
        // Matches only apps that open every web address, so no app that claims this one host takes it.
        view.setSelector(
                new Intent(Intent.ACTION_VIEW, Uri.fromParts("https", "", null))
                        .addCategory(Intent.CATEGORY_BROWSABLE));
        try {
            activity.startActivity(view);
            return true;
        } catch (ActivityNotFoundException | SecurityException error) {
            return false;
        }
    }

    private static void tell(Activity activity, String message) {
        Toast.makeText(activity, message, Toast.LENGTH_LONG).show();
    }
}
