// Test probe, LD_PRELOADed into an unmodified pi-roam-app: says over the socket $PI_TEST_PROBE what its windows show
// and presses what a person would. It knows Qt's classes only, none of the app's.
// One JSON line each way: {"do": what, "window": id, "arg": text}, answered by {"value": …}. What to do: "windows",
// "menu" (the open one's items), "pick" (one of them), "dismiss" (the menu), "click", "shortcut", "close", "js",
// "resize" ("w h") or "mouse" ("move x y", "press x y", "double x y", "drag x y": moved while pressed, "release x y",
// in the window, or "leave").

#include <QtWebEngineWidgets>
#include <QLocalServer>
#include <QLocalSocket>

// Qt Gui's own, exported for Qt Test: a mouse event as the platform would bring it.
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow *window, const QPointF &local, const QPointF &global,
	Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type, Qt::KeyboardModifiers mods, int timestamp);

// The window manager's part, which `offscreen` has none of: these take the app's calls, and count them.
static void count(QWindow *window, const char *what) { window->setProperty(what, window->property(what).toInt() + 1); }
bool QWindow::startSystemMove() { return count(this, "probeMoves"), true; }
bool QWindow::startSystemResize(Qt::Edges) { return count(this, "probeResizes"), true; }

static QWebEngineView *viewOf(QWidget *window) { return window->findChild<QWebEngineView *>(); }

static QList<QWidget *> windows()
{
	static int last = 0;
	QList<QWidget *> found;
	for (auto *widget : QApplication::topLevelWidgets()) {
		if (!widget->isVisible() || !viewOf(widget)) continue;
		if (!widget->property("probeId").isValid()) widget->setProperty("probeId", ++last);
		found << widget;
	}
	std::sort(found.begin(), found.end(),
		[](auto *a, auto *b) { return a->property("probeId").toInt() < b->property("probeId").toInt(); });
	return found;
}

/// What a button is to a person: its name for a screen reader, else its words or its tooltip.
static QString nameOf(const QAbstractButton *button)
{
	for (const auto &name : {button->accessibleName(), button->text().remove('&'), button->toolTip()})
		if (!name.isEmpty()) return name;
	return {};
}

static QJsonObject box(QWidget *widget, QWidget *window)
{
	const QRect rect(widget->mapTo(window, QPoint()), widget->size());
	return {{"x", rect.x()}, {"y", rect.y()}, {"width", rect.width()}, {"height", rect.height()}};
}

static QMenu *openMenu()
{
	if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) return menu;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *menu = qobject_cast<QMenu *>(widget); menu && menu->isVisible()) return menu;
	return nullptr;
}

static QJsonObject describe(QWidget *window)
{
	// What is on top in the middle: the page, or something over it.
	auto *view = viewOf(window);
	auto *top = window->childAt(window->rect().center());
	const bool page = top && (top == view || view->isAncestorOf(top));
	QJsonArray labels, buttons;
	for (auto *label : window->findChildren<QLabel *>())
		if (label->isVisible() && !label->text().isEmpty()) labels << label->text();
	for (auto *button : window->findChildren<QAbstractButton *>())
		if (button->isVisible() && button->isEnabled()) buttons << button->text().remove('&');
	QJsonArray controls;
	for (auto *button : window->findChildren<QAbstractButton *>()) {
		if (!button->isVisible() || button->window() != window) continue;
		auto control = box(button, window);
		control["name"] = nameOf(button);
		control["enabled"] = button->isEnabled();
		control["onTop"] = window->childAt(button->mapTo(window, button->rect().center())) == button;
		controls << control;
	}
	const auto *handle = window->windowHandle();
	const auto state = window->isMinimized() ? "minimized" : window->isFullScreen() ? "fullscreen"
		: window->isMaximized() ? "maximized" : "normal";
	return {{"controls", controls}, {"view", box(view, window)}, {"zoom", view->zoomFactor()}, {"state", state},
		{"frameless", window->windowFlags().testFlag(Qt::FramelessWindowHint)},
		{"moves", handle->property("probeMoves").toInt()}, {"resizes", handle->property("probeResizes").toInt()},
		{"id", window->property("probeId").toInt()}, {"page", page}, {"title", window->windowTitle()},
		{"url", view->url().toString()}, {"labels", labels}, {"buttons", buttons}};
}

