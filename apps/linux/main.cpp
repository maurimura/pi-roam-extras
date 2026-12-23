// Pi Roam for Linux (unofficial): a native Qt window showing the page of the Pi on this computer.
//
// It follows the macOS and Windows apps of https://github.com/earendil-works/pi (MIT, see LICENSE-pi):
//  - PiChannel asks the server over <data directory>/server.sock for its port and for one-time owner links.
//  - Window signs the page in with such a link (kept in the page's localStorage, as in a browser), then shows it.
//  - Bridge is the host's side of apps/roam/plugins/host-bridge/spec: hello/ready/appearance/signedOut.
// The window keeps the desktop's own title bar, so the bridge reports no covered areas.

#include <QtWebEngineWidgets>
#include <QWebChannel>
#include <QWebEngineNotification>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QLocalServer>
#include <QLocalSocket>
#include <functional>
#include <memory>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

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

	explicit PiChannel(QString name) : name(std::move(name)) {}

	const QString name;

	QString directory() const
	{
		return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/pi/pis/" + name;
	}

	void ask(QObject *context, const QJsonObject &request, Answer answer) const
	{
		// The answer decides which origin the window trusts: the directory and the peer must be this user's.
		struct stat info {};
		if (stat(QFile::encodeName(directory()).constData(), &info) != 0) return later(context, answer, NoPi);
		if (info.st_uid != getuid() || (info.st_mode & 077)) return later(context, answer, NotOwners);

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
		socket->connectToServer(directory() + "/server.sock");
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

class Window : public QWidget
{
	Q_OBJECT
public:
	Window(PiChannel &channel, QWebEngineProfile *profile, const QUrl &start = {})
		: channel(channel), profile(profile), route(start)
	{
		setAttribute(Qt::WA_DeleteOnClose);
		setWindowTitle("Pi Roam");
		resize(1280, 840);
		if (start.isEmpty()) restoreGeometry(QSettings().value("geometry").toByteArray());

		view = new QWebEngineView(this);
		page = new Page(profile, view);
		view->setPage(page);
		page->settings()->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, true);
		page->settings()->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, true);
		page->settings()->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, true);
		page->settings()->setAttribute(QWebEngineSettings::ErrorPageEnabled, false);
		page->setBackgroundColor(palette().color(QPalette::Window));

		message = new QLabel;
		message->setAlignment(Qt::AlignCenter);
		message->setWordWrap(true);
		message->setTextInteractionFlags(Qt::TextSelectableByMouse);
		retry = new QPushButton("Try Again");
		connect(retry, &QPushButton::clicked, this, &Window::begin);
		cover = new QWidget;
		auto *box = new QVBoxLayout(cover);
		box->addStretch();
		box->addWidget(message);
		box->addWidget(retry, 0, Qt::AlignHCenter);
		box->addStretch();

		// StackAll keeps the page rendering under the cover: it says `ready` only once it painted.
		stack = new QStackedLayout(this);
		stack->setStackingMode(QStackedLayout::StackAll);
		stack->addWidget(cover);
		stack->addWidget(view);
		cover->setAutoFillBackground(true);

		auto *bridge = new Bridge(this);
		auto *web = new QWebChannel(this);
		web->registerObject("piHost", bridge);
		page->setWebChannel(web);
		installHandler();
		connect(bridge, &Bridge::received, this, &Window::onMessage);

		connect(page, &QWebEnginePage::titleChanged, this, [this](const QString &title) {
			const bool titled = shown && !title.isEmpty() && !title.startsWith("127.0.0.1");
			setWindowTitle(titled ? title : "Pi Roam");
		});
		connect(page, &QWebEnginePage::loadFinished, this, &Window::onLoaded);
		connect(page, &QWebEnginePage::urlChanged, this, [this](const QUrl &url) {
			if (shown && page->ours(url) && !url.path().startsWith("/_")) route = url;
		});
		connect(page, &QWebEnginePage::newWindowRequested, this, [this](QWebEngineNewWindowRequest &request) {
			const auto url = request.requestedUrl();
			if (page->ours(url)) (new Window(this->channel, this->profile, url))->open();
			else if (request.isUserInitiated()) Page::openOutside(url);
		});
		connect(page, &QWebEnginePage::fullScreenRequested, this, [this](QWebEngineFullScreenRequest request) {
			request.accept();
			request.toggleOn() ? showFullScreen() : showNormal();
		});
		connect(page, &QWebEnginePage::windowCloseRequested, this, &QWidget::close);
		connect(page, &QWebEnginePage::renderProcessTerminated, this, [this] {
			if (recovered.isValid() && recovered.elapsed() < 30000) return fail("The page stopped working.");
			recovered.start();
			QTimer::singleShot(0, this, &Window::begin);
		});
		connect(page, &QWebEnginePage::permissionRequested, this, &Window::onPermission);

		eightSeconds.setSingleShot(true);
		connect(&eightSeconds, &QTimer::timeout, this, &Window::uncover);

		shortcut(QKeySequence("Ctrl+R"), [this] { reload(); });
		shortcut(QKeySequence("F5"), [this] { reload(); });
		shortcut(QKeySequence("Ctrl+Shift+N"), [this] { (new Window(this->channel, this->profile))->open(); });
		shortcut(QKeySequence("Ctrl+W"), [this] { close(); });
		shortcut(QKeySequence("Ctrl+Q"), [] { QApplication::closeAllWindows(); });
		shortcut(QKeySequence("Alt+Left"), [this] { view->back(); });
		shortcut(QKeySequence("Alt+Right"), [this] { view->forward(); });
		shortcut(QKeySequence("Ctrl+0"), [this] { zoom(1); });
		shortcut(QKeySequence("Ctrl+-"), [this] { zoom(view->zoomFactor() - 0.1); });
		shortcut(QKeySequence("Ctrl+="), [this] { zoom(view->zoomFactor() + 0.1); });
		shortcut(QKeySequence("Ctrl++"), [this] { zoom(view->zoomFactor() + 0.1); });
		shortcut(QKeySequence("F11"), [this] { isFullScreen() ? showNormal() : showFullScreen(); });
		view->setZoomFactor(QSettings().value("zoom", 1.0).toDouble());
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
	enum Step { Idle, SigningIn, Loading };

	PiChannel &channel;
	QWebEngineProfile *profile;
	QUrl route;
	QWebEngineView *view;
	Page *page;
	QWidget *cover;
	QLabel *message;
	QPushButton *retry;
	QStackedLayout *stack;
	QTimer eightSeconds;
	QElapsedTimer waited, recovered, signedOutAt;
	Step step = Idle;
	bool shown = false, startedServer = false;
	qint64 sequence = 0;
	int attempt = 0; // Answers of an earlier attempt are dropped.

	void shortcut(const QKeySequence &keys, std::function<void()> action)
	{
		connect(new QShortcut(keys, this), &QShortcut::activated, this, std::move(action));
	}

	void zoom(double factor)
	{
		view->setZoomFactor(qBound(0.5, factor, 3.0));
		QSettings().setValue("zoom", view->zoomFactor());
	}

	void reload() { shown ? view->reload() : begin(); }

	/// Gives the page the WebKit message handler the macOS app has, over Qt's web channel.
	void installHandler()
	{
		QFile library(":/qtwebchannel/qwebchannel.js");
		if (!library.open(QIODevice::ReadOnly)) qFatal("Qt's qwebchannel.js is missing");
		QWebEngineScript script;
		script.setName("pi-host");
		script.setInjectionPoint(QWebEngineScript::DocumentCreation);
		script.setWorldId(QWebEngineScript::MainWorld);
		script.setRunsOnSubFrames(false);
		script.setSourceCode("(() => {" + QString::fromUtf8(library.readAll()) + R"js(
			let host;
			const waiting = [];
			const handler = { postMessage(message) {
				const text = JSON.stringify(message);
				if (host) host.post(text); else waiting.push(text);
			} };
			Object.defineProperty(window, "webkit", { value: { messageHandlers: { piHost: handler } } });
			new QWebChannel(qt.webChannelTransport, (channel) => {
				host = channel.objects.piHost;
				for (const text of waiting.splice(0)) host.post(text);
			});
		})();)js");
		page->scripts().insert(script);
	}

	void say(const QString &text, bool canRetry = false)
	{
		shown = false;
		message->setText(text);
		retry->setVisible(canRetry);
		stack->setCurrentWidget(cover);
		cover->raise();
	}

	void fail(const QString &text)
	{
		attempt++;
		step = Idle;
		eightSeconds.stop();
		say(text, true);
	}

	void uncover()
	{
		if (step != Loading) return;
		step = Idle;
		eightSeconds.stop();
		shown = true;
		qDebug("Page shown after %lld ms", static_cast<long long>(waited.elapsed()));
		stack->setCurrentWidget(view);
		view->raise();
		view->setFocus();
		const auto title = page->title();
		if (!title.isEmpty()) setWindowTitle(title);
	}

	void begin()
	{
		attempt++;
		step = Idle;
		startedServer = false;
		waited.start();
		say("Connecting to Pi…");
		connectToPi();
	}

	void connectToPi()
	{
		channel.ask(this, {{"kind", "status"}}, [this, mine = attempt](auto status, const QJsonObject &answer) {
			if (mine != attempt) return;
			const int port = answer["port"].toInt();
			if (status == PiChannel::Ok && port > 0 && port < 65536) {
				page->origin = QUrl(QString("http://127.0.0.1:%1").arg(port));
				step = SigningIn;
				page->load(at(kSignedInPath));
				return;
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
		const auto home = QDir::homePath();
		auto program = QStandardPaths::findExecutable("pi-roam");
		if (program.isEmpty())
			program = QStandardPaths::findExecutable("pi-roam",
				{home + "/.local/bin", home + "/.local/share/pi/install/current/bin"});
		if (program.isEmpty()) {
			fail("The pi-roam command isn't installed.");
			return false;
		}
		say("Starting Pi…");
		QProcess process;
		process.setProgram(program);
		if (channel.name != "default") process.setArguments({"--pi", channel.name});
		process.setWorkingDirectory(home);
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

	void onLoaded(bool ok)
	{
		// The sign-in document answers 401 without a sign-in: the script checks where it runs, `ok` says nothing.
		if (step == SigningIn) {
			if (page->url().path() == kSignedInPath) checkSignIn();
			else fail("Couldn't open Pi's sign-in page.");
		} else if (step == Loading && !ok) {
			fail("Pi's page didn't load.");
		}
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

	void checkSignIn()
	{
		run(R"js(
			const token = localStorage.getItem("pi.sign-in");
			if (token === null) return "none";
			const response = await fetch("/_pi-roam/signed-in", { headers: { authorization: "Bearer " + token },
				cache: "no-store", redirect: "error", signal: AbortSignal.timeout(5000) });
			if (response.status === 401) {
				if (localStorage.getItem("pi.sign-in") === token) localStorage.removeItem("pi.sign-in");
				return "refused";
			}
			return response.status === 200 ? "valid" : "failed";)js",
			[this](const QString &answer) {
				if (answer == "valid") loadPage();
				else if (answer == "failed") fail("Couldn't check the sign-in with Pi.");
				else redeem();
			});
	}

	void redeem()
	{
		channel.ask(this, {{"kind", "command"}, {"name", "owner-link"}},
			[this, mine = attempt](auto status, const QJsonObject &answer) {
				if (mine != attempt) return;
				if (status == PiChannel::Starting && waited.elapsed() < 90000) {
					QTimer::singleShot(500, this, [this, mine] { if (mine == attempt) redeem(); });
					return;
				}
				const QUrl link(answer["value"].toString());
				const auto token = link.fragment(QUrl::FullyEncoded);
				const QStringList paths{"/_pi-roam/sign-in/owner/", "/_p4/sign-in/owner/"};
				if (status != PiChannel::Ok || !page->ours(link) || !paths.contains(link.path()) || token.isEmpty())
					return fail("Pi gave no sign-in link.");
				run(QString(R"js(
					const response = await fetch(%1, { method: "POST", headers: { "content-type": "application/json" },
						body: JSON.stringify({ token: %2 }), cache: "no-store", redirect: "error",
						signal: AbortSignal.timeout(5000) });
					if (response.status !== 200) return "failed";
					const answer = await response.json();
					if (typeof answer?.token !== "string" || answer.token === "") return "failed";
					localStorage.setItem("pi.sign-in", answer.token);
					return "kept";)js").arg(quoted(link.path()), quoted(token)),
					[this](const QString &answer) {
						if (answer == "kept") loadPage();
						else fail("Couldn't sign in to Pi.");
					});
			});
	}

	void loadPage()
	{
		step = Loading;
		eightSeconds.start(8000); // A page that never says `ready` is shown as it is.
		QUrl target = at("/");
		if (!route.isEmpty()) {
			target.setPath(route.path());
			target.setQuery(route.query(QUrl::FullyEncoded));
		}
		page->load(target);
	}

	void send(const QJsonObject &detail)
	{
		page->runJavaScript(QString("if (location.origin === %1) dispatchEvent(new CustomEvent('pi-host', { detail: %2 }));")
			.arg(quoted(page->origin.toString()),
				QString::fromUtf8(QJsonDocument(detail).toJson(QJsonDocument::Compact))),
			QWebEngineScript::MainWorld);
	}

	void onMessage(const QJsonObject &message)
	{
		if (message["version"].toInt() != 1 || !page->ours(page->url())) return;
		const auto kind = message["kind"].toString();
		if (kind == "hello") {
			applyAppearance(message["appearance"].toString());
			send({{"kind", "hello"}, {"version", 1}, {"sequence", ++sequence},
				{"values", QJsonObject{
					{"insets", QJsonObject{{"top", 0}, {"right", 0}, {"bottom", 0}, {"left", 0}}},
					// The page's whole top row is its own: full width at any size (the inset), the height it has in Radius.
					{"titlebarArea", QJsonObject{{"x", 0}, {"y", 0}, {"width", view->width()}, {"height", 44}}},
					{"titlebarAreaInsetRight", 0},
					{"regions", QJsonArray{}}}},
				{"capabilities", QJsonArray{"signIn"}}});
		} else if (kind == "ready") {
			if (message["sequence"].toInteger() >= sequence) uncover();
		} else if (kind == "appearance") {
			applyAppearance(message["preference"].toString());
		} else if (kind == "signedOut") {
			if (signedOutAt.isValid() && signedOutAt.elapsed() < 30000) return fail("Pi signed this window out.");
			signedOutAt.start();
			begin();
		}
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
		case Type::Notifications:
		case Type::ClipboardReadWrite: return permission.grant();
		case Type::MediaAudioCapture: wants = "use the microphone"; break;
		case Type::MediaVideoCapture: wants = "use the camera"; break;
		case Type::MediaAudioVideoCapture: wants = "use the camera and microphone"; break;
		default: return permission.deny();
		}
		const auto answer = QMessageBox::question(this, "Pi Roam", "Allow Pi to " + wants + "?");
		answer == QMessageBox::Yes ? permission.grant() : permission.deny();
	}
};

static void onDownload(QWebEngineDownloadRequest *download)
{
	const QDir folder(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
	folder.mkpath(".");
	const QFileInfo wanted(QFileInfo(download->downloadFileName()).fileName());
	QString name = wanted.fileName();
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
	options.addOption({"pi", "The Pi to show, as pi-roam names it.", "name", "default"});
	options.process(app);
	const auto name = options.value("pi");
	if (!QRegularExpression("^[A-Za-z0-9][A-Za-z0-9._-]*$").match(name).hasMatch()) {
		qCritical("Not a Pi's name.");
		return 2;
	}

	// One process per Pi (the profile's storage allows one): a second start raises the first's window.
	const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
	const auto socketPath = runtime + "/pi-roam-app-" + name + ".sock";
	QLockFile lock(socketPath + ".lock");
	lock.setStaleLockTime(0);
	if (!lock.tryLock(100)) {
		QLocalSocket first;
		first.connectToServer(socketPath);
		if (!first.waitForConnected(2000)) return 1;
		first.write(qgetenv("XDG_ACTIVATION_TOKEN") + '\n');
		first.waitForBytesWritten(1000);
		return 0;
	}
	QLocalServer::removeServer(socketPath);
	QLocalServer server;
	server.setSocketOptions(QLocalServer::UserAccessOption);
	server.listen(socketPath);

	PiChannel channel(name);
	auto *profile = new QWebEngineProfile("pi-" + name, &app);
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
