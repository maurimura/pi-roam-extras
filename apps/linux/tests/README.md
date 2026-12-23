# Tests

    python3 tests/app_test.py                       # all, about three and a half minutes with the builds
    python3 tests/app_test.py Windows               # one class: SignIn, Windows, Page, SystemTitleBar,
                                                    # Navigation, IntegratedTitleBar or Switcher
    PI_ROAM_APP=/path/to/pi-roam-app python3 tests/app_test.py    # a binary already built

They need the app's own build tools, Python 3 (its standard library only), and no display.

The app is run as it is, one process per test, against a fake Pi (a command socket and a web server on a free port of
127.0.0.1). It is built in a temporary copy of the checkout. Its home, its XDG directories and its `PATH` are temporary
and empty, and it gets no session bus: the tests reach no real Pi and no real profile, and start no server. The only
`pi-roam` there is a fake one a test puts on that `PATH`. A test ends every process that has its temporary home, so also
the app of another Pi that the switcher started.

`probe.cpp` is preloaded into the app. It says what is on top in each window (the page or the cover), its texts and
buttons, runs scripts in the page, clicks buttons, triggers shortcuts, moves the mouse and picks from the open menu. It
stands in for the window manager's moves and resizes, which it counts. It knows Qt's classes only, so the tests
depend on what a person sees: a button saying "Sign In" once signed out, one with "Show" for a slow page,
"Try Again" once the app gave up. The integrated bar's buttons go by their accessible names ("Back", "Switch Pi").

What they hold the app to is upstream's: `apps/roam/plugins/host-bridge/spec/README.md`, and the macOS app's
`WindowState.swift` and `SignInGroup.swift`.

Not covered: a real Pi and its page, real window managers, their moving and resizing, and focus (the platform is
`offscreen`), shortcuts as keys, starting `pi-roam`, a crashed page, a Pi that stops or moves to another port,
downloads, permissions, links to other sites.
