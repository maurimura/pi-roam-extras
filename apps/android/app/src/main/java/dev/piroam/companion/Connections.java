package dev.piroam.companion;

import java.util.Locale;

/**
 * Checks what a person types for a saved Pi. Pure Java, no network: a name that resolves to this phone in DNS is not
 * detected. The parser is written out rather than left to {@code java.net.URI}, which differs from browsers on
 * backslashes and short IPv4 forms such as {@code 127.1}.
 *
 * <p>Messages of the exceptions are written for the person and can be shown as they are.
 */
public final class Connections {
    /** The Radius shell, where a person signs in and opens the Pis of their account. */
    public static final String RADIUS = "https://radius.earendil.com";

    /** Longest name, in code points. */
    public static final int MAX_LABEL = 40;

    private static final String SCHEME = "https://";
    private static final int MAX_INPUT = 2048;
    private static final String NOT_AN_ADDRESS = "Enter an address like https://pi.example.com.";
    private static final String THIS_PHONE =
            "That address points to this phone. Use an HTTPS address your phone can reach.";

    private Connections() {}

    /**
     * The origin {@code input} names, as {@code https://host[:port]}: lower case, without port 443 or a final slash.
     *
     * @throws IllegalArgumentException if it is anything but an HTTPS origin off this phone, or is a Pi's address at
     *     Radius
     */
    public static String origin(String input) {
        String text = input == null ? "" : trim(input);
        if (text.isEmpty()) throw new IllegalArgumentException("Enter the HTTPS address of your Pi.");
        if (text.length() > MAX_INPUT) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        if (!text.regionMatches(true, 0, SCHEME, 0, SCHEME.length())) {
            throw new IllegalArgumentException("The address must start with https://.");
        }

        String rest = text.substring(SCHEME.length());
        for (int i = 0; i < rest.length(); i++) {
            char c = rest.charAt(i);
            // Browsers read "\" as "/" and drop tabs and newlines, so what is checked would not be what opens.
            if (c <= ' ' || c == '\\' || c == 0x7f) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        }

        int end = 0;
        while (end < rest.length() && "/?#".indexOf(rest.charAt(end)) < 0) end++;
        String authority = rest.substring(0, end);
        String tail = rest.substring(end);
        if (authority.indexOf('@') >= 0) {
            throw new IllegalArgumentException("Leave the user name and password out of the address.");
        }
        if (!tail.isEmpty() && !tail.equals("/")) {
            throw new IllegalArgumentException(
                    "Enter only the start of the address, with nothing after the host name.");
        }

        String host;
        String port;
        if (authority.startsWith("[")) {
            int close = authority.indexOf(']');
            if (close < 0) throw new IllegalArgumentException(NOT_AN_ADDRESS);
            host = "[" + ipv6(authority.substring(1, close)) + "]";
            port = authority.substring(close + 1);
        } else {
            int colon = authority.indexOf(':');
            host = host(colon < 0 ? authority : authority.substring(0, colon));
            port = colon < 0 ? "" : authority.substring(colon);
        }
        return SCHEME + host + port(port);
    }

    /**
     * The name to show for a saved Pi, without the space around it.
     *
     * @throws IllegalArgumentException if it is empty, too long, or holds characters that would garble the list
     */
    public static String label(String input) {
        String text = input == null ? "" : trim(input);
        boolean visible = false;
        for (int i = 0; i < text.length(); ) {
            int c = text.codePointAt(i);
            i += Character.charCount(c);
            int type = Character.getType(c);
            if (type == Character.CONTROL
                    || type == Character.SURROGATE
                    || type == Character.LINE_SEPARATOR
                    || type == Character.PARAGRAPH_SEPARATOR
                    || isBidiControl(c)) {
                throw new IllegalArgumentException("The name has a character that can't be used.");
            }
            // Format characters are allowed (emoji are joined with them), but are not a name on their own.
            if (type != Character.FORMAT && !isSpace(c)) visible = true;
        }
        if (!visible) throw new IllegalArgumentException("Enter a name.");
        if (text.codePointCount(0, text.length()) > MAX_LABEL) {
            throw new IllegalArgumentException("Use a name of at most " + MAX_LABEL + " characters.");
        }
        return text;
    }

