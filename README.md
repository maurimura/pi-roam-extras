# Pi Roam for Linux (unofficial)

A native Qt 6 window for the Pi on this computer. Modelled on the macOS and Windows apps of
https://github.com/earendil-works/pi (MIT, `LICENSE-pi`). Not affiliated with Earendil.

Needs `qt6-webengine`, `qt6-webchannel`, a C++20 compiler, `make` and `pkg-config`.

    make install      # into ~/.local (PREFIX=... for elsewhere)
    make uninstall

`pi-roam-app [--pi <name>]` starts the Pi if it isn't running, signs in and shows it. Closing it leaves the Pi running.

Keys: Ctrl+R reload, Ctrl+Shift+N new window, Ctrl+W close, Ctrl+Q quit, Ctrl +/-/0 zoom, Alt+Left/Right history, F11.

Not done: the title bar merged into the page, dragging files out, deep links, remote Pis, automated tests, a package.
