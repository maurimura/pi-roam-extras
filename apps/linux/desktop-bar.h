// The window's own controls. By default they are the desktop's: its title bar stays, nothing lies over the page, and the
// bridge's values say so. With PI_ROAM_INTEGRATED_TITLEBAR=1 the window has no title bar and the page's top row is one,
// as in the macOS and Windows apps (TitlebarLayout.cs, SafeAreas.swift, TitlebarDrag.swift): Back, Forward, Home and the
// Pi switcher at its left, the window buttons at its right, and between them the page's own bar.
//
// Only the page knows where that bar may be dragged (host-bridge/spec/README.md, the capability `pointer`). So the page
// is asked about the pointer's point as it moves there. A press at the very point it answered as free is the window's. A
// press it hasn't answered for yet (a hand moves the mouse as it presses) waits for the answer, and what follows it with
// it: then it is the window's, or all of it goes to the page, as it does when no answer comes. Under the cover the whole
// row moves the window, and the handle beside the window buttons always does, also over a page that answers nothing.
//
// Moving and resizing are the compositor's (startSystemMove, startSystemResize): Wayland has no other way.
//
// Delete it before the window's other members go: it listens to the window, the view and the page.

#pragma once

#include <QtWebEngineWidgets>
#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include "pi-choice.h"
#include "pi-switcher.h"

class DesktopBar : public QObject
{
public:
	/// The bridge's values may have changed. Told from the event loop, never from within a call.
	std::function<void()> changed;
	/// Asks the page what is at a point of its viewport, in CSS pixels; (-1, -1): the pointer left the row.
	std::function<void(QPointF)> askPointer;
	/// Leaves full screen, back to the window as it was before.
	std::function<void()> leaveFullScreen;

	/// Before the window is shown first: whether it has a title bar is decided here.
	DesktopBar(QWidget *window, QWebEngineView *view, const PiChoice &choice, std::function<void()> home)
		: QObject(window), window(window), view(view),
		  switcher(new PiSwitcher(window, choice)),
		  overlaid(qEnvironmentVariable("PI_ROAM_INTEGRATED_TITLEBAR") == "1")
	{
		auto *keys = new QShortcut(QKeySequence("Ctrl+Shift+P"), window);
		keys->setAutoRepeat(false);
		shortcut = keys;
		connect(keys, &QShortcut::activated, this, [this] {
			// Nothing comes over what the page itself shows in full screen, a video say.
			if (pageIsWhole && this->shown && this->window->isFullScreen()) return;
			switcher->popup(pis && pis->isVisible() ? static_cast<QWidget *>(pis) : this->window);
		});
		connect(view->page(), &QWebEnginePage::fullScreenRequested, this,
			[this](const QWebEngineFullScreenRequest &request) { pageIsWhole = request.toggleOn(); });
		connect(view->page(), &QWebEnginePage::renderProcessTerminated, this, [this] { pageIsWhole = false; });
		if (!overlaid) return;

		window->setWindowFlag(Qt::FramelessWindowHint);
		window->setMinimumWidth(kMinimumWidth);
		later.setSingleShot(true);
		later.setInterval(0);
		connect(&later, &QTimer::timeout, this, [this] {
			if (std::exchange(iconsStale, false)) drawIcons();
			followPage();
			arrange();
			if (std::exchange(moved, false) && changed) changed();
		});
		patience.setSingleShot(true);
		connect(&patience, &QTimer::timeout, this, [this] { settle(); });
		build(choice, std::move(home));

		window->installEventFilter(this);
		watch(view);
		// These come from within the web engine, some while the page ends: looked at afterwards.
		const auto soon = [this] { later.start(); };
		connect(view->pageAction(QWebEnginePage::Back), &QAction::changed, this, soon);
		connect(view->pageAction(QWebEnginePage::Forward), &QAction::changed, this, soon);
		connect(view->page(), &QWebEnginePage::urlChanged, this, soon);
		connect(view->page(), &QWebEnginePage::zoomFactorChanged, this, soon);
		drawIcons();
		arrange();
	}

	~DesktopBar() override
	{
		delete shortcut;
		delete switcher;
		qDeleteAll(overlay); // Children of the window, but their buttons act through this.
	}

	bool integrated() const { return overlaid; }