    /** A checked DNS name or IPv4 address, in lower case. */
    private static String host(String raw) {
        if (raw.isEmpty() || raw.length() > 253) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        for (int i = 0; i < raw.length(); i++) {
            if (raw.charAt(i) > 0x7f) {
                throw new IllegalArgumentException(
                        "Enter the host name in its plain form, which starts with xn--.");
            }
        }
        String host = raw.toLowerCase(Locale.ROOT);
        String[] labels = host.split("\\.", -1);
        for (String label : labels) {
            if (label.isEmpty() || label.length() > 63 || label.startsWith("-") || label.endsWith("-")) {
                throw new IllegalArgumentException(NOT_AN_ADDRESS);
            }
            for (int i = 0; i < label.length(); i++) {
                char c = label.charAt(i);
                if (!isDigit(c) && !(c >= 'a' && c <= 'z') && c != '-') {
                    throw new IllegalArgumentException(NOT_AN_ADDRESS);
                }
            }
        }

        // Browsers read a host whose last label is a number as IPv4, in any of its forms; only a.b.c.d is taken here.
        if (isNumber(labels[labels.length - 1])) {
            int[] bytes = ipv4(host);
            refuseUnusable(bytes);
            return host;
        }
        if (host.equals("localhost")
                || host.endsWith(".localhost")
                || host.equals("localhost.localdomain")
                || host.equals("ip6-localhost")
                || host.equals("ip6-loopback")) {
            throw new IllegalArgumentException(THIS_PHONE);
        }
        // A Pi's own address at Radius signs no one in outside the Radius shell.
        if (host.equals("rdtun.com") || host.endsWith(".rdtun.com")) {
            throw new IllegalArgumentException("Use Open Radius for this Pi");
        }
        return host;
    }

    private static boolean isNumber(String label) {
        boolean hex = label.startsWith("0x");
        for (int i = hex ? 2 : 0; i < label.length(); i++) {
            char c = label.charAt(i);
            if (!isDigit(c) && !(hex && c >= 'a' && c <= 'f')) return false;
        }
        return true;
    }

    private static int[] ipv4(String text) {
        String[] parts = text.split("\\.", -1);
        if (parts.length != 4) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        int[] bytes = new int[4];
        for (int i = 0; i < 4; i++) {
            String part = parts[i];
            if (part.isEmpty() || part.length() > 3 || (part.length() > 1 && part.charAt(0) == '0')) {
                throw new IllegalArgumentException(NOT_AN_ADDRESS);
            }
            for (int j = 0; j < part.length(); j++) {
                if (!isDigit(part.charAt(j))) throw new IllegalArgumentException(NOT_AN_ADDRESS);
                bytes[i] = bytes[i] * 10 + (part.charAt(j) - '0');
            }
            if (bytes[i] > 255) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        }
        return bytes;
    }

    /** Refuses loopback and "this host" (0.x), and multicast, reserved and broadcast addresses (224 and up). */
    private static void refuseUnusable(int[] ipv4) {
        if (ipv4[0] == 127 || ipv4[0] == 0) throw new IllegalArgumentException(THIS_PHONE);
        if (ipv4[0] >= 224) throw new IllegalArgumentException(NOT_AN_ADDRESS);
    }

