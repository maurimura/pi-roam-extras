// Pi Roam for Linux (unofficial): a native Qt window showing the page of the Pi on this computer.
//
// It follows the macOS and Windows apps of https://github.com/earendil-works/pi (MIT, see LICENSE-pi):
//  - PiChannel asks the server over <data directory>/server.sock for its port and for one-time owner links.
//  - Window signs the page in with such a link (kept in the page's localStorage, as in a browser), then shows it.
//  - Bridge is the host's side of apps/roam/plugins/host-bridge/spec, with the capabilities signIn, route and pointer.
//  - DesktopBar has the window's own controls and says where they cover the page. The window keeps the desktop's title
//    bar, and the page is not covered, unless the controls are integrated into the page's top row.

#include <QtWebEngineWidgets>
#include <QWebChannel>
#include <QWebEngineNotification>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QLocalServer>
#include <QLocalSocket>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <optional>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "lifecycle.h"
#include "page_scripts.h"
#include "pi-choice.h"
#include "desktop-bar.h"
#include "pi-switcher.h"

static const QString kSignedInPath = QStringLiteral("/_pi-roam/signed-in");

static void notify(const QString &title, const QString &body)
{
	auto call = QDBusMessage::createMethodCall("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
		"org.freedesktop.Notifications", "Notify");
	call << QString("Pi Roam") << 0u << QString("pi-roam-app") << title << body.toHtmlEscaped() << QStringList()
		 << QVariantMap{{"desktop-entry", "pi-roam-app"}} << -1;
	QDBusConnection::sessionBus().send(call);
}

static QString quoted(const QString &text)
{
	const auto array = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
	return QString::fromUtf8(array.mid(1, array.size() - 2));
}

/// The command channel of one Pi: one JSON line each way per connection.
class PiChannel
{
public:
	enum Status { Ok, NoPi, Starting, NotOwners, Failed };
	using Answer = std::function<void(Status, QJsonObject)>;

	explicit PiChannel(PiChoice choice) : choice(std::move(choice)) {}

	const PiChoice choice;

	void ask(QObject *context, const QJsonObject &request, Answer answer) const
	{
		// The answer decides which origin the window trusts: the directory and the peer must be this user's.
		const int opened = open(QFile::encodeName(choice.directory).constData(), O_PATH | O_DIRECTORY | O_CLOEXEC);
		if (opened < 0) return later(context, answer, errno == ENOENT ? NoPi : NotOwners);
		const std::shared_ptr<void> held(nullptr, [opened](void *) { close(opened); });
		struct stat info {}, found {};
		if (fstat(opened, &info) != 0 || info.st_uid != getuid()) return later(context, answer, NotOwners);
		// No Pi ran here yet: its start makes the directory private.
		if (fstatat(opened, "server.sock", &found, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT)
			return later(context, answer, NoPi);
		if (info.st_mode & 077) return later(context, answer, NotOwners);

		auto *socket = new QLocalSocket(context);
		auto *timer = new QTimer(socket);
		auto done = std::make_shared<bool>(false);
		auto finish = [=](Status status, const QJsonObject &object = {}) {
			if (*done) return;
			*done = true;
			socket->deleteLater();
			answer(status, object);
		};
		timer->setSingleShot(true);
		QObject::connect(timer, &QTimer::timeout, socket, [=] { finish(Failed); });
		QObject::connect(socket, &QLocalSocket::errorOccurred, socket, [=] { finish(NoPi); });
		QObject::connect(socket, &QLocalSocket::connected, socket, [=] {
			ucred peer{};
			socklen_t size = sizeof peer;
			if (getsockopt(int(socket->socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 ||
				peer.uid != getuid())
				return finish(NotOwners);
			socket->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
		});
		QObject::connect(socket, &QLocalSocket::readyRead, socket, [=] {
			if (!socket->canReadLine()) {
				if (socket->bytesAvailable() > 1 << 20) finish(Failed);
				return;
			}
			const auto object = QJsonDocument::fromJson(socket->readLine()).object();
			const auto kind = object["kind"].toString();
			if (kind == "starting") finish(Starting);
			else finish(kind == "running" || kind == "answer" ? Ok : Failed, object);
		});
		timer->start(5000);
		// Through the directory just checked: always that one, and short enough for a socket's address (108 bytes).
		QObject::connect(socket, &QObject::destroyed, [held] {});
		socket->connectToServer(QString("/proc/self/fd/%1/server.sock").arg(opened));
	}

private:
	static void later(QObject *context, Answer answer, Status status)
	{
		QTimer::singleShot(0, context, [=] { answer(status, {}); });
	}
};

/// What the page's `webkit.messageHandlers.piHost.postMessage` reaches.
class Bridge : public QObject
{
	Q_OBJECT
public:
	using QObject::QObject;
	Q_INVOKABLE void post(const QString &json) { emit received(QJsonDocument::fromJson(json.toUtf8()).object()); }
signals:
	void received(const QJsonObject &message);
};

class Page : public QWebEnginePage
{
	Q_OBJECT
public:
	using QWebEnginePage::QWebEnginePage;
	QUrl origin;

	bool ours(const QUrl &url) const
	{
		return origin.isValid() && url.scheme() == origin.scheme() && url.host() == origin.host() &&
			url.port() == origin.port();
	}

protected:
	// Page errors may contain private URLs or application data. Keep them out of the desktop journal.
	void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString &, int, const QString &) override {}

	bool acceptNavigationRequest(const QUrl &url, NavigationType type, bool mainFrame) override
	{
		if (!mainFrame || ours(url) || url.scheme() == "about") return true;
		if (type == NavigationTypeLinkClicked) openOutside(url);
		return false;
	}

public:
	static void openOutside(const QUrl &url)
	{
		if (QStringList{"http", "https", "mailto"}.contains(url.scheme())) QDesktopServices::openUrl(url);
	}
};

#include "sign-in-group.h"

class Window : public QWidget
{
	Q_OBJECT
public:
	Window(PiChannel &channel, QWebEngineProfile *profile, const QUrl &start = {})
		: channel(channel), profile(profile)
	{
		route.learn(start);
		setAttribute(Qt::WA_DeleteOnClose);
		setWindowTitle("Pi Roam");
		resize(1280, 840);
		if (start.isEmpty()) restoreGeometry(QSettings().value("geometry").toByteArray());

		view = new QWebEngineView(this);
		page = new Page(profile, view);
		view->setPage(page);
		page->settings()->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, false);
		page->settings()->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, true);
		page->settings()->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, true);
		page->settings()->setAttribute(QWebEngineSettings::ErrorPageEnabled, false);
		page->setBackgroundColor(palette().color(QPalette::Window));

