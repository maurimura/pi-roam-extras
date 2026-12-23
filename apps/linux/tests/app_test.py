#!/usr/bin/env python3
"""Black-box tests of pi-roam-app against a fake Pi, headless. See tests/README.md."""

import http.server
import json
import os
import re
import shlex
import shutil
import signal
import socket
import socketserver
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parent
SOURCE = TESTS.parent
SIGNED_IN = "/_pi-roam/signed-in"
OWNER = "/_pi-roam/sign-in/owner/"
WAIT = 15  # Seconds something that must happen may take.
SLOW = 8  # Seconds after which the app calls a page slow.

# A page's side of the bridge (upstream's host-bridge/spec/README.md). MODE:
#   ready       says `ready` once painted
#   signed-out  has no sign-in: `signedOut`, then `ready`
#   manual      says `hello` only; the test posts the rest
#   silent      never speaks
PAGE = """<!doctype html><title>Fake Pi</title><body>page<script>
var mode = "MODE", heard = [];
function post(message) { webkit.messageHandlers.piHost.postMessage({ version: 1, ...message }); }
function latest() { return heard.filter((m) => m.kind === "hello").at(-1)?.sequence ?? 0; }
if (mode !== "silent") {
	addEventListener("pi-host", ({ detail }) => {
		heard.push(detail);
		if (detail.kind !== "hello" || mode === "manual") return;
		if (mode === "signed-out") {
			localStorage.removeItem("pi.sign-in");
			post({ kind: "signedOut", sequence: detail.sequence });
		}
		requestAnimationFrame(() => requestAnimationFrame(() => post({ kind: "ready", sequence: detail.sequence })));
	});
	addEventListener("pagehide", () => post({ kind: "bye" }));
	post({ kind: "hello", appearance: "system" });
}
</script>"""


