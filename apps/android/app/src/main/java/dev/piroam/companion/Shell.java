package dev.piroam.companion;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.Locale;
import java.util.regex.Pattern;

/** Which addresses the app's own page view shows and remembers. Pure Java. */
final class Shell {
    private static final String RADIUS_HOST = "radius.earendil.com";
    /** Every Pi's own origin at Radius: framed in Radius's page. */
    private static final String RELAY = ".rdtun.com";
    private static final Pattern PI = Pattern.compile("/pi/[^/]+/[^/]+(/.*)?");

    private Shell() {}

    /** The host of an https address on the default port and without credentials, else "". */
    static String host(String url) {
        if (url == null) return "";
        try {
            URI uri = new URI(url);
            boolean plain = uri.getUserInfo() == null && (uri.getPort() == -1 || uri.getPort() == 443);
            if (!"https".equalsIgnoreCase(uri.getScheme()) || !plain || uri.getHost() == null) return "";
            return uri.getHost().toLowerCase(Locale.ROOT);
        } catch (URISyntaxException error) {
            return "";
        }
    }

    static boolean isRadius(String url) {
        return host(url).equals(RADIUS_HOST);
    }

    /** Radius, or a Pi's page in it: what may use the microphone and save files. */
    static boolean isTrusted(String url) {
        return isRadius(url) || host(url).endsWith(RELAY);
    }

    /** A sign-in page outside Radius must not be able to host privileged frames. */
    static boolean canRequest(String top, String origin) {
        return isRadius(top) && isTrusted(origin);
    }

    /**
     * What to open next time for a page at {@code url}: a Pi's page at Radius, without query and fragment, which can
     * carry secrets. Null for any other page.
     */
    static String remembered(String url) {
        if (!isRadius(url)) return null;
        String path = URI.create(url).getRawPath();
        return path != null && PI.matcher(path).matches() ? Connections.RADIUS + path : null;
    }

    /** A file name safe to create, from one a page gave. */
    static String fileName(String name) {
        String safe = name == null ? "" : name.replaceAll("[\\p{Cntrl}\\p{Cf}/\\\\:*?\"<>|]", "_").trim();
        if (safe.length() > 120) safe = safe.substring(safe.length() - 120).trim();
        while (safe.startsWith(".")) safe = safe.substring(1);
        return safe.isEmpty() ? "download" : safe;
    }
}
