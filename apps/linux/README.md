# Pi Roam for Linux (unofficial)

A native Qt 6 window for the Pi on this computer. Modelled on the macOS and Windows apps of
https://github.com/earendil-works/pi (MIT, `LICENSE-pi`). Not affiliated with Earendil.

Needs `qt6-webengine`, `qt6-webchannel`, a C++20 compiler, `make` and `pkg-config`.

    make install      # into ~/.local (PREFIX=... for elsewhere)
    make uninstall

    pi-roam-app                     # the default Pi
    pi-roam-app --pi dev            # a named Pi
    pi-roam-app --dir /path/to/pi   # a Pi kept in its own directory

The app uses `pi-roam start` if the Pi isn't running. Closing the window leaves the Pi running.
Use either `--pi` or `--dir`, not both. Names start with a lowercase letter or digit and contain up to 32
lowercase letters, digits, underscores or hyphens. Use a dedicated data directory for `--dir`, not a project
folder: `pi-roam start` makes the directory private (mode `0700`).

The app asks before saving downloads and before granting clipboard read/write, microphone or camera permission. Decline unexpected requests.

Windows for the same Pi share a sign-in. If the page signs out, choose **Sign In** to continue.
If the page takes longer than eight seconds, you can reload or, when a page is available, choose **Show Anyway**.

Upgrading from the first version: web profiles are now keyed by the Pi's data directory rather than its name.
The app uses a fresh web profile; it doesn't migrate the old profile's browser storage.

## Desktop controls

Press **Ctrl+Shift+P** to list local Pis. Opening the menu doesn't start them. Picking a different Pi opens
or raises its window and leaves the current one open. **Alt+Home** goes to the current Pi's home page.

The desktop's own title bar is the default. To try the experimental integrated title bar, close all app windows
for that Pi first (a second launch just raises the existing window), then run:

    PI_ROAM_INTEGRATED_TITLEBAR=1 pi-roam-app

This puts Back, Forward, Home and the Pi switcher on the left and the window controls on the right.
The desktop compositor handles moving and resizing. To switch back, close the windows and launch normally.

Other keys: Ctrl+R reload, Ctrl+Shift+N new window, Ctrl+W close, Ctrl+Q quit, Ctrl +/-/0 zoom,
Alt+Left/Right history, F11 fullscreen.

Run `make test` with Python 3 for [headless tests](tests/README.md). They use a fake Pi and temporary profiles.

Not done: dragging files out, deep links, remote Pis, a package.