		message = new QLabel;
		message->setAlignment(Qt::AlignCenter);
		message->setWordWrap(true);
		message->setTextInteractionFlags(Qt::TextSelectableByMouse);
		retry = new QPushButton;
		connect(retry, &QPushButton::clicked, this, &Window::begin);
		showAnyway = new QPushButton("Show Anyway");
		connect(showAnyway, &QPushButton::clicked, this, [this] {
			life.showAnyway();
			follow();
		});
		coverPage = new QWidget;
		coverPage->setFocusPolicy(Qt::StrongFocus);
		auto *box = new QVBoxLayout(coverPage);
		box->addStretch();
		box->addWidget(message);
		box->addWidget(retry, 0, Qt::AlignHCenter);
		box->addWidget(showAnyway, 0, Qt::AlignHCenter);
		box->addStretch();

		// StackAll keeps the page rendering under the cover: it says `ready` only once it painted.
		stack = new QStackedLayout(this);
		stack->setStackingMode(QStackedLayout::StackAll);
		stack->addWidget(coverPage);
		stack->addWidget(view);
		coverPage->setAutoFillBackground(true);
		view->setEnabled(false);

		bar = new DesktopBar(this, view, channel.choice, [this] { goHome(); });
		bar->changed = [this] { tellValues(); };
		bar->leaveFullScreen = [this] { fullScreen(false); };
		bar->askPointer = [this](QPointF at) {
			pointer.reset();
			if (QRectF(0, 0, 100000, 100000).contains(at)) pointer = at; // The bridge's lengths.
			givePointer();
		};

		auto *bridge = new Bridge(this);
		auto *web = new QWebChannel(this);
		web->registerObject("piHost", bridge);
		page->setWebChannel(web);
		installScripts();
		connect(bridge, &Bridge::received, this, &Window::onMessage);

		connect(page, &QWebEnginePage::titleChanged, this, &Window::updateTitle);
		connect(page, &QWebEnginePage::navigationRequested, this, [this](QWebEngineNavigationRequest &request) {
			if (request.isMainFrame() && !allows(request.url())) request.reject();
		});
		connect(page, &QWebEnginePage::loadingChanged, this, &Window::onLoading);
		connect(page, &QWebEnginePage::newWindowRequested, this, [this](QWebEngineNewWindowRequest &request) {
			if (step != Step::Shown) return;
			const auto url = request.requestedUrl();
			if (page->ours(url)) (new Window(this->channel, this->profile, url))->open();
			else if (request.isUserInitiated()) Page::openOutside(url);
		});
		connect(page, &QWebEnginePage::fullScreenRequested, this, [this](QWebEngineFullScreenRequest request) {
			request.accept();
			fullScreen(request.toggleOn());
		});
		connect(page, &QWebEnginePage::windowCloseRequested, this, &QWidget::close);
		connect(page, &QWebEnginePage::renderProcessTerminated, this, &Window::onCrashed);
		connect(page, &QWebEnginePage::permissionRequested, this, &Window::onPermission);