class FakePi:
    """A Pi's command socket and web server. As the real one's, a new owner link uses up the one before."""

    def __init__(self, data: Path, name="default"):
        self.mode = "ready"
        self.lock = threading.Lock()
        self.links = 0  # Owner links given.
        self.link = None  # The one that still counts.
        self.spoil = 0  # How many redeems find their link used up by someone else's ask.
        self.broken = 0  # How many redeems the server fails.
        self.posts = []  # The answers to redeemed links: 200, 403, or 500 (broken).
        self.tokens = set()  # The sign-ins accepted.
        self.opened = 0  # Sign-in documents asked for.
        self.status_gate, self.post_gate = threading.Event(), threading.Event()
        self.status_gate.set()
        self.post_gate.set()

        self.directory = directory = data / "pi/pis" / name
        directory.mkdir(parents=True, mode=0o700)
        pi = self

        class Web(http.server.BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def answer(self, status, body=b"", kind="text/html"):
                try:
                    self.send_response(status)
                    self.send_header("content-type", kind)
                    self.send_header("content-length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                except ConnectionError:
                    pass  # The window went.

            def do_GET(self):
                if self.path == "/" or self.path.startswith("/w/"):
                    self.answer(200, PAGE.replace("MODE", pi.mode).encode())
                elif self.path == SIGNED_IN:
                    sign_in = self.headers.get("authorization")
                    if sign_in is None:
                        with pi.lock:
                            pi.opened += 1
                    with pi.lock:
                        known = (sign_in or "").removeprefix("Bearer ") in pi.tokens
                    self.answer(200 if known else 401)
                else:
                    self.answer(404)

            def do_POST(self):
                body = json.loads(self.rfile.read(int(self.headers["content-length"])))
                if self.path != OWNER:
                    return self.answer(404)
                pi.post_gate.wait(WAIT)
                time.sleep(0.3)  # Long enough for windows that don't share a link to use up each other's.
                with pi.lock:
                    broken = pi.broken > 0
                    if broken:
                        pi.broken -= 1
                        pi.posts.append(500)
                if broken:
                    return self.answer(500)
                with pi.lock:
                    if pi.spoil:
                        pi.spoil -= 1
                        pi.link = None
                    good = pi.link is not None and body.get("token") == pi.link
                    pi.posts.append(200 if good else 403)
                    if good:
                        pi.link = None
                        token = f"sign-in-{len(pi.posts)}"
                        pi.tokens.add(token)
                if good:
                    self.answer(200, json.dumps({"token": token}).encode(), "application/json")
                else:
                    self.answer(403)

        class Command(socketserver.StreamRequestHandler):
            def handle(self):
                request = json.loads(self.rfile.readline() or b"{}")
                if request.get("kind") == "status":
                    pi.status_gate.wait(WAIT)
                    answer = {"kind": "running", "port": pi.port}
                elif request.get("name") == "owner-link":
                    with pi.lock:
                        pi.links += 1
                        pi.link = f"link-{pi.links}"
                        answer = {"kind": "answer", "value": f"http://127.0.0.1:{pi.port}{OWNER}#{pi.link}"}
                else:
                    answer = {"kind": "error"}
                try:
                    self.wfile.write(json.dumps(answer).encode() + b"\n")
                except ConnectionError:
                    pass  # It gave up waiting.

        self.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Web)
        self.port = self.web.server_port
        self.command = socketserver.ThreadingUnixStreamServer(str(directory / "server.sock"), Command)
        for server in (self.web, self.command):
            server.daemon_threads = True
            server.block_on_close = False
            threading.Thread(target=server.serve_forever, args=(0.05,), daemon=True).start()

    def close(self):
        self.status_gate.set()
        self.post_gate.set()
        for server in (self.web, self.command):
            server.shutdown()
            server.server_close()

    def revoke(self):
        with self.lock:
            self.tokens.clear()

    def sign_ins(self):
        """What a sign-in makes a Pi count."""
        with self.lock:
            return self.opened, self.links, len(self.posts)


class AppTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build = tempfile.TemporaryDirectory(prefix="pi-app-build-", dir="/tmp")
        cls.addClassCleanup(build.cleanup)
        cls.build = Path(build.name)
        cls.binary = os.environ.get("PI_ROAM_APP")
        if not cls.binary:
            # Never in the checkout: a copy, without what was built there.
            skip = shutil.ignore_patterns(".git", "tests", "pi-roam-app", "*.moc", "*.o", "build")
            shutil.copytree(SOURCE, cls.build / "app", ignore=skip)
            subprocess.run(["make", "-s", "-C", cls.build / "app", "pi-roam-app"], check=True)
            cls.binary = cls.build / "app/pi-roam-app"
        flags = shlex.split(subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "Qt6WebEngineWidgets", "Qt6Network"], text=True))
        cls.probe_library = cls.build / "probe.so"
        subprocess.run([os.environ.get("CXX", "g++"), "-std=c++20", "-shared", "-fPIC", TESTS / "probe.cpp",
                        "-o", cls.probe_library, *flags], check=True)

    def setUp(self):
        # In /tmp whatever TMPDIR says: a socket's path is at most 107 bytes.
        home = tempfile.TemporaryDirectory(prefix="pi-app-", dir="/tmp", ignore_cleanup_errors=True)
        self.addCleanup(home.cleanup)
        self.home = Path(home.name)
        for name in ("data", "run", "cache", "config", "bin"):
            (self.home / name).mkdir(mode=0o700)
        self.pi = FakePi(self.home / "data")
        self.addCleanup(self.pi.close)

    def start(self, integrated=False):
        """Starts the app, with the title bar in the page if `integrated`, and waits for its first window."""
        # Nothing of the person's environment: no display, no session bus, no `pi-roam` but a test's fake.
        env = {
            "HOME": self.home, "PATH": self.home / "bin", "TMPDIR": self.home, "LANG": "C.UTF-8",
            "XDG_DATA_HOME": self.home / "data", "XDG_RUNTIME_DIR": self.home / "run",
            "XDG_CACHE_HOME": self.home / "cache", "XDG_CONFIG_HOME": self.home / "config",
            "DBUS_SESSION_BUS_ADDRESS": f"unix:path={self.home}/no-bus",
            "QT_QPA_PLATFORM": "offscreen", "QTWEBENGINE_CHROMIUM_FLAGS": "--disable-gpu",
            "LD_PRELOAD": self.probe_library, "PI_TEST_PROBE": self.home / "probe",
        }
        if integrated:
            env["PI_ROAM_INTEGRATED_TITLEBAR"] = "1"
        if "LD_LIBRARY_PATH" in os.environ:
            env["LD_LIBRARY_PATH"] = os.environ["LD_LIBRARY_PATH"]
        self.log = self.home / "app.log"
        with self.log.open("wb") as log:
            self.app = subprocess.Popen([self.binary], env={k: str(v) for k, v in env.items()}, cwd=self.home,
                                        stdout=log, stderr=log)
        self.addCleanup(self.stop)
        return self.until("the first window", lambda: self.windows(1))[0]["id"]

    def stop(self):
        self.app.terminate()
        try:
            self.app.wait(5)
        except subprocess.TimeoutExpired:
            self.app.kill()
            self.app.wait()
        # What it started (another Pi's app, detached) and what is left of its own processes.
        for number in (signal.SIGTERM, signal.SIGKILL):
            self.signal_processes(number)
            end = time.monotonic() + 5
            while self.processes() and time.monotonic() < end:
                time.sleep(0.05)

    def processes(self):
        """This test's processes, id to arguments: those whose home is the test's temporary one, no others."""
        found = {}
        for place in Path("/proc").glob("[0-9]*"):
            try:
                if f"HOME={self.home}".encode() in (place / "environ").read_bytes().split(b"\0"):
                    found[int(place.name)] = (place / "cmdline").read_text().split("\0")[:-1]
            except OSError:
                pass  # Gone, or someone else's.
        return found

    def signal_processes(self, number):
        for process in self.processes():
            try:
                handle = os.pidfd_open(process)
            except ProcessLookupError:
                continue
            try:
                if process in self.processes():  # The handle is of that very process, not of a later one of its id.
                    signal.pidfd_send_signal(handle, number)
            except ProcessLookupError:
                pass
            finally:
                os.close(handle)

    # The probe.

    def ask(self, do, window=0, arg=""):
        self.assertIsNone(self.app.poll(), "the app ended")
        with socket.socket(socket.AF_UNIX) as probe:
            probe.settimeout(WAIT)
            probe.connect(str(self.home / "probe"))
            probe.sendall(json.dumps({"do": do, "window": window, "arg": arg}).encode() + b"\n")
            with probe.makefile() as answer:
                return json.loads(answer.readline())["value"]

    def windows(self, count=None):
        try:
            found = self.ask("windows")
        except (FileNotFoundError, ConnectionRefusedError):
            return None  # Not listening yet.
        return found if count is None or len(found) == count else None

    def window(self, window):
        return next(w for w in self.windows() if w["id"] == window)

    def js(self, window, code):
        return self.ask("js", window, code)

    def press(self, window, pattern):
        """Presses the button whose words match, as soon as the window has it."""
        text = self.until(f"a button {pattern!r}", lambda: self.button(window, pattern))
        self.assertTrue(self.ask("click", window, text))

    def button(self, window, pattern):
        return next((b for b in self.window(window)["buttons"] if re.search(pattern, b, re.I)), None)

    def new_window(self, window):
        """Presses Ctrl+Shift+N in `window`; the new window's id."""
        before = {w["id"] for w in self.windows()}
        self.assertTrue(self.ask("shortcut", window, "Ctrl+Shift+N"))
        return self.until("a new window", lambda: {w["id"] for w in self.windows()} - before).pop()

    def mouse(self, window, what, at=None):
        self.assertTrue(self.ask("mouse", window, " ".join([what, *(f"{n:.4f}" for n in at or ())])))

    def bar(self, window):
        """The buttons in the window's top strip, by name in lower case; none under the system's title bar."""
        return {c["name"].lower(): c for c in self.window(window)["controls"] if c["y"] + c["height"] <= 64}

    def control(self, window, pattern):
        """The bar's button whose name matches."""
        return next((c for name, c in self.bar(window).items() if re.search(pattern, name)), None)

    def press_control(self, window, pattern):
        """Presses a button of the bar with the mouse."""
        found = self.until(f"an enabled {pattern!r} in the bar",
                           lambda: (c := self.control(window, pattern)) and c["enabled"] and c["onTop"] and c)
        at = found["x"] + found["width"] / 2, found["y"] + found["height"] / 2
        for what in ("move", "press", "release"):
            self.mouse(window, what, at)

    def heard(self, window, kind):
        """The app's messages of `kind` to the page, in order."""
        return json.loads(self.js(window, f"JSON.stringify(heard.filter((m) => m.kind === '{kind}'))"))

    def values(self, window):
        """The latest values the app gave the page."""
        return json.loads(self.js(window, "JSON.stringify(heard.filter((m) => m.values).at(-1).values)"))

    def fake_pi_roam(self, script):
        """Puts a `pi-roam` on the app's PATH: a shell script; its arguments are kept, one run a line."""
        command = self.home / "bin/pi-roam"
        command.write_text(f"#!/bin/sh\nprintf '%s\\n' \"$*\" >> '{self.home}/pi-roam.log'\n{script}\n")
        command.chmod(0o700)

    def pi_roam_runs(self):
        log = self.home / "pi-roam.log"
        return log.read_text().splitlines() if log.exists() else []

    def menu(self):
        return self.ask("menu")

    # Waiting.

    def until(self, what, probe, seconds=WAIT):
        end = time.monotonic() + seconds
        while True:
            found = probe()
            if found:
                return found
            if time.monotonic() > end:
                self.fail(f"no {what} in {seconds} s; {self.now()}")
            time.sleep(0.05)

    def holds(self, what, probe, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.assertTrue(probe(), f"not any more: {what}; {self.now()}")
            time.sleep(0.05)

    def now(self):
        log = self.log.read_text(errors="replace")[-1500:]
        return f"windows: {self.windows()}; posts: {self.pi.posts}, links: {self.pi.links}\n{log}"

    def shown(self, window):
        return self.window(window)["page"]

    def covered(self, window):
        return not self.shown(window)

    def until_shown(self, window):
        self.until(f"page shown in window {window}", lambda: self.shown(window))

    def start_manual(self, integrated=False):
        """The app with a page whose bridge the test speaks for, after the app's `hello`."""
        self.pi.mode = "manual"
        window = self.start(integrated)
        self.until("hello from the app", lambda: self.page_there(window) and self.js(window, "latest()"))
        return window

    def page_there(self, window):
        return self.window(window)["url"] == f"http://127.0.0.1:{self.pi.port}/"

    def say(self, window, message):
        """Posts `message` (JavaScript) as the page."""
        self.js(window, f"post({message}); 0")

    def again(self, window):
        """The page says `hello` again and gets the app's answer; its number."""
        before = self.js(window, "latest()")
        self.say(window, "{ kind: 'hello', appearance: 'system' }")
        return self.until("the app's next hello", lambda: (n := self.js(window, "latest()")) > before and n)


def assert_values(test, values):
    """Holds `values` to the bridge's schema (`Values` in upstream's host-bridge/spec/schemas.ts): closed objects."""
    test.assertLessEqual(set(values), {"insets", "titlebarArea", "titlebarAreaInsetRight", "regions"})
    test.assertEqual(set(values["insets"]), {"top", "right", "bottom", "left"})
    test.assertEqual(set(values["titlebarArea"]), {"x", "y", "width", "height"})
    lengths = [*values["insets"].values(), *values["titlebarArea"].values(), values.get("titlebarAreaInsetRight", 0)]
    test.assertLessEqual(len(values["regions"]), 16)
    for region in values["regions"]:
        test.assertEqual(set(region), {"id", "x", "y", "width", "height"})
        lengths += [region[side] for side in ("x", "y", "width", "height")]
    ids = [region["id"] for region in values["regions"]]
    test.assertEqual(len(ids), len(set(ids)))
    for length in lengths:
        test.assertTrue(0 <= length <= 100_000, values)


class SignIn(AppTest):
    def test_signs_in_once_and_shows_the_page(self):
        window = self.start()
        self.until_shown(window)
        self.assertEqual((self.pi.links, self.pi.posts), (1, [200]))

    def test_a_link_used_up_by_someone_else_is_asked_for_once_more(self):
        self.pi.spoil = 1
        window = self.start()
        self.until_shown(window)
        self.assertEqual((self.pi.links, self.pi.posts), (2, [403, 200]))

    def test_a_failed_sign_in_is_tried_again_by_itself(self):
        self.pi.broken = 1
        window = self.start()
        self.until_shown(window)
        self.assertEqual((self.pi.links, self.pi.posts), (2, [500, 200]))

    def test_a_sign_in_that_goes_on_failing_waits_for_the_person(self):
        self.pi.broken = 2
        window = self.start()
        self.until("cover offering Try Again", lambda: self.button(window, "try again"))
        self.assertEqual(self.pi.posts, [500, 500])
        before = self.pi.sign_ins()
        self.holds("covered, no sign-in of the app's own",
                   lambda: self.covered(window) and self.pi.sign_ins() == before, 2.5)
        self.press(window, "try again")
        self.until_shown(window)
        self.assertEqual(self.pi.posts, [500, 500, 200])

    def test_a_sign_in_comes_back_to_where_the_page_was(self):
        window = self.start()
        self.until_shown(window)
        route = "/w/a%2Fb/%C3%A9%20c?q=%2F%26+d&e=%25#f%20g%2Fh"
        where = "location.pathname + location.search + location.hash"
        self.js(window, f"location.href = '{route}'; 0")
        self.until("the route", lambda: self.shown(window) and self.js(window, where) == route)
        self.js(window, "localStorage.removeItem('pi.sign-in'); 0")
        self.say(window, "{ kind: 'signedOut', sequence: latest() }")
        self.pi.broken = 1  # Also through a recovery.
        self.press(window, r"sign.?in")
        self.until_shown(window)
        self.assertEqual(self.js(window, where), route)
        self.assertEqual(self.pi.posts, [200, 500, 200])

    def assert_stays_signed_out(self, window):
        self.until("cover offering Sign In", lambda: self.covered(window) and self.button(window, r"sign.?in"))
        before = self.pi.sign_ins()
        self.holds("signed out, no sign-in of the app's own",
                   lambda: self.covered(window) and self.pi.sign_ins() == before, 2.5)
        self.assertEqual(self.pi.sign_ins(), (1, 1, 1))

    def test_signed_out_before_ready_waits_for_the_person(self):
        self.pi.mode = "signed-out"  # Its `ready`, right after, must not uncover it either.
        window = self.start()
        self.assert_stays_signed_out(window)
        self.pi.mode = "ready"
        self.press(window, r"sign.?in")
        self.until_shown(window)
        self.assertEqual((self.pi.links, self.pi.posts), (2, [200, 200]))

    def test_signed_out_once_shown_waits_for_the_person(self):
        window = self.start()
        self.until_shown(window)
        self.js(window, "localStorage.removeItem('pi.sign-in'); 0")
        self.say(window, "{ kind: 'signedOut', sequence: latest() }")
        self.assert_stays_signed_out(window)

    def test_signed_out_for_an_earlier_hello_is_ignored(self):
        window = self.start_manual()
        old = self.js(window, "latest()")
        self.assertGreater(self.again(window), old)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        before = self.pi.sign_ins()
        self.say(window, f"{{ kind: 'signedOut', sequence: {old} }}")
        self.holds("shown and signed in", lambda: self.shown(window) and self.pi.sign_ins() == before, 1.5)


class Windows(AppTest):
    """A new owner link uses up the one before: windows signing in at once must share one."""

    def release_together(self):
        """Lets the windows held asking for the Pi go on, at once."""
        # Held there and not at the sign-in's document: Chromium loads one address one after the other.
        time.sleep(0.5)
        self.pi.status_gate.set()

    def test_windows_without_a_sign_in_share_one(self):
        self.pi.status_gate.clear()
        first = self.start()
        windows = [first, self.new_window(first), self.new_window(first)]
        self.release_together()
        for window in windows:
            self.until_shown(window)
        self.assertEqual((self.pi.links, self.pi.posts), (1, [200]))

    def test_windows_with_a_refused_sign_in_share_one(self):
        first = self.start()
        self.until_shown(first)
        self.pi.revoke()
        self.pi.status_gate.clear()
        windows = [self.new_window(first), self.new_window(first)]
        self.release_together()
        for window in windows:
            self.until_shown(window)
        self.assertEqual((self.pi.links, self.pi.posts), (2, [200, 200]))
        self.assertEqual({self.js(w, "localStorage.getItem('pi.sign-in')") for w in windows}, self.pi.tokens)

    def test_a_window_closed_while_redeeming_leaves_the_others_to_sign_in(self):
        self.pi.post_gate.clear()
        first = self.start()
        self.until("link given to the first window", lambda: self.pi.links == 1)
        second = self.new_window(first)
        self.until("sign-in document asked for by the second", lambda: self.pi.opened == 2)
        time.sleep(0.5)  # The second gets to where it waits or redeems.
        self.ask("close", first)
        self.until("first window closed", lambda: self.windows(1))
        self.pi.post_gate.set()
        self.until_shown(second)


class Page(AppTest):
    def test_the_apps_hello(self):
        window = self.start_manual()
        hello = json.loads(self.js(window, "JSON.stringify(heard.find((m) => m.kind === 'hello'))"))
        self.assertEqual(hello["version"], 1)
        self.assertGreaterEqual(hello["sequence"], 1)
        self.assertIn("signIn", hello["capabilities"])
        assert_values(self, hello["values"])

    def test_only_a_ready_for_the_latest_hello_uncovers(self):
        window = self.start_manual()
        old = self.js(window, "latest()")
        self.assertGreater(self.again(window), old)
        self.say(window, f"{{ kind: 'ready', sequence: {old} }}")
        self.say(window, "{ version: 2, kind: 'ready', sequence: latest() }")
        self.holds("covered", lambda: self.covered(window), 1)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)

    def test_a_hello_and_a_bye_cover_a_shown_page(self):
        window = self.start_manual()
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        self.again(window)
        self.until("cover at the page's hello", lambda: self.covered(window), 3)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        self.say(window, "{ kind: 'bye' }")
        self.until("cover at the page's bye", lambda: self.covered(window), 3)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.holds("covered after a bye", lambda: self.covered(window), 1)

    def test_a_reload_covers_until_the_new_document_is_ready(self):
        window = self.start()
        self.until_shown(window)
        self.pi.mode = "manual"
        self.assertTrue(self.ask("shortcut", window, "Ctrl+R"))
        self.until("the new document", lambda: self.js(window, "mode === 'manual' && latest()"))
        self.until("cover over the new document", lambda: self.covered(window), 3)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        self.assertEqual(self.pi.sign_ins(), (1, 1, 1))

    def test_a_silent_page_is_shown_only_when_the_person_says_so(self):
        self.pi.mode = "silent"
        window = self.start()
        self.until("page", lambda: self.page_there(window))
        self.holds("covered", lambda: self.covered(window), SLOW + 2)
        self.assertEqual(self.pi.sign_ins(), (1, 1, 1))
        self.press(window, "show")
        self.until_shown(window)

    def test_a_late_ready_uncovers_a_slow_page(self):
        window = self.start_manual()
        self.holds("covered", lambda: self.covered(window), SLOW + 2)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)