	/// The page is on screen (`shown`) or covered. The page or the cover was raised meanwhile: the controls go back on top.
	void refresh(bool shown)
	{
		const bool before = std::exchange(this->shown, shown), uncovered = shown && !before;
		if (!overlaid) return;
		if (!shown) {
			held.clear();
			forgetPointer();
		}
		followPage();
		arrange();
		for (auto *widget : std::as_const(overlay)) widget->raise();
		if (uncovered) askAgain();
	}

	/// Where the controls cover the page: the bridge's `Values`, in the page's CSS pixels.
	QJsonObject values() const
	{
		const double zoom = view->zoomFactor(), width = window->width() / zoom;
		QJsonObject insets{{"top", 0}, {"right", 0}, {"bottom", 0}, {"left", 0}};
		if (!overlaid || window->isFullScreen()) {
			// The page's whole top row is its own: full width at any size (the inset). Under a title bar it has the
			// height it has in Radius; in full screen there is no title bar's row at all.
			return {{"insets", insets}, {"titlebarArea", rect(QRectF(0, 0, width, overlaid ? 0 : 44))},
				{"titlebarAreaInsetRight", 0}, {"regions", QJsonArray{}}};
		}
		const auto css = [zoom](const QRectF &box) {
			return QRectF(box.x() / zoom, box.y() / zoom, box.width() / zoom, box.height() / zoom);
		};
		insets["top"] = qCeil(row() / zoom);
		QJsonArray regions;
		const auto region = [&](const char *id, const QRect &box) {
			auto object = rect(css(box & window->rect()));
			object["id"] = id;
			regions << object;
		};
		region("window-controls", trailing->geometry());
		region("back-forward", placeOf(back) | placeOf(forward));
		region("home", placeOf(home));
		region("pi-switcher", placeOf(pis));
		return {{"insets", insets}, {"titlebarArea", rect(css(area()))},
			{"titlebarAreaInsetRight", quarter((window->width() - area().right()) / zoom)}, {"regions", regions}};
	}

	/// The page's answer to the point asked last: something of its own is there (`control`), or the window drags.
	void pointerControl(bool control)
	{
		if (!asked) return;
		answer = control ? Page : Window;
		if (!held.empty()) patience.start(0); // Not within the page's message.
	}

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (object == window) {
			follow(event->type());
			return false;
		}
		// The page's own widget: the web engine makes it, and a new one when it needs to.
		switch (event->type()) {
		case QEvent::ChildAdded: watch(static_cast<QChildEvent *>(event)->child()); return false;
		case QEvent::Leave: if (held.empty()) forgetPointer(); return false;
		case QEvent::Enter: ask(inWindow(object, static_cast<QEnterEvent *>(event)->position())); return false;
		case QEvent::MouseMove:
		case QEvent::MouseButtonPress:
		case QEvent::MouseButtonDblClick:
		case QEvent::MouseButtonRelease:
			// What the page's widget doesn't take comes to the view again, at a rounded point: seen already.
			if (object == view || !onPage(static_cast<QWidget *>(object), static_cast<QMouseEvent *>(event))) return false;
			event->accept(); // Else Qt goes on to the parent with it.
			return true;
		default: return false;
		}
	}

