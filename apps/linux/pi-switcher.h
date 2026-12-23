// The menu of the Pis of this computer, after the macOS app's switcher (ThisMacSource.swift, PiSwitcher.swift): asked of
// `pi-roam list --json` each time it opens, so Pi Roam alone says what a Pi is. Its answer is checked as any input:
// version 1 only, a state unknown here shows as unknown, and a Pi this app would refuse or find elsewhere is left out.
//
// Listing starts no Pi. Picking one starts this same program for it, which raises the window of the process that Pi may
// have already: one process and one profile per Pi, as from a terminal.

#pragma once

#include <QtWidgets>
#include <functional>
#include <utility>
#include "pi-choice.h"

class PiSwitcher : public QObject
{
public:
	PiSwitcher(QWidget *window, const PiChoice &choice) : QObject(window), window(window), choice(choice)
	{
		// It asks each Pi's sockets, a few seconds each when one doesn't answer: upstream's limit.
		deadline.setInterval(10000);
		deadline.setSingleShot(true);
		connect(&deadline, &QTimer::timeout, this, [this] { end("pi-roam took too long to list the Pis."); });
	}
	~PiSwitcher() override { stop(); }

	/// The pi-roam command: on the `PATH`, else where its installer puts it; empty if it is in neither.
	static QString command()
	{
		const auto found = QStandardPaths::findExecutable("pi-roam");
		return !found.isEmpty() ? found : QStandardPaths::findExecutable("pi-roam",
			{QDir::homePath() + "/.local/bin", PiChoice::dataHome() + "/pi/install/current/bin"});
	}

	/// Opens the menu under `anchor`; at the window's top without one, or with the window itself.
	void popup(QWidget *anchor)
	{
		if (menu) return;
		menu = new QMenu(window);
		menu->setObjectName("piSwitcher");
		menu->setAttribute(Qt::WA_DeleteOnClose);
		menu->setAttribute(Qt::WA_NoMouseReplay); // A click on the anchor closes the menu, and doesn't open it again.
		menu->setToolTipsVisible(true);
		note("Looking for Pis…");
		connect(menu, &QMenu::aboutToHide, this, [this] { stop(); });
		// Shown at once, not when the answer is there: Wayland wants a popup to follow the person's input.
		const bool under = anchor && anchor != window && anchor->isVisible();
		menu->popup(under ? anchor->mapToGlobal(QPoint(0, anchor->height()))
			: window->mapToGlobal(QPoint((window->width() - menu->sizeHint().width()) / 2, 48)));
		list();
	}

private:
	struct Listed
	{
		QString name, directory, state, error;
	};

	QWidget *window;
	const PiChoice choice;
	QPointer<QMenu> menu;
	QProcess *asked = nullptr; // The `pi-roam list` under way.
	QTimer deadline; // Runs while `asked` is there.
	QByteArray output, errors;