class SystemTitleBar(AppTest):
    """The default: the desktop's own title bar, and nothing of the app's over the page."""

    def test_the_page_has_the_whole_window(self):
        window = self.start_manual()
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        now, hello = self.window(window), self.heard(window, "hello")[-1]
        self.assertFalse(now["frameless"])
        self.assertEqual(now["controls"], [])
        width, height = self.js(window, "[innerWidth, innerHeight]")
        self.assertEqual(now["view"], {"x": 0, "y": 0, "width": width, "height": height})
        self.assertEqual(hello["values"]["insets"], {"top": 0, "right": 0, "bottom": 0, "left": 0})
        self.assertEqual(hello["values"]["regions"], [])
        self.assertNotIn("pointer", hello["capabilities"])
        # The top of the page is the page's: no pointer is asked about, no drag starts.
        for what in ("move", "press", "release"):
            self.mouse(window, what, (width / 2, 10))
        time.sleep(0.5)
        self.assertEqual(self.heard(window, "pointer"), [])
        self.assertEqual(self.window(window)["moves"], 0)


class Navigation(AppTest):
    ROUTE = "{ kind: 'route', key: '/w/a?q=1', title: 'A', entry: 'push' }"
    WHERE = "location.pathname + location.search"

    def at_a_route(self, integrated=False):
        """A shown page that is at a route of its own."""
        window = self.start(integrated)
        self.until_shown(window)
        # By a person's click: Chromium's Back passes over a page that went on by itself.
        self.js(window, "addEventListener('click', () => { location.href = '/w/a?q=1'; }); 0")
        for what in ("press", "release"):
            self.mouse(window, what, (500, 400))
        self.until("the route", lambda: self.shown(window) and self.js(window, self.WHERE) == "/w/a?q=1")
        self.js(window, "globalThis.kept = true; 0")
        return window

    def assert_home_navigates(self, window, go):
        self.say(window, self.ROUTE)
        go()
        sent = self.until("navigate", lambda: self.heard(window, "navigate"))
        self.assertEqual(sent, [{"kind": "navigate", "version": 1, "key": "/", "entry": "push"}])
        self.holds("shown, the same document", lambda: self.shown(window) and self.js(window, "kept === true"), 1)
        self.assertEqual(self.js(window, self.WHERE), "/w/a?q=1")  # The page moves itself.

    def test_home_asks_a_page_with_routes_to_go_there(self):
        window = self.at_a_route()
        self.assertIn("route", self.heard(window, "hello")[-1]["capabilities"])
        self.assert_home_navigates(window, lambda: self.ask("shortcut", window, "Alt+Home"))

    def test_home_loads_the_root_of_a_page_without_routes(self):
        window = self.at_a_route()
        self.assertTrue(self.ask("shortcut", window, "Alt+Home"))
        self.until("the root", lambda: self.shown(window) and self.js(window, self.WHERE) == "/")
        self.assertEqual(self.pi.sign_ins(), (1, 1, 1))
        self.assertTrue(self.ask("shortcut", window, "Alt+Left"))
        self.until("the route, by Back", lambda: self.shown(window) and self.js(window, self.WHERE) == "/w/a?q=1")

    def test_home_does_nothing_under_the_cover(self):
        window = self.start_manual()
        self.js(window, "globalThis.kept = true; 0")
        self.say(window, self.ROUTE)
        self.ask("shortcut", window, "Alt+Home")
        self.holds("covered, asked nothing",
                   lambda: self.covered(window) and self.js(window, "kept === true")
                   and not self.heard(window, "navigate"), 1)

    def test_the_bars_buttons(self):
        window = self.at_a_route(integrated=True)
        self.press_control(window, "back")
        self.until("the root, by Back", lambda: self.shown(window) and self.js(window, self.WHERE) == "/")
        self.press_control(window, "forward")
        self.until("the route, by Forward", lambda: self.shown(window) and self.js(window, self.WHERE) == "/w/a?q=1")
        self.until("Forward with nowhere to go", lambda: not self.control(window, "forward")["enabled"])
        self.js(window, "globalThis.kept = true; 0")
        self.assert_home_navigates(window, lambda: self.press_control(window, "home"))

    def test_back_goes_to_a_page_that_went_on_by_itself(self):
        window = self.start(integrated=True)
        self.until_shown(window)
        self.js(window, "location.href = '/w/a?q=1'; 0")
        self.until("the route", lambda: self.shown(window) and self.js(window, self.WHERE) == "/w/a?q=1")
        self.press_control(window, "back")
        self.until("the page right behind", lambda: self.shown(window) and self.js(window, self.WHERE) == "/")

    def test_back_never_reaches_the_sign_in(self):
        window = self.start(integrated=True)
        self.until_shown(window)
        self.until("Back with nowhere to go", lambda: not self.control(window, "back")["enabled"])
        self.ask("shortcut", window, "Alt+Left")
        self.holds("shown at the root",
                   lambda: self.shown(window) and self.window(window)["url"].endswith(f":{self.pi.port}/"), 1)