static bool mouse(QWidget *window, const QStringList &words)
{
	auto *handle = window->windowHandle();
	if (words == QStringList{"leave"}) {
		QCursor::setPos(window->mapToGlobal(QPoint(-50, -50)));
		QEvent leave(QEvent::Leave);
		return QCoreApplication::sendEvent(handle, &leave), true;
	}
	if (words.size() != 3) return false;
	// Fractions of a pixel too, as a compositor gives them.
	const QPointF at(words[1].toDouble(), words[2].toDouble()), global = window->mapToGlobal(at);
	QCursor::setPos(global.toPoint());
	static int now = 0;
	const auto event = [&](QEvent::Type type) {
		const bool move = type == QEvent::MouseMove, down = type == QEvent::MouseButtonPress || words[0] == "drag";
		now += type == QEvent::MouseButtonPress && words[0] == "press" ? 5000 : 10; // Two presses are no double click.
		qt_handleMouseEvent(handle, at, global, down ? Qt::LeftButton : Qt::NoButton,
			move ? Qt::NoButton : Qt::LeftButton, type, Qt::NoModifier, now);
	};
	if (words[0] == "move" || words[0] == "drag") return event(QEvent::MouseMove), true;
	if (words[0] == "release") return event(QEvent::MouseButtonRelease), true;
	event(QEvent::MouseButtonPress);
	if (words[0] == "double") {
		event(QEvent::MouseButtonRelease);
		event(QEvent::MouseButtonPress);
		event(QEvent::MouseButtonRelease);
	}
	return true;
}

static bool act(QWidget *window, const QString &what, const QString &arg)
{
	if (what == "close") return QTimer::singleShot(0, window, &QWidget::close), true;
	if (what == "mouse") return mouse(window, arg.split(' '));
	if (what == "resize") return window->resize(arg.section(' ', 0, 0).toInt(), arg.section(' ', 1).toInt()), true;
	if (what == "click") {
		for (auto *button : window->findChildren<QAbstractButton *>())
			if (button->isVisible() && button->isEnabled() && nameOf(button) == arg)
				return QTimer::singleShot(0, button, &QAbstractButton::click), true;
	}
	if (what == "shortcut") {
		const QKeySequence keys(arg);
		for (auto *shortcut : window->findChildren<QShortcut *>())
			if (shortcut->isEnabled() && shortcut->keys().contains(keys))
				return QMetaObject::invokeMethod(shortcut, "activated", Qt::QueuedConnection);
		for (auto *action : window->findChildren<QAction *>())
			if (action->shortcuts().contains(keys)) return QTimer::singleShot(0, action, &QAction::trigger), true;
	}
	return false;
}

static void answer(QLocalSocket *socket, const QJsonObject &request)
{
	const auto reply = [socket = QPointer<QLocalSocket>(socket)](const QJsonValue &value) {
		if (socket) socket->write(QJsonDocument(QJsonObject{{"value", value}}).toJson(QJsonDocument::Compact) + '\n');
	};
	const auto what = request["do"].toString(), arg = request["arg"].toString();
	if (what == "windows") {
		QJsonArray all;
		for (auto *window : windows()) all << describe(window);
		return reply(all);
	}
	if (what == "menu" || what == "pick" || what == "dismiss") {
		auto *menu = openMenu();
		if (!menu) return reply(QJsonValue::Null);
		if (what == "dismiss") return reply(menu->close());
		QJsonArray items;
		for (auto *action : menu->actions()) {
			if (action->isSeparator() || !action->isVisible()) continue;
			const auto text = action->text().remove('&');
			if (what == "pick" && text == arg && action->isEnabled()) {
				menu->setActiveAction(action);
				QCoreApplication::postEvent(menu, new QKeyEvent(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier));
				return reply(true);
			}
			items << QJsonObject{{"text", text}, {"enabled", action->isEnabled()}, {"checked", action->isChecked()}};
		}
		return what == "menu" ? reply(items) : reply(false);
	}
	for (auto *window : windows()) {
		if (window->property("probeId").toInt() != request["window"].toInt()) continue;
		if (what != "js") return reply(act(window, what, arg));
		return viewOf(window)->page()->runJavaScript(arg, QWebEngineScript::MainWorld,
			[reply](const QVariant &value) { reply(QJsonValue::fromVariant(value)); });
	}
	reply(false);
}

static void start()
{
	qunsetenv("LD_PRELOAD"); // Not in the web engine's processes.
	const auto path = qEnvironmentVariable("PI_TEST_PROBE");
	if (path.isEmpty()) return;
	QMetaObject::invokeMethod(qApp, [path] {
		auto *server = new QLocalServer(qApp);
		if (!server->listen(path)) qFatal("The probe can't listen");
		QObject::connect(server, &QLocalServer::newConnection, server, [server] {
			auto *socket = server->nextPendingConnection();
			QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
			QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket] {
				if (socket->canReadLine()) answer(socket, QJsonDocument::fromJson(socket->readLine()).object());
			});
		});
	}, Qt::QueuedConnection);
}
Q_COREAPP_STARTUP_FUNCTION(start)