		eightSeconds.setSingleShot(true);
		eightSeconds.setInterval(8000);
		connect(&eightSeconds, &QTimer::timeout, this, [this] {
			life.tooSlow();
			follow();
		});

		// Once for a held key: the repeats would find the page covered and sign in.
		shortcut(QKeySequence("Ctrl+R"), [this] { reload(); })->setAutoRepeat(false);
		shortcut(QKeySequence("F5"), [this] { reload(); })->setAutoRepeat(false);
		shortcut(QKeySequence("Ctrl+Shift+N"), [this] { (new Window(this->channel, this->profile))->open(); });
		shortcut(QKeySequence("Ctrl+W"), [this] { close(); });
		shortcut(QKeySequence("Ctrl+Q"), [] { QApplication::closeAllWindows(); });
		shortcut(QKeySequence("Alt+Left"), [this] { go(view->history()->backItem()); });
		shortcut(QKeySequence("Alt+Right"), [this] { go(view->history()->forwardItem()); });
		shortcut(QKeySequence("Alt+Home"), [this] { goHome(); })->setAutoRepeat(false);
		shortcut(QKeySequence("Ctrl+0"), [this] { zoom(1); });
		shortcut(QKeySequence("Ctrl+-"), [this] { zoom(view->zoomFactor() - 0.1); });
		shortcut(QKeySequence("Ctrl+="), [this] { zoom(view->zoomFactor() + 0.1); });
		shortcut(QKeySequence("Ctrl++"), [this] { zoom(view->zoomFactor() + 0.1); });
		shortcut(QKeySequence("F11"), [this] { fullScreen(!isFullScreen()); });
		view->setZoomFactor(QSettings().value("zoom", 1.0).toDouble());
	}

	/// The page and the widgets go after this window's members: what their end tells must not reach them.
	~Window() override
	{
		delete bar;
		page->disconnect(this);
	}

	void open()
	{
		show();
		begin();
	}

protected:
	void closeEvent(QCloseEvent *event) override
	{
		QSettings().setValue("geometry", saveGeometry());
		event->accept();
	}