private:
	static constexpr int kRow = 44; // The page's own top bar, in Radius's shell too.
	static constexpr int kGap = 8; // Between the controls and the page's span.
	static constexpr int kEdge = 5, kCorner = 10; // Where a press resizes the window.
	static constexpr int kHandle = 28; // The handle's width.
	static constexpr int kPatience = 200; // Milliseconds a press waits for the page's answer.
	static constexpr int kMinimumWidth = 460; // Room for the controls and some of the page's bar.

	/// A press that may become a drag of the window, or on its second click maximizes it.
	class Drag
	{
	public:
		/// Takes `event`, at `at` in the window; `free`: a press there is the window's. Returns whether it was the drag's.
		bool take(QWidget *window, const QMouseEvent *event, QPointF at, bool free)
		{
			const bool left = event->button() == Qt::LeftButton;
			switch (event->type()) {
			case QEvent::MouseButtonPress:
			case QEvent::MouseButtonDblClick:
				if (!left) return state != None;
				state = free ? Held : None;
				from = at;
				if (free && event->type() == QEvent::MouseButtonDblClick) {
					state = Over;
					window->isMaximized() ? window->showNormal() : window->showMaximized();
				}
				return free;
			case QEvent::MouseMove:
				if (state == None) return false;
				// Its release went elsewhere: the compositor's, once it moved the window.
				if (!((event->buttons() | QGuiApplication::mouseButtons()) & Qt::LeftButton)) {
					state = None;
					return false;
				}
				// Not at the press: the compositor takes the pointer, and there would be no double click.
				if (state == Held && (at - from).manhattanLength() >= QApplication::startDragDistance()) {
					state = Over; // First: Qt may give the release within the call.
					auto *handle = window->windowHandle();
					// A press that waited may be over by now.
					if (handle && QGuiApplication::mouseButtons() & Qt::LeftButton) handle->startSystemMove();
				}
				return true;
			case QEvent::MouseButtonRelease:
				if (state == None) return false;
				if (left) state = None;
				return true;
			default: return false;
			}
		}

	private:
		enum { None, Held, Over } state = None;
		QPointF from;
	};

	/// A part of the row that is the app's own: it moves the window.
	class Surface : public QWidget
	{
	public:
		using QWidget::QWidget;

	protected:
		void mousePressEvent(QMouseEvent *event) override { take(event); }
		void mouseDoubleClickEvent(QMouseEvent *event) override { take(event); }
		void mouseMoveEvent(QMouseEvent *event) override { take(event); }
		void mouseReleaseEvent(QMouseEvent *event) override { take(event); }

	private:
		Drag drag;

		void take(QMouseEvent *event)
		{
			// Accepted also when it isn't: nothing under the surface is to get it.
			drag.take(window(), event, mapTo(window(), event->position()), !window()->isFullScreen());
		}
	};

	/// The part of the window's controls to take the window by, whatever the page has in its bar.
	class Handle : public Surface
	{
	public:
		using Surface::Surface;

	protected:
		void paintEvent(QPaintEvent *) override
		{
			QPainter painter(this);
			painter.setRenderHint(QPainter::Antialiasing);
			painter.setPen(Qt::NoPen);
			painter.setBrush(palette().color(QPalette::Disabled, QPalette::WindowText));
			const auto middle = QRectF(rect()).center();
			for (const int x : {-3, 3})
				for (const int y : {-6, 0, 6}) painter.drawEllipse(middle + QPointF(x, y), 1.25, 1.25);
		}
	};

	/// An edge or a corner of the window that resizes it.
	class Grip : public QWidget
	{
	public:
		Grip(QWidget *window, Qt::Edges edges) : QWidget(window), edges(edges)
		{
			const bool across = edges & (Qt::LeftEdge | Qt::RightEdge), down = edges & (Qt::TopEdge | Qt::BottomEdge);
			const bool falling = edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge);
			setCursor(across && down ? (falling ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
				: across ? Qt::SizeHorCursor : Qt::SizeVerCursor);
		}

		void place(QSize size)
		{
			const bool left = edges & Qt::LeftEdge, right = edges & Qt::RightEdge;
			const bool top = edges & Qt::TopEdge, bottom = edges & Qt::BottomEdge;
			const bool corner = (left || right) && (top || bottom);
			const int width = corner ? kCorner : left || right ? kEdge : size.width() - 2 * kCorner;
			const int height = corner ? kCorner : top || bottom ? kEdge : size.height() - 2 * kCorner;
			setGeometry(left ? 0 : right ? size.width() - width : kCorner,
				top ? 0 : bottom ? size.height() - height : kCorner, width, height);
		}

	protected:
		void mousePressEvent(QMouseEvent *event) override
		{
			if (auto *handle = window()->windowHandle(); handle && event->button() == Qt::LeftButton)
				handle->startSystemResize(edges);
		}

	private:
		const Qt::Edges edges;
	};

	QWidget *const window;
	QWebEngineView *const view;
	PiSwitcher *const switcher;
	const bool overlaid;
	QShortcut *shortcut = nullptr;

	QList<QWidget *> overlay; // What lies over the page and the cover, from the bottom up.
	Surface *strip = nullptr, *leading = nullptr, *trailing = nullptr;
	QList<Grip *> grips;
	QToolButton *back = nullptr, *forward = nullptr, *home = nullptr, *pis = nullptr;
	QToolButton *minimize = nullptr, *maximize = nullptr, *close = nullptr;
	QString name; // The Pi's.

	QTimer later;
	bool iconsStale = false;
	bool shown = false;
	bool pageIsWhole = false; // The page asked for full screen, not the person's F11.
	QJsonObject told; // The values as of the last look.
	bool moved = false; // They changed, and `changed` wasn't told yet.

	std::optional<QPointF> asked; // The point asked last, in the window; none while the pointer isn't the page's.
	enum { None, Page, Window } answer = None; // Whose that very point is, once the page said.
	Drag drag;
	/// A press that waits for the page's answer and what came after it, each with the page's widget it was for.
	std::vector<std::pair<QPointer<QWidget>, std::unique_ptr<QMouseEvent>>> held;
	QTimer patience;
	bool replaying = false; // What was held is on its way to the page.

	void build(const PiChoice &choice, std::function<void()> goHome)
	{
		strip = new Surface(window);
		leading = new Surface(window);
		trailing = new Surface(window);
		overlay = {strip, leading, trailing};
		strip->setObjectName("barStrip");
		leading->setObjectName("barLeading");
		trailing->setObjectName("barTrailing");
		for (auto *side : {leading, trailing}) {
			// Its own background: the icons stay readable over any page, one that keeps no room for them too.
			side->setAutoFillBackground(true);
			auto *line = new QHBoxLayout(side);
			line->setContentsMargins(kGap, 0, kGap, 0);
			line->setSpacing(2);
		}
		leading->setAccessibleName("Navigation");
		trailing->setAccessibleName("Window controls");

		back = button(leading, "barBack", "Back", "Alt+Left", [this] { goTo(view->history()->backItem()); });
		forward = button(leading, "barForward", "Forward", "Alt+Right", [this] { goTo(view->history()->forwardItem()); });
		home = button(leading, "barHome", "Home", "Alt+Home", std::move(goHome));
		pis = button(leading, "barSwitcher", "Switch Pi", "Ctrl+Shift+P", [this] { switcher->popup(pis); });
		pis->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
		pis->setLayoutDirection(Qt::RightToLeft); // Its arrow after its name.
		name = choice.arguments.value(0) == "--dir" ? QFileInfo(choice.directory).fileName()
			: choice.arguments.value(1, "default");
		pis->setAccessibleDescription(name);

		auto *handle = new Handle(trailing);
		handle->setObjectName("barHandle");
		handle->setAccessibleName("Move the window");
		handle->setToolTip("Drag to move the window");
		handle->setFixedWidth(kHandle);
		trailing->layout()->addWidget(handle);
		minimize = button(trailing, "barMinimize", "Minimize", {}, [this] { window->showMinimized(); });
		maximize = button(trailing, "barMaximize", "Maximize", {}, [this] {
			if (!window->isFullScreen()) window->isMaximized() ? window->showNormal() : window->showMaximized();
			else if (leaveFullScreen) leaveFullScreen();
		});
		close = button(trailing, "barClose", "Close", "Ctrl+W", [this] { window->close(); });

		for (const Qt::Edges edges : {Qt::Edges(Qt::TopEdge), Qt::Edges(Qt::BottomEdge), Qt::Edges(Qt::LeftEdge),
				 Qt::Edges(Qt::RightEdge), Qt::TopEdge | Qt::LeftEdge, Qt::TopEdge | Qt::RightEdge,
				 Qt::BottomEdge | Qt::LeftEdge, Qt::BottomEdge | Qt::RightEdge}) {
			grips << new Grip(window, edges);
			grips.last()->setObjectName("barGrip");
			overlay << grips.last();
		}
	}

	QToolButton *button(QWidget *side, const char *id, const QString &says, const QString &keys,
		std::function<void()> action)
	{
		auto *made = new QToolButton(side);
		made->setObjectName(id);
		made->setAutoRaise(true);
		made->setFocusPolicy(Qt::TabFocus); // A click leaves the keyboard in the page.
		made->setMinimumSize(32, 32);
		made->setIconSize({16, 16});
		made->setProperty("keys", keys);
		describe(made, says);
		connect(made, &QToolButton::clicked, this, [action = std::move(action)] { if (action) action(); });
		side->layout()->addWidget(made);
		side->layout()->setAlignment(made, Qt::AlignVCenter);
		return made;
	}

	static void describe(QToolButton *button, const QString &text)
	{
		const auto keys = button->property("keys").toString();
		button->setAccessibleName(text);
		button->setToolTip(keys.isEmpty() ? text
			: text + " (" + QKeySequence(keys).toString(QKeySequence::NativeText) + ")");
	}

	// How it looks.

	void drawIcons()
	{
		back->setIcon(icon("go-previous-symbolic", QStyle::SP_ArrowBack));
		forward->setIcon(icon("go-next-symbolic", QStyle::SP_ArrowForward));
		home->setIcon(icon("go-home-symbolic", QStyle::SP_DirHomeIcon));
		pis->setIcon(icon("pan-down-symbolic", QStyle::SP_ArrowDown));
		minimize->setIcon(icon("window-minimize-symbolic", QStyle::SP_TitleBarMinButton));
		maximize->setIcon(window->isMaximized() || window->isFullScreen()
			? icon("window-restore-symbolic", QStyle::SP_TitleBarNormalButton)
			: icon("window-maximize-symbolic", QStyle::SP_TitleBarMaxButton));
		close->setIcon(icon("window-close-symbolic", QStyle::SP_TitleBarCloseButton));
	}

	/// The icon theme's `name`, else the style's own, as a shape in the text's colour: Pi may be dark on a light desktop,
	/// and the style's are drawn for a light one.
	QIcon icon(const QString &name, QStyle::StandardPixmap standard) const
	{
		const auto found = QIcon::hasThemeIcon(name) ? QIcon::fromTheme(name)
			: window->style()->standardIcon(standard, nullptr, window);
		const auto shape = found.pixmap(QSize(16, 16), window->devicePixelRatio());
		QIcon tinted;
		for (const auto &[mode, group] : {std::pair(QIcon::Normal, QPalette::Active),
				 std::pair(QIcon::Disabled, QPalette::Disabled)}) {
			auto drawn = shape;
			QPainter painter(&drawn);
			painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
			painter.fillRect(drawn.rect(), window->palette().color(group, QPalette::WindowText));
			painter.end();
			tinted.addPixmap(drawn, mode);
		}
		return tinted;
	}

	/// Whether the page may go there: the sign-in document stays in the history, where the window lets nobody go.
	static bool leads(const QWebEngineHistoryItem &item)
	{
		return item.isValid() && !item.url().path().startsWith("/_pi-roam/");
	}

	/// To the very entry behind or ahead: Chromium's own Back skips one the page went on from without a click.
	void goTo(const QWebEngineHistoryItem &item)
	{
		if (shown && leads(item)) view->history()->goToItem(item);
	}

	/// What the buttons can do now.
	void followPage()
	{
		auto *history = view->history();
		back->setEnabled(shown && leads(history->backItem()));
		forward->setEnabled(shown && leads(history->forwardItem()));
		home->setEnabled(shown);
	}

	// Where it is, in the window (which the page fills).

	/// The row's height: the page's bar is no lower than 44 CSS pixels, so a page zoomed in has a higher one.
	int row() const { return qRound(kRow * qMax(1.0, view->zoomFactor())); }

	/// The row's part between the controls: the page's.
	QRectF area() const
	{
		const int left = leading->width() + kGap;
		return QRectF(left, 0, qMax(0, window->width() - trailing->width() - kGap - left), row());
	}

	QRect placeOf(const QWidget *button) const { return {button->mapTo(window, QPoint()), button->size()}; }

	static double quarter(double value) { return qBound(0.0, std::round(value * 4) / 4, 100000.0); }

	static QJsonObject rect(const QRectF &box)
	{
		return {{"x", quarter(box.x())}, {"y", quarter(box.y())}, {"width", quarter(box.width())},
			{"height", quarter(box.height())}};
	}

	/// Lays the controls out for the window as it is.
	void arrange()
	{
		const bool whole = window->isFullScreen(), large = window->isMaximized();
		// In full screen the page has every pixel. Its cover hasn't: closing stays at hand.
		const bool visible = !whole || !shown;

		const auto text = pis->fontMetrics().elidedText(name, Qt::ElideMiddle, qBound(24, window->width() / 4 - 40, 180));
		pis->setText(QString(text).replace('&', "&&"));
		describe(maximize, large || whole ? "Restore" : "Maximize");

		strip->setGeometry(0, 0, window->width(), row());
		for (auto *side : {leading, trailing}) {
			const int width = side->sizeHint().width();
			side->setGeometry(side == leading ? 0 : window->width() - width, 0, width, row());
			side->layout()->setGeometry(side->rect()); // Also before it is on screen.
		}
		for (auto *grip : std::as_const(grips)) grip->place(window->size());

		strip->setVisible(!shown && !whole);
		leading->setVisible(visible);
		trailing->setVisible(visible);
		for (auto *grip : std::as_const(grips)) grip->setVisible(!whole && !large);

		if (auto now = values(); now != told) {
			told = std::move(now);
			moved = true;
			later.start();
			// The page's answer was for the layout before.
			forgetPointer();
			askAgain();
		}
	}

	void follow(QEvent::Type type)
	{
		switch (type) {
		case QEvent::WindowStateChange: iconsStale = true; [[fallthrough]];
		case QEvent::Resize: return arrange();
		case QEvent::PaletteChange:
		case QEvent::StyleChange:
		case QEvent::FontChange:
		case QEvent::ThemeChange:
		case QEvent::DevicePixelRatioChange:
			iconsStale = true;
			return later.start();
		default: return;
		}
	}

	// The pointer over the page.

	void watch(QObject *object)
	{
		if (!object->isWidgetType()) return;
		object->installEventFilter(this);
		for (auto *child : object->children()) watch(child);
	}

	QPointF inWindow(QObject *object, QPointF at) const { return static_cast<QWidget *>(object)->mapTo(window, at); }

	bool draggable() const { return shown && !window->isFullScreen(); }

	/// The mouse over the page's `widget`. Returns whether the page isn't to get it, or not yet.
	bool onPage(QWidget *widget, QMouseEvent *event)
	{
		if (replaying) return false;
		if (!held.empty()) return hold(widget, event);
		const auto at = inWindow(widget, event->position());
		if (event->button() == Qt::LeftButton && event->type() != QEvent::MouseButtonRelease) {
			ask(at);
			if (asked && answer == None) {
				patience.start(kPatience);
				return hold(widget, event);
			}
		}
		if (drag.take(window, event, at, asked == at && answer == Window && draggable())) return true;
		if (event->type() == QEvent::MouseMove) {
			// A drag of the page's own (a selection, say) is no look for a place to move the window.
			event->buttons() == Qt::NoButton ? ask(at) : forgetPointer();
		}
		return false;
	}

	bool hold(QWidget *widget, QMouseEvent *event)
	{
		held.emplace_back(widget, static_cast<QMouseEvent *>(event->clone()));
		return true;
	}

	/// The press held is the window's if the page said so by now; else the page gets it and what followed, in order.
	void settle()
	{
		const bool ours = asked && answer == Window && draggable();
		const auto events = std::exchange(held, {});
		replaying = true;
		for (const auto &[widget, event] : events) {
			if (!widget) continue;
			if (ours) drag.take(window, event.get(), inWindow(widget, event->position()), true);
			else QCoreApplication::sendEvent(widget, event.get());
		}
		replaying = false;
		// The pointer went on meanwhile, and nothing was asked about it.
		if (QGuiApplication::mouseButtons() == Qt::NoButton) askAgain();
	}

	/// The pointer is at `at` over the page: asks about it if it is in the page's part of the row.
	void ask(QPointF at)
	{
		if (!draggable() || !area().contains(at)) return forgetPointer();
		if (asked == at) return;
		asked = at;
		answer = None;
		if (askPointer) askPointer(at / view->zoomFactor());
	}

	/// Asks about a pointer at rest, after what is under it changed.
	void askAgain()
	{
		const auto at = window->mapFromGlobal(QPointF(QCursor::pos()));
		if (!window->underMouse() || QApplication::activePopupWidget()) return;
		if (auto *under = window->childAt(at.toPoint()); under && (under == view || view->isAncestorOf(under))) ask(at);
	}

	void forgetPointer()
	{
		answer = None;
		if (!std::exchange(asked, std::nullopt)) return;
		if (askPointer) askPointer(QPointF(-1, -1));
	}
};
