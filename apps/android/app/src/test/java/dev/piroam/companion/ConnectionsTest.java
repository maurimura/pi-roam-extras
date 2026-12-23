package dev.piroam.companion;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class ConnectionsTest {
    private static void refused(String... inputs) {
        for (String input : inputs) {
            IllegalArgumentException error =
                    assertThrows(
                            "accepted: " + input, IllegalArgumentException.class, () -> Connections.origin(input));
            assertTrue("no message: " + input, error.getMessage() != null && !error.getMessage().isEmpty());
        }
    }

    private static void origin(String expected, String input) {
        assertEquals(input, expected, Connections.origin(input));
        assertEquals("not stable: " + input, expected, Connections.origin(expected));
    }

    @Test
    public void radiusIsAnOriginAsWritten() {
        origin("https://radius.earendil.com", Connections.RADIUS);
    }

    @Test
    public void makesOriginsCanonical() {
        origin("https://pi.example.com", "  HTTPS://Pi.Example.COM:443/ \n");
        origin("https://pi.example.com:8443", "https://pi.example.com:08443/");
        origin("https://xn--bcher-kva.example", "https://xn--bcher-kva.example");
        origin("https://1password.example", "https://1password.example");
    }

    @Test
    public void takesTheLocalNetwork() {
        origin("https://192.168.1.20:8443", "https://192.168.1.20:8443");
        origin("https://10.0.0.5", "https://10.0.0.5");
        origin("https://pi.local", "https://pi.local");
        origin("https://desk", "https://desk");
        origin("https://desk.tail1234.ts.net", "https://desk.tail1234.ts.net");
        origin("https://[fd00::5]:8443", "https://[FD00:0:0:0:0:0:0:5]:8443");
    }

    @Test
    public void writesIpv6OneWay() {
        origin("https://[2001:db8::1]", "https://[2001:0db8:0000:0000:0000:0000:0000:0001]");
        origin("https://[2001:db8:0:1:1:1:1:1]", "https://[2001:db8:0:1:1:1:1:1]");
        origin("https://[2001:0:0:1::1]", "https://[2001:0:0:1:0:0:0:1]");
        origin("https://[2001:db8::]", "https://[2001:db8::]");
        origin("https://[::ffff:c0a8:114]", "https://[::ffff:192.168.1.20]");
    }

    @Test
    public void refusesOtherSchemes() {
        refused(null, "", "  ", "pi.example.com", "http://pi.example.com", "https:/pi.example.com",
                "https:pi.example.com", "javascript:alert(1)", "intent://pi.example.com", "file:///sdcard/x");
    }

    @Test
    public void refusesThisPhone() {
        refused("https://localhost", "https://LOCALHOST:4000", "https://localhost.", "https://pi.localhost",
                "https://localhost.localdomain", "https://ip6-localhost", "https://127.0.0.1", "https://127.8.9.1",
                "https://0.0.0.0", "https://[::1]", "https://[::]", "https://[0:0:0:0:0:0:0:1]",
                "https://[::ffff:127.0.0.1]", "https://[::ffff:7f00:1]", "https://[::127.0.0.1]");
    }

    @Test
    public void sendsRadiusAddressesToOpenRadius() {
        for (String input : new String[] {"https://rdtun.com", "https://pi-1.rdtun.com/", "https://A.B.RDTUN.com:8443"}) {
            IllegalArgumentException error =
                    assertThrows(input, IllegalArgumentException.class, () -> Connections.origin(input));
            assertEquals("Use Open Radius for this Pi", error.getMessage());
        }
        origin("https://notrdtun.com", "https://notrdtun.com");
        origin("https://rdtun.com.example", "https://rdtun.com.example");
    }

    @Test
    public void refusesOtherWaysToWriteIpv4() {
        refused("https://127.1", "https://2130706433", "https://0x7f000001", "https://0x7f.0.0.1",
                "https://0177.0.0.1", "https://127.0.0.0x1", "https://127.0.0.1.", "https://192.168.1",
                "https://192.168.1.256", "https://pi.1", "https://pi.0x");
    }

    @Test
    public void refusesCredentials() {
        refused("https://user@pi.example.com", "https://user:pass@pi.example.com", "https://@pi.example.com",
                "https://radius.earendil.com@evil.example", "https://radius.earendil.com:443@evil.example");
    }

    @Test
    public void refusesMoreThanAnOrigin() {
        refused("https://pi.example.com/w/1", "https://pi.example.com//", "https://pi.example.com?",
                "https://pi.example.com/?a=1", "https://pi.example.com#", "https://pi.example.com/#x",
                "https://pi.example.com/.");
    }

    @Test
    public void refusesWhatBrowsersReadDifferently() {
        refused("https://evil.example\\@pi.example.com", "https:\\\\pi.example.com", "https://pi.exa\tmple.com",
                "https://pi.exa\nmple.com", "https://pi.example.com\u0000", "https://pi.example.com x",
                "https://%6cocalhost", "https://b\u00fccher.example", "https://\uff4cocalhost",
                "https://pi\u3002example.com");
    }

    @Test
    public void refusesBrokenHostsAndPorts() {
        refused("https://", "https:///", "https://:443", "https://.example.com", "https://pi..example.com",
                "https://-pi.example.com", "https://pi-.example.com", "https://pi_x.example.com",
                "https://" + "a".repeat(64) + ".example", "https://pi.example.com:", "https://pi.example.com:0",
                "https://pi.example.com:65536", "https://pi.example.com:999999", "https://pi.example.com:+443",
                "https://pi.example.com:1:2", "https://224.0.0.1", "https://255.255.255.255");
        refused("https://[", "https://[]", "https://[::1", "https://[1::2::3]", "https://[1:2:3:4:5:6:7]",
                "https://[1:2:3:4:5:6:7:8:9]", "https://[1:2:3:4::5:6:7:8]", "https://[:1:2:3:4:5:6:7]",
                "https://[fe80::1%25wlan0]", "https://[12345::]", "https://[1.2.3.4::]", "https://[ff02::1]",
                "https://[2001:db8::1]x", "https://2001:db8::1");
    }

    @Test
    public void trimsNames() {
        assertEquals("Desk Pi", Connections.label(" \u00a0Desk Pi\n"));
        assertEquals("\u4e66\u623f", Connections.label("\u4e66\u623f"));
    }

    @Test
    public void countsNamesInCodePoints() {
        String emoji = "\ud83e\udd67".repeat(Connections.MAX_LABEL);
        assertEquals(emoji, Connections.label(emoji));
        assertThrows(IllegalArgumentException.class, () -> Connections.label(emoji + "x"));
    }

    @Test
    public void takesJoinedEmoji() {
        String coder = "\ud83d\udc69\u200d\ud83d\udcbb";
        assertEquals(coder, Connections.label(coder));
    }

    @Test
    public void refusesUnusableNames() {
        String[] names = {null, "", " \t ", "\u200b", "a\nb", "a\u0000b", "a\u202eb", "a\u2028b", "a\ud83eb"};
        for (String name : names) {
            assertThrows("accepted: " + name, IllegalArgumentException.class, () -> Connections.label(name));
        }
    }
}