private:
	using Step = Lifecycle::Step;
	static constexpr auto SigningIn = Step::SigningIn;

	PiChannel &channel;
	QWebEngineProfile *profile;
	Route route; // Where the page is or was last, for a sign-in or a crash to load again.
	QWebEngineView *view;
	Page *page;
	QWidget *coverPage;
	QLabel *message;
	QPushButton *retry, *showAnyway;
	QStackedLayout *stack;
	DesktopBar *bar;
	QTimer eightSeconds;
	QElapsedTimer waited;
	Lifecycle life;
	const Step &step = life.step(); // Changed through `life` only; `follow()` then shows it.
	QString words; // What the cover says while connecting, signing in or failed.
	bool startedServer = false;
	bool timed = false; // Whether the log has the time until the page was shown.
	enum { NoDocument, Asked, Started } signInDocument = NoDocument; // The sign-in document's load under way.
	int attempt = 0; // Answers of an earlier attempt are dropped.
	QJsonObject told; // The values the page was sent last.
	QString routed; // The document that told its route: it follows a `navigate`.
	std::optional<QPointF> pointer; // Where the pointer is in the page's top row, while it is there.
	bool pointerGiven = false; // Whether the page was last given a point.
	qint64 ask = 0; // The number of the pointer given last: only answers to it count.
	bool wasShown = false; // At the last `follow()`.
	bool wasMaximized = false; // Before full screen: some desktops forget it meanwhile.

	QShortcut *shortcut(const QKeySequence &keys, std::function<void()> action)
	{
		auto *made = new QShortcut(keys, this);
		connect(made, &QShortcut::activated, this, std::move(action));
		return made;
	}

	void zoom(double factor)
	{
		view->setZoomFactor(qBound(0.5, factor, 3.0));
		QSettings().setValue("zoom", view->zoomFactor());
	}

	/// Into full screen, or back to the window as it was: `showNormal()` would lose that it was maximized.
	void fullScreen(bool on)
	{
		if (on == isFullScreen()) return;
		auto state = windowState();
		if (on) wasMaximized = state & Qt::WindowMaximized;
		else if (std::exchange(wasMaximized, false)) state |= Qt::WindowMaximized;
		state.setFlag(Qt::WindowFullScreen, on);
		if (on) state &= ~Qt::WindowMinimized;
		setWindowState(state);
	}

	/// As a browser's: loads again what is shown or didn't show. Never signs in from the signed-out cover.
	void reload()
	{
		if (step == Step::Shown) view->reload();
		else if (step == Step::Loading || step == Step::Failed) begin();
	}

	/// Back or Forward, to the very next entry: the view's own skip a page that went on by itself, and Back would then
	/// end at the sign-in document, where the window lets nobody go.
	void go(const QWebEngineHistoryItem &item)
	{
		// The same entries as the bar's buttons (DesktopBar::leads).
		if (step == Step::Shown && item.isValid() && !item.url().path().startsWith("/_pi-roam/"))
			view->history()->goToItem(item);
	}

	/// The Pi's first page, without a reload where the page follows the app.
	void goHome()
	{
		if (step != Step::Shown) return;
		if (life.isAnswered() && routed == life.current())
			send(routed, {{"kind", "navigate"}, {"version", 1}, {"key", "/"}, {"entry", "push"}});
		else page->load(at("/"));
	}

	void installScripts()
	{
		QFile library(":/qtwebchannel/qwebchannel.js");
		if (!library.open(QIODevice::ReadOnly)) qFatal("Qt's qwebchannel.js is missing");
		const auto install = [this](const QString &name, const QString &source, quint32 world) {
			QWebEngineScript script;
			script.setName(name);
			script.setInjectionPoint(QWebEngineScript::DocumentCreation);
			script.setWorldId(world);
			script.setRunsOnSubFrames(false);
			script.setSourceCode(source);
			page->scripts().insert(script);
		};
		install("pi-host", bridgeScript(QString::fromUtf8(library.readAll())), QWebEngineScript::MainWorld);
		install("pi-cover", inertScript(), QWebEngineScript::ApplicationWorld);
	}

	/// Shows what `life` says now, after everything that may have changed it.
	void follow()
	{
		if (step != Step::Loading || life.isSlow()) eightSeconds.stop();
		else if (!eightSeconds.isActive()) eightSeconds.start();

		switch (step) {
		case Step::Connecting:
		case Step::SigningIn: cover(words); break;
		case Step::Loading:
			life.isSlow() ? cover("The page isn't responding.", "Reload") : cover("Loading Pi…");
			break;
		case Step::Shown: uncover(); break;
		case Step::SignedOut: cover("Signed out of Pi", "Sign In"); break;
		case Step::Failed: cover(words, "Try Again"); break;
		}
		updateTitle();

		const bool shown = step == Step::Shown;
		if (std::exchange(wasShown, shown) != shown) {
			// Where the pointer was before the cover came says nothing once it goes.
			if (!shown) pointer.reset();
			givePointer();
			bar->pointerControl(true);
		}
		bar->refresh(shown); // Last: the page or the cover was just raised.
	}

	/// Covers the page with `text`, and a button named `action` that signs in and loads the page again.
	void cover(const QString &text, const QString &action = {})
	{
		message->setText(text);
		retry->setText(action);
		retry->setVisible(!action.isEmpty());
		showAnyway->setVisible(life.offersShowAnyway());
		if (view->isEnabled()) {
			view->setEnabled(false); // Keeps the keyboard out; it goes on painting.
			setInert(true);
			coverPage->setFocus();
		}
		stack->setCurrentWidget(coverPage);
		coverPage->raise();
		// Where the keyboard was in the page, it goes to what the person can do.
		if (coverPage->hasFocus() && !action.isEmpty()) retry->setFocus();
	}

	void uncover()
	{
		if (view->isEnabled()) return;
		if (!std::exchange(timed, true))
			qDebug("Page shown after %lld ms", static_cast<long long>(waited.elapsed()));
		view->setEnabled(true);
		setInert(false);
		message->clear(); // Still there under the page, for a screen reader.
		stack->setCurrentWidget(view);
		view->raise();
		view->setFocus();
	}

	/// A new document starts inert. If this reaches one instead of the page it was for, its start covers it again.
	void setInert(bool inert)
	{
		page->runJavaScript(QString("if (location.origin === %1) globalThis.piCover?.(%2);")
			.arg(quoted(page->origin.toString()), inert ? "true" : "false"), QWebEngineScript::ApplicationWorld);
	}

	void updateTitle()
	{
		const auto title = page->title();
		const bool titled = step == Step::Shown && !title.isEmpty() && !title.startsWith("127.0.0.1");
		setWindowTitle(titled ? title : "Pi Roam");
	}

	/// Says how connecting goes.
	void say(const QString &text)
	{
		words = text;
		follow();
	}

	/// Gives up what is under way: the person decides how to go on.
	void fail(const QString &text)
	{
		attempt++;
		life.fail();
		say(text);
	}

	/// The Pi can't be reached, or a sign-in failed without a refusal: connects again, once until a page is shown or the
	/// person acts; then fails with `text`.
	void recover(const QString &text)
	{
		if (!life.recover()) return fail(text);
		connectAfter(1000);
	}

	/// The person's Try Again, Reload or Sign In, or a new window.
	void begin()
	{
		life.personActed();
		connectAfter(0);
	}

	void connectAfter(int delay)
	{
		learnRoute();
		attempt++;
		life.connecting();
		signInDocument = NoDocument;
		startedServer = timed = false;
		waited.start();
		say("Connecting to Pi…");
		QTimer::singleShot(delay, this, [this, mine = attempt] { if (mine == attempt) connectToPi(); });
	}

	void learnRoute()
	{
		if (page->ours(page->url())) route.learn(page->url());
	}

	void connectToPi()
	{
		channel.ask(this, {{"kind", "status"}}, [this, mine = attempt](auto status, const QJsonObject &answer) {
			if (mine != attempt) return;
			const int port = answer["port"].toInt();
			if (status == PiChannel::Ok && port > 0 && port < 65536) {
				page->origin = QUrl(QString("http://127.0.0.1:%1").arg(port));
				return openSignIn();
			}
			if (status == PiChannel::NotOwners)
				return fail("Pi's data directory isn't private to your user, so the app won't trust it.");
			if (status == PiChannel::NoPi && !startedServer && !startServer()) return;
			if (waited.elapsed() > 90000) return fail("Pi isn't answering. `pi-roam status` may say why.");
			QTimer::singleShot(500, this, [this, mine] { if (mine == attempt) connectToPi(); });
		});
	}

	bool startServer()
	{
		startedServer = true;
		const auto program = PiSwitcher::command();
		if (program.isEmpty()) {
			fail("The pi-roam command isn't installed.");
			return false;
		}
		say("Starting Pi…");
		QProcess process;
		process.setProgram(program);
		process.setArguments(channel.choice.arguments + QStringList{"start"});
		process.setWorkingDirectory(QDir::homePath());
		// Its output holds an owner link: never logged.
		process.setStandardOutputFile(QProcess::nullDevice());
		process.setStandardErrorFile(QProcess::nullDevice());
		if (process.startDetached()) return true;
		fail("Couldn't start " + program + ".");
		return false;
	}

	QUrl at(const QString &path) const
	{
		QUrl url = page->origin;
		url.setPath(path);
		return url;
	}

	bool isSignIn(const QUrl &url) const
	{
		return page->ours(url) && url.path(QUrl::FullyEncoded) == kSignedInPath;
	}

	/// Signing in, the page may go nowhere but to the sign-in document; else never there (Back would find it): it has
	/// no bridge to say `ready`.
	bool allows(const QUrl &url) const
	{
		if (step == Step::Connecting) return false;
		return step == SigningIn ? signInDocument != NoDocument && isSignIn(url) : !isSignIn(url);
	}

	void openSignIn()
	{
		life.signingIn();
		signInDocument = Asked;
		page->load(at(kSignedInPath));
		// Also the time the web engine takes to start.
		QTimer::singleShot(10000, this, [this, mine = attempt] {
			if (mine == attempt && signInDocument != NoDocument) recover("Pi isn't reachable.");
		});
	}

	/// A main-frame load started or ended; moves within a document aren't loads.
	void onLoading(const QWebEngineLoadingInfo &info)
	{
		const bool started = info.status() == QWebEngineLoadingInfo::LoadStartedStatus;
		if (step == SigningIn) {
			// The page's own load the sign-in document replaced ends first: not this one's end.
			if (started && signInDocument == Asked && isSignIn(info.url())) signInDocument = Started;
			if (started || signInDocument != Started) return;
			signInDocument = NoDocument;
			// Without a sign-in it answers 401, a document all the same.
			const bool answered = info.status() == QWebEngineLoadingInfo::LoadSucceededStatus ||
				info.errorDomain() == QWebEngineLoadingInfo::HttpStatusCodeDomain;
			answered && isSignIn(page->url()) ? checkSignIn() : recover("Pi isn't reachable.");
		} else if (started) {
			life.navigationStarted();
		} else {
			const bool failed = info.status() == QWebEngineLoadingInfo::LoadFailedStatus;
			if (life.navigationEnded(failed && isUnreachable(info))) recover("Pi isn't reachable.");
			else follow();
		}
	}

	/// Whether a load failed as if the Pi were gone, not over what it answered (a redirect loop, say).
	static bool isUnreachable(const QWebEngineLoadingInfo &info)
	{
		// Chromium's net errors: timed out, socket not connected, network changed, and an answer that is empty or cut off.
		static const QList<int> cut{-7, -15, -21, -324, -354, -355};
		return info.errorDomain() == QWebEngineLoadingInfo::ConnectionErrorDomain || cut.contains(info.errorCode());
	}

	/// The page's process ended: the page is loaded again, once until it is shown, without a new sign-in.
	void onCrashed()
	{
		life.documentLost();
		if (step == SigningIn) return recover("The page stopped working."); // Its script answers no more.
		if (step != Step::Loading && step != Step::Shown) return follow();
		if (!life.recover()) return fail("The page stopped working.");
		learnRoute();
		attempt++;
		life.load();
		follow();
		// Not within the signal: Qt is still taking the process down.
		QTimer::singleShot(0, this, [this, mine = attempt] { if (mine == attempt) loadPage(); });
	}

	/// Runs the async `body` in the Pi's sign-in document, apart from the page's own scripts, and gives its answer.
	void run(const QString &body, std::function<void(QString)> answer)
	{
		const QString guard = QString("if (location.origin !== %1 || location.pathname !== %2) return 'failed';")
			.arg(quoted(page->origin.toString()), quoted(kSignedInPath));
		page->runJavaScript("globalThis.piAnswer = undefined; (async () => {" + guard + body +
			"})().catch(() => 'failed').then((answer) => { globalThis.piAnswer = answer; }); 0",
			QWebEngineScript::ApplicationWorld);
		poll(answer, attempt, 0);
	}

	void poll(std::function<void(QString)> answer, int mine, int tries)
	{
		page->runJavaScript("globalThis.piAnswer", QWebEngineScript::ApplicationWorld,
			[=, this, self = QPointer<Window>(this)](const QVariant &value) {
				if (!self || mine != attempt) return;
				if (value.typeId() == QMetaType::QString) return answer(value.toString());
				if (tries > 200) return answer("failed");
				QTimer::singleShot(30, this, [=, this] { if (mine == attempt) poll(answer, mine, tries + 1); });
			});
	}

	/// Signs the page's document in, in turn with the Pi's other windows (sign-in-group.h).
	void checkSignIn()
	{
		SignInGroup::of(profile, channel)->takeTurn({
			.window = this,
			.origin = page->origin,
			.counts = [this, mine = attempt] { return mine == attempt && step == SigningIn; },
			.patient = [this] { return waited.elapsed() < 90000; },
			.run = [this](const QString &body, std::function<void(QString)> answer) { run(body, std::move(answer)); },
			.done = [this](SignInGroup::Outcome outcome) { redeemed(outcome); },
		});
	}

	void redeemed(SignInGroup::Outcome outcome)
	{
		using Outcome = SignInGroup::Outcome;
		switch (outcome) {
		case Outcome::Kept: return loadPage();
		case Outcome::Unchecked: return recover("Couldn't check the sign-in with Pi.");
		case Outcome::NoLink: return recover("Pi gave no sign-in link.");
		case Outcome::Refused: return fail("Pi refused the sign-in link: another one was asked for meanwhile.");
		case Outcome::Failed: return recover("Couldn't sign in to Pi.");
		}
	}

	/// Loads the page where it was last, covered until it says `ready`.
	void loadPage()
	{
		life.load();
		follow();
		page->load(route.on(page->origin));
	}

	/// Sends `detail` to `document` only: if another is there by now, it says its own `hello`.
	void send(const QString &document, const QJsonObject &detail)
	{
		page->runJavaScript(QString("if (location.origin === %1 && webkit.messageHandlers.piHost.document === %2) "
			"dispatchEvent(new CustomEvent('pi-host', { detail: %3 }));")
			.arg(quoted(page->origin.toString()), quoted(document),
				QString::fromUtf8(QJsonDocument(detail).toJson(QJsonDocument::Compact))),
			QWebEngineScript::MainWorld);
	}

	/// Tells the page the values if they changed; before the app's `hello` it takes none, and that brings them.
	void tellValues()
	{
		const auto values = bar->values();
		if (values == told) return;
		const auto number = life.valuesChanged();
		if (!number) return;
		told = values;
		send(life.current(), {{"kind", "values"}, {"version", 1}, {"sequence", number}, {"values", values}});
	}

	/// Asks the page what is at `pointer`, or tells it that the pointer left; covered, the page has none.
	/// An answer on its way counts no more, even where nothing is sent.
	void givePointer()
	{
		ask++;
		const bool give = pointer && step == Step::Shown && bar->integrated();
		if (!std::exchange(pointerGiven, give && life.reachesPage()) && !give) return;
		if (!life.reachesPage()) return;
		send(life.current(), {{"kind", "pointer"}, {"version", 1}, {"ask", ask},
			{"at", give ? QJsonValue(QJsonObject{{"x", pointer->x()}, {"y", pointer->y()}}) : QJsonValue()}});
	}

	/// The page may answer one pointer several times, as what is under it changes.
	void onPointer(const QString &document, const QJsonObject &message)
	{
		const auto control = message["control"];
		if (!pointerGiven || message["ask"].toInteger() != ask || !life.counts(document, message["sequence"].toInteger()))
			return;
		if (control.isNull() || control.isObject()) bar->pointerControl(control.isObject());
	}

	/// What the bridge's script posts (page_scripts.h): a document's start, or a message of its page.
	void onMessage(const QJsonObject &posted)
	{
		const auto document = posted["document"].toString();
		if (posted["started"].toBool()) {
			life.documentStarted(page->ours(page->url()) && !isSignIn(page->url()) ? document : QString());
			return follow();
		}
		if (!page->ours(page->url()) || !life.listensTo(document)) return;

		const auto message = posted["message"].toObject();
		const auto kind = message["kind"].toString();
		if (message["version"].toInteger() != 1) {
			// Another version's bridge can't say `ready` to this one; its other messages mean nothing here.
			if (kind == "hello" && message["version"].isDouble()) life.hidden(document);
			return follow();
		}
		if (kind == "hello") {
			applyAppearance(message["appearance"].toString());
			QJsonArray capabilities{"signIn", "route"};
			if (bar->integrated()) capabilities << "pointer";
			told = bar->values();
			send(document, {{"kind", "hello"}, {"version", 1}, {"sequence", life.hello(document)},
				{"values", told}, {"capabilities", capabilities}});
		} else if (kind == "ready") {
			life.ready(document, message["sequence"].toInteger());
		} else if (kind == "appearance") {
			applyAppearance(message["preference"].toString());
		} else if (kind == "route") {
			routed = document;
		} else if (kind == "pointer") {
			return onPointer(document, message);
		} else if (kind == "bye") {
			life.hidden(document);
		} else if (kind == "signedOut") {
			life.signedOut(document, message["sequence"].toInteger());
		}
		follow();
	}

	/// The title bar and dialogs follow the theme chosen in Pi.
	static void applyAppearance(const QString &preference)
	{
		QGuiApplication::styleHints()->setColorScheme(preference == "dark" ? Qt::ColorScheme::Dark
			: preference == "light" ? Qt::ColorScheme::Light : Qt::ColorScheme::Unknown);
	}

	void onPermission(QWebEnginePermission permission)
	{
		using Type = QWebEnginePermission::PermissionType;
		if (!page->ours(permission.origin())) return permission.deny();
		QString wants;
		switch (permission.permissionType()) {
		case Type::Notifications: return permission.grant();
		case Type::ClipboardReadWrite: wants = "read and write the clipboard"; break;
		case Type::MediaAudioCapture: wants = "use the microphone"; break;
		case Type::MediaVideoCapture: wants = "use the camera"; break;
		case Type::MediaAudioVideoCapture: wants = "use the camera and microphone"; break;
		default: return permission.deny();
		}
		const auto answer = QMessageBox::question(this, "Pi Roam", "Allow Pi to " + wants + "?",
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
		if (!permission.isValid()) return;
		answer == QMessageBox::Yes ? permission.grant() : permission.deny();
	}
};

