package dev.piroam.companion;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public class ShellTest {
    @Test
    public void trustsRadiusAndItsPisOnly() {
        assertTrue(Shell.isTrusted("https://radius.earendil.com/pi/a/b"));
        assertTrue(Shell.isTrusted("https://abc.rdtun.com/"));
        for (String url : new String[] {
            null, "", "about:blank", "http://radius.earendil.com/", "https://radius.earendil.com.evil.com/",
            "https://evilrdtun.com/", "https://rdtun.com.evil.com/", "https://radius.earendil.com@evil.com/",
            "https://radius.earendil.com:8443/", "https://evil.com/?https://radius.earendil.com/"
        }) {
            assertFalse(String.valueOf(url), Shell.isTrusted(url));
        }
        assertFalse(Shell.isRadius("https://abc.rdtun.com/"));
    }

    @Test
    public void requiresRadiusAboveAnEligibleRequester() {
        String relay = "https://abc.rdtun.com/";
        assertTrue(Shell.canRequest(Connections.RADIUS, relay));
        assertFalse(Shell.canRequest("https://example.org", relay));
        assertFalse(Shell.canRequest(Connections.RADIUS, "https://example.org"));
        assertFalse(Shell.canRequest(null, relay));
    }

    @Test
    public void remembersPisWithoutSecrets() {
        assertEquals("https://radius.earendil.com/pi/org/1", Shell.remembered("https://radius.earendil.com/pi/org/1"));
        assertEquals(
                "https://radius.earendil.com/pi/org/1/w/2",
                Shell.remembered("https://radius.earendil.com/pi/org/1/w/2?token=x#y"));
        assertNull(Shell.remembered("https://radius.earendil.com/login?code=1"));
        assertNull(Shell.remembered("https://radius.earendil.com/pi/org"));
        assertNull(Shell.remembered("https://evil.com/pi/org/1"));
        assertNull(Shell.remembered(null));
    }

    @Test
    public void makesFileNamesSafe() {
        assertEquals("a.txt", Shell.fileName("a.txt"));
        assertEquals("_.._etc_passwd", Shell.fileName("../../etc/passwd").replaceFirst("^_\\.\\._", "_.._"));
        assertEquals("download", Shell.fileName(" .. "));
        assertEquals("download", Shell.fileName(null));
        assertEquals("file_gnp.exe", Shell.fileName("file\u202egnp.exe"));
        assertFalse(Shell.fileName("a" + ".".repeat(119) + "b").startsWith("."));
        assertFalse(Shell.fileName("a/b\\c\n.txt").matches(".*[/\\\\\n].*"));
    }
}