	void list()
	{
		const auto program = command();
		if (program.isEmpty()) return fill({}, "The pi-roam command isn't installed.");
		output.clear();
		errors.clear();
		asked = new QProcess(this);
		asked->setWorkingDirectory(QDir::homePath());
		asked->setStandardInputFile(QProcess::nullDevice());
		connect(asked, &QProcess::readyReadStandardOutput, this, [this] {
			output += asked->readAllStandardOutput();
			if (output.size() > 1 << 20) end("pi-roam's answer is too long.");
		});
		connect(asked, &QProcess::readyReadStandardError, this, [this] {
			errors = (errors + asked->readAllStandardError()).right(4096);
		});
		connect(asked, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
			if (error == QProcess::FailedToStart) end("Couldn't run pi-roam: " + asked->errorString() + ".");
		});
		connect(asked, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
			if (status == QProcess::NormalExit && code == 0) return end({});
			const auto line = QString::fromUtf8(errors).trimmed().section('\n', -1).simplified();
			end("pi-roam couldn't list the Pis" + (line.isEmpty() ? "." : ": " + line));
		});
		deadline.start(); // First: a start that fails may end the listing at once.
		asked->start(program, {"list", "--json"});
	}

	/// The listing is over: shows its Pis, or `why` there are none.
	void end(QString why)
	{
		stop();
		const auto pis = why.isEmpty() ? read(output, why) : QList<Listed>();
		fill(pis, why);
	}

	/// Drops the listing under way without waiting for its end.
	void stop()
	{
		deadline.stop();
		auto *process = std::exchange(asked, nullptr);
		if (!process) return;
		process->disconnect();
		process->setParent(nullptr);
		if (process->state() == QProcess::NotRunning) return process->deleteLater();
		connect(process, &QProcess::finished, process, &QObject::deleteLater);
		process->kill();
	}

	/// The Pis in `{ "v": 1, "pis": [{ "name", "state", "port"?, "dataDir", "error"? }] }`, or `why` it isn't that.
	static QList<Listed> read(const QByteArray &json, QString &why)
	{
		static const QHash<QString, QString> states{
			{"running", "running"}, {"starting", "starting"}, {"stopped", "stopped"},
			{"notAnswering", "not answering"}, {"supervisorNotAnswering", "not answering"},
			{"unproven", "not answering"}, {"supervisorUnproven", "not answering"}};
		const auto answer = QJsonDocument::fromJson(json).object();
		if (answer["v"].isDouble() && answer["v"].toDouble() != 1)
			why = "This app doesn't know this pi-roam's version of the list.";
		else if (!answer["v"].isDouble() || !answer["pis"].isArray())
			why = "pi-roam gave a list this app can't read.";
		QList<Listed> pis;
		if (!why.isEmpty()) return pis;
		for (const auto &listed : answer["pis"].toArray()) {
			const auto value = listed.toObject();
			const auto name = value["name"].toString(), directory = value["dataDir"].toString();
			// What `--pi` will open must be what was listed, whatever links lead there.
			const auto named = PiChoice::of({}, {name}, {});
			if (!named.refusal.isEmpty() || !directory.startsWith('/') || directory.contains(QChar::Null) ||
				PiChoice::of({}, {}, {directory}).directory != named.directory) {
				qWarning().noquote() << "pi-roam listed a Pi this app can't open:" << QJsonValue(name);
				continue;
			}
			if (!has(pis, named.directory))
				pis << Listed{name, named.directory, states.value(value["state"].toString(), "unknown"),
					value["error"].toString()};
		}
		return pis;
	}

	static bool has(const QList<Listed> &pis, const QString &directory)
	{
		return std::any_of(pis.begin(), pis.end(), [&](const auto &pi) { return pi.directory == directory; });
	}

	/// Shows `pis`, always with this window's Pi and the default one, and `why` there may be more.
	void fill(QList<Listed> pis, const QString &why)
	{
		if (!menu) return;
		const auto standard = PiChoice::of({}, {"default"}, {});
		if (standard.refusal.isEmpty() && !has(pis, standard.directory))
			pis.prepend({"default", standard.directory, why.isEmpty() ? "not started yet" : "", {}});
		// One of `--dir` is none of pi-roam's list.
		if (!has(pis, choice.directory)) pis.prepend({choice.arguments.value(1, "default"), choice.directory, {}, {}});

		menu->clear();
		for (const auto &pi : std::as_const(pis)) {
			const bool current = pi.directory == choice.directory;
			auto *action = menu->addAction(label(pi.name) + (pi.state.isEmpty() ? "" : "\t" + pi.state));
			action->setToolTip(plain(pi.error.isEmpty() ? pi.directory : pi.error));
			action->setCheckable(true);
			action->setChecked(current);
			if (current) menu->setActiveAction(action);
			else connect(action, &QAction::triggered, this, [this, name = pi.name] { open(name); });
		}
		if (why.isEmpty() && pis.size() > 1) return;
		menu->addSeparator();
		note(why.isEmpty() ? "No other Pis on this computer" : why);
	}

	void note(const QString &text)
	{
		auto *action = menu->addAction(label(text));
		action->setToolTip(plain(text));
		action->setEnabled(false);
	}

	/// `text` as a menu's: one short line, its `&` no shortcut.
	static QString label(const QString &text)
	{
		auto line = text.simplified();
		if (line.size() > 80) line = line.left(50) + "…" + line.right(29);
		return line.replace('&', "&&");
	}

	/// `text` as a tooltip's, which would take it for HTML.
	static QString plain(const QString &text) { return "<p>" + text.left(1000).toHtmlEscaped() + "</p>"; }

	void open(const QString &name)
	{
		if (QProcess::startDetached(QCoreApplication::applicationFilePath(), {"--pi", name}, QDir::homePath())) return;
		auto *box = new QMessageBox(QMessageBox::Warning, "Pi Roam", "Couldn't open the Pi \"" + name + "\".",
			QMessageBox::Ok, window);
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->open();
	}
};