static void onDownload(QWebEngineDownloadRequest *download)
{
	const auto path = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
	const QFileInfo wanted(QFileInfo(download->downloadFileName()).fileName());
	QString name = wanted.fileName();
	if (path.isEmpty() || name.isEmpty() || name.startsWith('.') || QApplication::activeModalWidget()) return;
	// A download can come from a frame, not necessarily from Pi or a click. No automatic writes.
	QPointer<QWebEngineDownloadRequest> pending(download);
	QMessageBox confirm(QMessageBox::Question, "Pi Roam", "Save this file to Downloads?",
		QMessageBox::Save | QMessageBox::Cancel);
	confirm.setTextFormat(Qt::PlainText);
	confirm.setInformativeText(name);
	confirm.setDefaultButton(QMessageBox::Cancel);
	if (confirm.exec() != QMessageBox::Save || !pending) return;
	const QDir folder(path);
	if (!folder.mkpath(".")) return;
	for (int n = 1; folder.exists(name); n++) {
		name = wanted.completeBaseName() + QString(" (%1)").arg(n);
		if (!wanted.suffix().isEmpty()) name += "." + wanted.suffix();
	}
	download->setDownloadDirectory(folder.path());
	download->setDownloadFileName(name);
	QObject::connect(download, &QWebEngineDownloadRequest::isFinishedChanged, download, [download] {
		if (!download->isFinished()) return;
		const bool saved = download->state() == QWebEngineDownloadRequest::DownloadCompleted;
		notify(saved ? "Download finished" : "Download failed", download->downloadFileName());
	});
	download->accept();
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	app.setApplicationName("pi-roam-app");
	app.setApplicationDisplayName("Pi Roam");
	app.setApplicationVersion("0.1.0");
	app.setDesktopFileName("pi-roam-app");
	app.setWindowIcon(QIcon::fromTheme("pi-roam-app"));

	QCommandLineParser options;
	options.setApplicationDescription("Pi Roam in a native window (unofficial Linux app)");
	options.addHelpOption();
	options.addVersionOption();
	options.addOption({"pi", "The Pi of that name; without it the Pi named \"default\".", "name"});
	options.addOption({"dir", "The Pi kept in any one directory.", "path"});
	options.process(app);
	// On standard error whatever Qt's own messages go to (the journal, without a terminal).
	const auto refuse = [](const QString &why, int code) {
		fputs(qPrintable("pi-roam-app: " + why + "\n"), stderr);
		return code;
	};
	const auto choice = PiChoice::of(app.arguments(), options.values("pi"), options.values("dir"));
	if (!choice.refusal.isEmpty()) return refuse(choice.refusal, 2);
	if (!options.positionalArguments().isEmpty())
		return refuse("It takes no commands: name a Pi with --pi <name> or --dir <path>.", 2);

	// One process per Pi (the profile's storage allows one): a second start raises the first's window.
	const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
	if (runtime.isEmpty()) return refuse("No runtime directory: XDG_RUNTIME_DIR must be private to your user.", 1);
	// Half the key keeps the path short enough for a socket's address.
	const auto socketPath = runtime + "/pi-roam-app-" + choice.key().first(32) + ".sock";
	QLockFile lock(socketPath + ".lock");
	lock.setStaleLockTime(0);
	if (!lock.tryLock(100)) {
		if (lock.error() != QLockFile::LockFailedError) return refuse("Can't write in " + runtime + ".", 1);
		QLocalSocket first;
		// The first may have the lock and not listen yet.
		for (int tries = 0; tries < 20 && first.state() != QLocalSocket::ConnectedState; tries++) {
			if (tries > 0) QThread::msleep(100);
			first.connectToServer(socketPath);
			first.waitForConnected(100);
		}
		if (first.state() != QLocalSocket::ConnectedState)
			return refuse("It already runs for this Pi, but doesn't answer.", 1);
		first.write(qgetenv("XDG_ACTIVATION_TOKEN") + '\n');
		first.waitForBytesWritten(1000);
		return 0;
	}
	QLocalServer::removeServer(socketPath);
	QLocalServer server;
	server.setSocketOptions(QLocalServer::UserAccessOption);
	if (!server.listen(socketPath))
		return refuse("Can't listen on " + socketPath + ": " + server.errorString() + ".", 1);

	PiChannel channel(choice);
	auto *profile = new QWebEngineProfile("pi-" + choice.key(), &app);
	profile->setPersistentPermissionsPolicy(QWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime);
	QObject::connect(profile, &QWebEngineProfile::downloadRequested, &app, &onDownload);
	profile->setNotificationPresenter([](std::unique_ptr<QWebEngineNotification> notification) {
		notification->show();
		notify(notification->title(), notification->message());
	});

	QPointer<Window> window = new Window(channel, profile);
	QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
		auto *socket = server.nextPendingConnection();
		QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
		QObject::connect(socket, &QLocalSocket::readyRead, &app, [&, socket] {
			if (!socket->canReadLine()) return;
			const auto token = socket->readLine().trimmed();
			if (!token.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", token);
			QWidget *target = window;
			if (!target && !QApplication::topLevelWidgets().isEmpty()) {
				for (auto *widget : QApplication::topLevelWidgets())
					if (qobject_cast<Window *>(widget)) target = widget;
			}
			if (!target) return;
			target->setWindowState(target->windowState() & ~Qt::WindowMinimized);
			target->show();
			target->raise();
			target->activateWindow();
		});
	});
	window->open();
	const int code = app.exec();
	// The pages must go before their profile.
	for (auto *widget : QApplication::topLevelWidgets())
		if (qobject_cast<Window *>(widget)) delete widget;
	QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
	return code;
}

#include "main.moc"
