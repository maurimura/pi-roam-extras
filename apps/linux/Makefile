PREFIX ?= $(HOME)/.local
PKGS = Qt6WebEngineWidgets Qt6WebChannel Qt6DBus Qt6Network
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++20 -Wall -Wextra -fPIC $(shell pkg-config --cflags $(PKGS))
MOC ?= /usr/lib/qt6/moc
HEADERS = $(wildcard *.h)

pi-roam-app: main.cpp main.moc $(HEADERS)
	$(CXX) $(CXXFLAGS) main.cpp -o $@ $(LDFLAGS) $(shell pkg-config --libs $(PKGS))
main.moc: main.cpp $(HEADERS)
	$(MOC) $< -o $@
install: pi-roam-app
	install -Dm755 pi-roam-app $(DESTDIR)$(PREFIX)/bin/pi-roam-app
	install -Dm644 icon-512.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/512x512/apps/pi-roam-app.png
	install -d $(DESTDIR)$(PREFIX)/share/applications
	sed 's|@BIN@|$(PREFIX)/bin/pi-roam-app|' pi-roam-app.desktop.in > $(DESTDIR)$(PREFIX)/share/applications/pi-roam-app.desktop
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/pi-roam-app $(DESTDIR)$(PREFIX)/share/icons/hicolor/512x512/apps/pi-roam-app.png $(DESTDIR)$(PREFIX)/share/applications/pi-roam-app.desktop
test:
	python3 tests/app_test.py
clean:
	rm -f pi-roam-app main.moc
.PHONY: install uninstall test clean