class IntegratedTitleBar(AppTest):
    """PI_ROAM_INTEGRATED_TITLEBAR=1: the app's controls over the page, which hears where they are."""

    WINDOW_BUTTONS = "minimi[sz]e", "maximi[sz]e|restore", "close"
    CONTROLS = "back", "forward", "home", *WINDOW_BUTTONS

    def misfit(self, window):
        """What is wrong between the bar on screen and the latest values the page has; None when they agree."""
        now, values = self.window(window), self.values(window)
        assert_values(self, values)
        zoom, area, regions = now["zoom"], values["titlebarArea"], values["regions"]
        page = {"x": 0, "y": 0, "width": now["view"]["width"] / zoom, "height": now["view"]["height"] / zoom}
        inset = values.get("titlebarAreaInsetRight")

        def meet(a, b):
            return min(a["x"] + a["width"], b["x"] + b["width"]) - max(a["x"], b["x"]) > 1 \
                and min(a["y"] + a["height"], b["y"] + b["height"]) - max(a["y"], b["y"]) > 1

        def within(a, b):
            return a["x"] >= b["x"] - 1 and a["y"] >= b["y"] - 1 and a["x"] + a["width"] <= b["x"] + b["width"] + 1 \
                and a["y"] + a["height"] <= b["y"] + b["height"] + 1

        if area["width"] <= 0 or area["height"] <= 0 or not within(area, page):
            return f"titlebar area {area} in {page}"
        if values["insets"]["top"] < area["y"] + area["height"] - 1:
            return f"inset {values['insets']} above the bar's end {area}"
        if inset is not None and abs(area["x"] + area["width"] + inset - page["width"]) > 1:
            return f"right inset {inset} of {area} in {page}"
        for region in regions:
            if meet(region, area) or not within(region, page):
                return f"region {region} beside {area} in {page}"
        bar = self.bar(window)
        for pattern in self.CONTROLS:
            if not any(re.search(pattern, name) for name in bar):
                return f"no {pattern} in {list(bar)}"
        for name, control in bar.items():
            css = {side: (control[side] - now["view"].get(side, 0) * (side in "xy")) / zoom
                   for side in ("x", "y", "width", "height")}
            if not control["onTop"] or not any(within(css, region) for region in regions):
                return f"{name} at {css} not in the regions {regions}"
            right = any(re.search(pattern, name) for pattern in self.WINDOW_BUTTONS)
            if right != (css["x"] > area["x"]):
                return f"{name} on the wrong side of {area}"
        return None

    def until_fits(self, window):
        end = time.monotonic() + WAIT
        while (wrong := self.misfit(window)) and time.monotonic() < end:
            time.sleep(0.05)
        self.assertIsNone(wrong)

    def start_shown(self):
        window = self.start_manual(integrated=True)
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        return window

    def bar_point(self, window, across=0.5):
        """A point of the titlebar area, in the window."""
        zoom, area = self.window(window)["zoom"], self.values(window)["titlebarArea"]
        return (area["x"] + area["width"] * across) * zoom, (area["y"] + area["height"] / 2) * zoom

    def moves(self, window):
        return self.window(window)["moves"]

    def point_at(self, window, at):
        """Moves the pointer to `at` in the bar; the number the page is asked about it with."""
        before = max((m["ask"] for m in self.heard(window, "pointer")), default=0)
        self.mouse(window, "move", at)

        def asked():
            last = (self.heard(window, "pointer") or [None])[-1]
            return last and last["at"] and last["ask"] > before and last

        ask = self.until("a question about the pointer", asked)
        zoom = self.window(window)["zoom"]
        self.assertAlmostEqual(ask["at"]["x"], at[0] / zoom, delta=1.5)
        self.assertAlmostEqual(ask["at"]["y"], at[1] / zoom, delta=1.5)
        return ask["ask"]

    def answer(self, window, ask, control):
        """Answers about the pointer as the page: `control` is where one is, or None: the window drags there."""
        self.say(window, "{ kind: 'pointer', sequence: heard.filter((m) => m.values).at(-1).sequence, "
                         f"ask: {ask}, control: {json.dumps(control)} }}")
        time.sleep(0.2)  # Over the web channel; nothing tells that it came.

    def drag(self, window, at):
        """Presses at `at`, moves on while pressed, and lets go."""
        self.mouse(window, "press", at)
        for step in (15, 30):
            self.mouse(window, "drag", (at[0] + step, at[1]))
        time.sleep(0.3)  # As a hand: the button is still down when the page answers, or never does.
        self.mouse(window, "release", (at[0] + 30, at[1]))
        time.sleep(0.2)

    def test_the_page_hears_where_the_controls_are(self):
        window = self.start_manual(integrated=True)
        self.assertIn("pointer", self.heard(window, "hello")[-1]["capabilities"])
        self.say(window, "{ kind: 'ready', sequence: latest() }")
        self.until_shown(window)
        now = self.window(window)
        self.assertTrue(now["frameless"])
        # The page goes on under the bar, which takes no room of it.
        self.assertEqual((now["view"]["x"], now["view"]["y"]), (0, 0))
        self.assertEqual(now["view"]["height"], self.js(window, "innerHeight"))
        self.until_fits(window)

    def test_the_values_follow_the_window_and_the_zoom(self):
        window = self.start_shown()
        self.until_fits(window)
        for change in (lambda: self.ask("resize", window, "900 600"),
                       lambda: self.ask("shortcut", window, "Ctrl+="),
                       lambda: self.ask("resize", window, "1100 700"),
                       lambda: self.ask("shortcut", window, "Ctrl+0")):
            before = self.window(window)
            self.assertTrue(change())
            self.until("the change", lambda: any(self.window(window)[k] != before[k] for k in ("view", "zoom")))
            self.until_fits(window)
        sent = json.loads(self.js(window, "JSON.stringify(heard.filter((m) => m.values))"))
        numbers = [m["sequence"] for m in sent]
        self.assertEqual(numbers, sorted(set(numbers)))
        self.assertEqual({m["version"] for m in sent}, {1})
        # `values` aren't answered: the page stays shown without another `ready`.
        self.assertEqual([m["kind"] for m in sent].count("hello"), 1)
        self.assertTrue(self.shown(window))

    def test_a_ready_for_the_hello_counts_after_newer_values(self):
        window = self.start_manual(integrated=True)
        hello = self.js(window, "latest()")
        self.ask("resize", window, "900 600")
        self.until("new values", lambda: self.heard(window, "values"))
        self.say(window, f"{{ kind: 'ready', sequence: {hello} }}")
        self.until_shown(window)

    def test_the_window_drags_only_where_the_page_says_so(self):
        window = self.start_shown()
        self.js(window, "globalThis.presses = 0; addEventListener('mousedown', () => presses++); 0")
        here, there = self.bar_point(window, 0.4), self.bar_point(window, 0.6)
        self.point_at(window, here)
        self.drag(window, here)
        self.assertEqual(self.moves(window), 0, "dragged before the page answered")
        self.until("the press in the page", lambda: self.js(window, "presses") == 1)

        first = self.point_at(window, there)
        self.answer(window, first, None)
        self.drag(window, there)
        self.assertEqual(self.moves(window), 1)
        self.assertEqual(self.js(window, "presses"), 1, "the page got the drag's press")

        self.point_at(window, here)
        self.answer(window, first, None)
        self.drag(window, here)
        self.assertEqual(self.moves(window), 1, "dragged by the answer about another point")

        second = self.point_at(window, there)
        self.answer(window, second, None)
        self.answer(window, second, {"x": 0, "y": 0, "width": 900, "height": 44})  # The page changed under it.
        self.drag(window, there)
        self.assertEqual(self.moves(window), 1, "dragged a control of the page")
        self.until("the press in the page", lambda: self.js(window, "presses") == 3)

    def answer_by_itself(self, window):
        """The page answers about the pointer as a real one: a control right of its middle, else the window drags."""
        self.js(window, """globalThis.mouse = [];
            for (const kind of ["mousedown", "mouseup", "click"]) addEventListener(kind, () => mouse.push(kind));
            addEventListener("pi-host", ({ detail: { kind, ask, at } }) => {
                if (kind !== "pointer" || !at) return;
                const control = at.x < innerWidth / 2 ? null : { x: innerWidth / 2, y: 0, width: 200, height: 44 };
                post({ kind, ask, control, sequence: heard.filter((m) => m.values).at(-1).sequence });
            }); 0""")

    def seen(self, window):
        """The mouse events the page got since asked last."""
        return json.loads(self.js(window, "JSON.stringify(mouse.splice(0))"))

    def test_the_window_drags_from_a_fraction_of_a_pixel(self):
        # As a real mouse's: Qt offers a press nobody accepts to the parent again, at a rounded point.
        window = self.start_shown()
        self.answer_by_itself(window)
        for count, at in enumerate([(300.37, 20.62), (320.5, 21.5), (340, 22.25)], 1):
            self.point_at(window, at)
            time.sleep(0.2)
            self.drag(window, at)
            self.assertEqual(self.moves(window), count, at)
        self.assertEqual(self.seen(window), [])

    def test_a_press_waits_for_the_answer(self):
        window = self.start_shown()
        self.answer_by_itself(window)
        middle = self.window(window)["view"]["width"] / 2
        away, free, control = (middle, 400), (middle - 90.3, 20.7), (middle + 90.3, 20.7)
        # Nothing was asked about the point before the press.
        self.mouse(window, "move", away)
        self.drag(window, free)
        self.assertEqual(self.moves(window), 1)
        self.assertEqual(self.seen(window), [])

        self.mouse(window, "move", away)
        self.drag(window, control)
        self.assertEqual(self.seen(window), ["mousedown", "mouseup", "click"])
        self.assertEqual(self.moves(window), 1, "dragged a control")

        self.mouse(window, "move", away)
        for what in ("press", "release"):  # Over by the time of the answer.
            self.mouse(window, what, free)
        time.sleep(0.3)
        self.assertEqual(self.moves(window), 1)

        self.mouse(window, "double", control)
        time.sleep(0.3)
        self.assertEqual(self.window(window)["state"], "normal")
        self.mouse(window, "move", away)
        self.mouse(window, "double", free)
        self.until("maximized", lambda: self.window(window)["state"] == "maximized")

    def test_the_handle_drags_whatever_the_page_says(self):
        window = self.start_shown()  # It answers nothing.
        for change in (lambda: True, lambda: self.ask("resize", window, "500 600")):
            self.assertTrue(change())
            self.until_fits(window)
            before = self.moves(window)
            self.drag(window, (self.control(window, "minimi[sz]e")["x"] - 15.4, 20.3))
            self.assertEqual(self.moves(window), before + 1)

    def test_the_pointer_leaves(self):
        window = self.start_shown()
        at = self.bar_point(window)
        ask = self.point_at(window, at)
        self.answer(window, ask, None)
        self.mouse(window, "move", (at[0], 400))
        left = self.until("that the pointer left",
                          lambda: (m := self.heard(window, "pointer")[-1])["at"] is None and m)
        self.assertGreater(left["ask"], ask)
        self.drag(window, (at[0], 400))
        self.assertEqual(self.moves(window), 0)

    def test_a_double_click_where_the_window_drags_maximizes(self):
        window = self.start_shown()
        at = self.bar_point(window)
        self.mouse(window, "double", at)  # Not answered: the page's.
        time.sleep(0.2)
        self.assertEqual(self.window(window)["state"], "normal")
        self.answer(window, self.point_at(window, self.bar_point(window, 0.4)), None)
        self.mouse(window, "double", self.bar_point(window, 0.4))
        self.until("maximized", lambda: self.window(window)["state"] == "maximized")
        self.assertEqual(self.moves(window), 0)

    def test_the_edges_resize(self):
        window = self.start_shown()
        view = self.window(window)["view"]
        for count, at in enumerate([(1, 300), (view["width"] - 2, 300), (500, view["height"] - 2), (500, 1),
                                    (view["width"] - 2, view["height"] - 2)], 1):
            for what in ("move", "press", "release"):
                self.mouse(window, what, at)
            self.until(f"a resize at {at}", lambda: self.window(window)["resizes"] == count)
        self.assertEqual(self.moves(window), 0)

    def test_the_bar_works_under_the_cover(self):
        first = self.start(integrated=True)
        self.until_shown(first)
        self.pi.mode = "manual"
        window = self.new_window(first)
        self.until("the page's document", lambda: self.page_there(window) and self.js(window, "latest()"))
        self.assertTrue(self.covered(window))
        at = self.bar_point(window)
        self.mouse(window, "move", at)
        self.drag(window, at)
        self.assertEqual(self.moves(window), 1)
        self.assertTrue(all(m["at"] is None for m in self.heard(window, "pointer")))
        for name in ("back", "forward", "home"):
            self.assertFalse(self.control(window, name)["enabled"], name)
        self.press_control(window, "close")
        self.until("the window closed", lambda: self.windows(1))
        self.assertEqual(self.windows()[0]["id"], first)

    def test_the_window_buttons(self):
        window = self.start_shown()
        self.press_control(window, "maximi[sz]e")
        self.until("maximized", lambda: self.window(window)["state"] == "maximized")
        self.until_fits(window)
        self.press_control(window, "maximi[sz]e|restore")
        self.until("restored", lambda: self.window(window)["state"] == "normal")
        self.until_fits(window)
        self.press_control(window, "minimi[sz]e")
        self.until("minimized", lambda: self.window(window)["state"] == "minimized")

    def let_the_page_fill_the_screen(self, window):
        """A click on the page then takes it into full screen, and the next one out of it."""
        self.js(window, "addEventListener('click', () => document.fullscreenElement ? document.exitFullscreen() "
                        ": document.documentElement.requestFullscreen()); 0")

    def page_full_screen(self, window, on):
        for what in ("press", "release"):
            self.mouse(window, what, (500, 400))
        self.until(f"the page's full screen {'on' if on else 'off'}",
                   lambda: self.js(window, "document.fullscreenElement !== null") == on)

    def test_nothing_covers_a_full_screen_element(self):
        window = self.start_shown()
        self.let_the_page_fill_the_screen(window)
        self.page_full_screen(window, True)
        self.until("no bar", lambda: not self.window(window)["controls"])

        def whole():
            values = self.values(window)
            return not values["regions"] and values["insets"]["top"] == 0 and values["titlebarArea"]["height"] == 0

        self.until("values without a bar", whole)
        self.ask("shortcut", window, "Ctrl+Shift+P")
        self.holds("no menu", lambda: self.menu() is None, 0.5)
        self.page_full_screen(window, False)
        self.until("the bar", lambda: self.window(window)["controls"])
        self.until_fits(window)

    def until_state(self, window, state):
        self.until(state, lambda: self.window(window)["state"] == state)

    def test_full_screen_gives_the_window_back_as_it_was(self):
        window = self.start_shown()
        self.let_the_page_fill_the_screen(window)
        size = self.window(window)["view"]
        for state in ("normal", "maximized"):
            if state == "maximized":
                self.press_control(window, "maximi[sz]e")
                self.until_state(window, state)
            with self.subTest(state, by="F11"):
                self.ask("shortcut", window, "F11")
                self.until_state(window, "fullscreen")
                self.ask("shortcut", window, "F11")
                self.until_state(window, state)
                self.until_fits(window)
            with self.subTest(state, by="the page"):
                self.page_full_screen(window, True)
                self.until_state(window, "fullscreen")
                self.page_full_screen(window, False)
                self.until_state(window, state)
                self.until_fits(window)
        with self.subTest("maximized", by="Restore, over the cover"):
            self.ask("shortcut", window, "F11")
            self.until_state(window, "fullscreen")
            self.say(window, "{ kind: 'bye' }")
            self.press_control(window, "restore")
            self.until_state(window, "maximized")
            self.again(window)
            self.say(window, "{ kind: 'ready', sequence: latest() }")
            self.until_shown(window)
            self.until_fits(window)
        with self.subTest("F11 out of the page's full screen, which ends later"):
            self.page_full_screen(window, True)
            self.until_state(window, "fullscreen")
            self.ask("shortcut", window, "F11")
            self.until_state(window, "maximized")
            if self.js(window, "document.fullscreenElement !== null"):
                self.page_full_screen(window, False)
            self.holds("maximized", lambda: self.window(window)["state"] == "maximized", 0.5)
        self.press_control(window, "maximi[sz]e|restore")
        self.until_state(window, "normal")
        self.until("the size before", lambda: self.window(window)["view"] == size)