    /** A checked IPv6 address in the one form browsers show (RFC 5952, all in hex). */
    private static String ipv6(String raw) {
        String text = raw.toLowerCase(Locale.ROOT);
        int gap = text.indexOf("::");
        int[] words = new int[8];
        if (gap < 0) {
            int[] all = words(text, true);
            if (all.length != 8) throw new IllegalArgumentException(NOT_AN_ADDRESS);
            words = all;
        } else {
            int[] head = words(text.substring(0, gap), false);
            int[] tail = words(text.substring(gap + 2), true);
            if (head.length + tail.length > 7) throw new IllegalArgumentException(NOT_AN_ADDRESS);
            System.arraycopy(head, 0, words, 0, head.length);
            System.arraycopy(tail, 0, words, 8 - tail.length, tail.length);
        }

        boolean zeros = true;
        for (int i = 0; i < 5; i++) zeros &= words[i] == 0;
        // ::, ::1, and IPv4 addresses written as IPv6 (::a.b.c.d, ::ffff:a.b.c.d).
        if (zeros && (words[5] == 0 || words[5] == 0xffff)) {
            refuseUnusable(new int[] {words[6] >> 8, words[6] & 0xff, words[7] >> 8, words[7] & 0xff});
        }
        if (words[0] >> 8 == 0xff) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        return format(words);
    }

    /** The 16-bit words of one side of "::", the last two written as IPv4 when {@code last} allows it. */
    private static int[] words(String text, boolean last) {
        if (text.isEmpty()) return new int[0];
        String[] parts = text.split(":", -1);
        boolean dotted = last && parts[parts.length - 1].indexOf('.') >= 0;
        if (parts.length > 8) throw new IllegalArgumentException(NOT_AN_ADDRESS);
        int[] words = new int[parts.length + (dotted ? 1 : 0)];
        int plain = dotted ? parts.length - 1 : parts.length;
        for (int i = 0; i < plain; i++) {
            String part = parts[i];
            if (part.isEmpty() || part.length() > 4) throw new IllegalArgumentException(NOT_AN_ADDRESS);
            for (int j = 0; j < part.length(); j++) {
                char c = part.charAt(j);
                if (!isDigit(c) && !(c >= 'a' && c <= 'f')) throw new IllegalArgumentException(NOT_AN_ADDRESS);
                words[i] = words[i] * 16 + (isDigit(c) ? c - '0' : c - 'a' + 10);
            }
        }
        if (dotted) {
            int[] bytes = ipv4(parts[plain]);
            words[plain] = bytes[0] << 8 | bytes[1];
            words[plain + 1] = bytes[2] << 8 | bytes[3];
        }
        return words;
    }

    private static String format(int[] words) {
        int start = -1;
        int length = 1;
        for (int i = 0; i < 8; i++) {
            int j = i;
            while (j < 8 && words[j] == 0) j++;
            if (j - i > length) {
                start = i;
                length = j - i;
            }
            if (j > i) i = j;
        }
        StringBuilder out = new StringBuilder();
        for (int i = 0; i < 8; i++) {
            if (i == start) {
                out.append("::");
                i += length - 1;
                continue;
            }
            if (out.length() > 0 && out.charAt(out.length() - 1) != ':') out.append(':');
            out.append(Integer.toHexString(words[i]));
        }
        return out.toString();
    }

    /** {@code ":port"} checked, or nothing for none and for 443. */
    private static String port(String text) {
        if (text.isEmpty()) return "";
        int port = 0;
        if (text.charAt(0) != ':' || text.length() < 2 || text.length() > 6) {
            throw new IllegalArgumentException(NOT_AN_ADDRESS);
        }
        for (int i = 1; i < text.length(); i++) {
            if (!isDigit(text.charAt(i))) throw new IllegalArgumentException(NOT_AN_ADDRESS);
            port = port * 10 + (text.charAt(i) - '0');
        }
        if (port < 1 || port > 65535) {
            throw new IllegalArgumentException("The port must be between 1 and 65535.");
        }
        return port == 443 ? "" : ":" + port;
    }

    private static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    private static boolean isBidiControl(int c) {
        return c == 0x061c || c == 0x200e || c == 0x200f || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069);
    }

    private static boolean isSpace(int c) {
        return Character.isWhitespace(c) || Character.isSpaceChar(c);
    }

    /** {@code String.strip} is newer than Android 8, and {@code trim} keeps no-break spaces. */
    private static String trim(String text) {
        int start = 0;
        int end = text.length();
        while (start < end && isSpace(text.charAt(start))) start++;
        while (end > start && isSpace(text.charAt(end - 1))) end--;
        return text.substring(start, end);
    }
}