class Switcher(AppTest):
    def pis(self):
        """`pi-roam list --json` as of a machine with these Pis: the one shown, one that runs, and two that don't."""
        def pi(name, state, **more):
            return {"name": name, "state": state, "dataDir": str(self.home / "data/pi/pis" / name), **more}

        return [pi("default", "running", port=self.pi.port), pi("resting", "stopped"),
                pi("odd", "unknown", error="not yours"), pi("work", "running", port=1)]

    def list(self, pis):
        (self.home / "pis.json").write_text(json.dumps({"v": 1, "pis": pis}))
        self.fake_pi_roam(f"case \" $* \" in *' list '*) exec /bin/cat '{self.home}/pis.json';; esac\nexit 1")

    def item(self, name):
        return next((i for i in self.menu() or [] if re.search(rf"\b{name}\b", i["text"])), None)

    def assert_lists(self):
        self.until("the Pis", lambda: self.item("work"))
        for name in ("default", "resting", "odd", "work"):
            self.assertIsNotNone(self.item(name), self.menu())
        self.assertEqual([name for name in ("default", "resting", "odd", "work") if self.item(name)["checked"]],
                         ["default"])
        # Listing starts, stops and changes nothing.
        self.assertEqual(set(self.pi_roam_runs()), {"list --json"})

    def test_the_shortcut_lists_the_pis_and_a_pick_opens_one(self):
        work = FakePi(self.home / "data", "work")
        self.addCleanup(work.close)
        self.list(self.pis())
        window = self.start()
        self.until_shown(window)
        self.assertEqual(self.pi_roam_runs(), [])  # Nothing is asked before the person does.
        self.assertTrue(self.ask("shortcut", window, "Ctrl+Shift+P"))
        self.assert_lists()
        self.assertTrue(self.ask("pick", arg=self.item("work")["text"]))
        self.until("the other Pi's own window", lambda: work.posts == [200])
        self.assertEqual([args[1:] for args in self.processes().values() if "--pi" in args], [["--pi", "work"]])
        self.assertTrue(self.shown(window))
        self.assertEqual(self.pi.sign_ins(), (1, 1, 1))

    def test_the_bars_button_lists_the_pis(self):
        self.list(self.pis())
        window = self.start(integrated=True)
        self.until_shown(window)
        self.press_control(window, "switch pi")
        self.assert_lists()

    def test_a_list_that_fails_says_so_each_time(self):
        self.fake_pi_roam("exit 1")
        window = self.start()
        self.until_shown(window)
        runs = 0
        for script, words in (("echo 'no luck' >&2; exit 1", "no luck"), ("echo nonsense", "can't read"),
                              ("echo '{\"v\": 1, \"pis\": 7}'", "can't read"),
                              ("echo '{\"v\": 2, \"pis\": []}'", "version"),
                              (None, "installed")):
            with self.subTest(script=script):
                if script:
                    self.fake_pi_roam(script)
                    runs += 1
                else:
                    (self.home / "bin/pi-roam").unlink()
                self.assertIsNone(self.menu(), "still open from before")
                self.assertTrue(self.ask("shortcut", window, "Ctrl+Shift+P"))
                said = self.until(f"an item saying {words!r}", lambda: self.item(words))
                self.assertFalse(said["enabled"])
                # Of the Pis only this window's own is there.
                self.assertEqual([i["checked"] for i in self.menu() if i["enabled"]], [True])
                self.assertEqual(self.pi_roam_runs(), ["list --json"] * runs)
                self.assertTrue(self.shown(window))
                self.assertTrue(self.ask("dismiss"))
                self.until("the menu closed", lambda: self.menu() is None)


del AppTest  # Only its subclasses are tests.

if __name__ == "__main__":
    unittest.main(verbosity=2)
