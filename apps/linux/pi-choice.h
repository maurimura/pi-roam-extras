// The Pi the app shows, named on its command line as pi-roam names it (`apps/roam/src/bin.ts`): `--pi <name>`,
// `--dir <path>` (all of a Pi in that one directory), or neither: the default Pi. The last one given wins; what
// pi-roam refuses is refused here, and so is an empty `--dir`, which pi-roam takes for the working directory.
//
// A Pi is known by its data directory's real path, however it was named: that path is where the app asks it, and its
// hash names its web profile and the app's own socket. So no Pi gets another's page storage, and a Pi named through a
// link, or once by `--pi` and once by `--dir`, is one Pi with one process.

#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QRegularExpression>
#include <QStringList>
#include <filesystem>

struct PiChoice
{
	/// What names this Pi to pi-roam, whatever the working directory; none for the default Pi.
	QStringList arguments;
	/// The real path of its data directory. One not made yet: the real path of what exists, then the rest.
	QString directory;
	/// Why the command line is refused; empty when it isn't.
	QString refusal;

	/// The same for the same data directory in every run, safe in a file's name.
	QString key() const
	{
		return QCryptographicHash::hash("pi-roam:" + directory.toUtf8(), QCryptographicHash::Sha256).toHex();
	}

	/// The Pi that `arguments` (the program first) choose, given every value of `--pi` and of `--dir` in them.
	static PiChoice of(const QStringList &arguments, const QStringList &names, const QStringList &directories)
	{
		// Qt takes an option after `--pi` for its value; pi-roam refuses that (`--dir=-x` says it is meant).
		for (qsizetype at = 1; at < arguments.size() && arguments[at] != "--"; at++) {
			const auto &option = arguments[at];
			if (option != "--pi" && option != "--dir") continue;
			const auto value = arguments.value(++at);
			if (value.isEmpty() || (value.size() > 1 && value.startsWith('-'))) return refused(option + " needs a value.");
		}
		if (!names.isEmpty() && !directories.isEmpty()) return refused("--pi and --dir can't be given together.");
		if (!directories.isEmpty()) {
			if (directories.last().isEmpty()) return refused("--dir needs a value.");
			auto choice = in(directories.last());
			if (choice.refusal.isEmpty()) choice.arguments = {"--dir", choice.directory};
			return choice;
		}
		const auto name = names.isEmpty() ? QString("default") : names.last();
		static const QRegularExpression piName("\\A[a-z0-9][a-z0-9_-]{0,31}\\z");
		if (!piName.match(name).hasMatch())
			return refused("No Pi can be named \"" + name + "\": lower case letters, digits, - and _, at most 32.");
		auto choice = in(dataHome() + "/pi/pis/" + name);
		if (choice.refusal.isEmpty() && name != "default") choice.arguments = {"--pi", name};
		return choice;
	}

	/// The XDG data directory as pi-roam reads it: only an absolute path counts.
	static QString dataHome()
	{
		const auto given = qEnvironmentVariable("XDG_DATA_HOME");
		return given.startsWith('/') ? given : QDir::homePath() + "/.local/share";
	}

private:
	static PiChoice refused(const QString &why) { return {{}, {}, why}; }

	static PiChoice in(const QString &given)
	{
		namespace fs = std::filesystem;
		// Not UTF-8: it would name another directory than the one meant.
		if (given.contains(QChar::ReplacementCharacter)) return refused("The Pi's directory has a name that isn't UTF-8.");
		std::error_code error;
		// `..` goes by the names alone, before any link is followed, as in pi-roam.
		auto path = fs::absolute(given.toStdString(), error);
		if (!error) path = fs::weakly_canonical(path.lexically_normal(), error);
		if (error)
			return refused("Can't open the directory " + given + ": " + QString::fromStdString(error.message()) + ".");
		auto directory = QString::fromStdString(path.string());
		while (directory.size() > 1 && directory.endsWith('/')) directory.chop(1);
		const auto there = fs::status(path, error);
		if (fs::exists(there) && !fs::is_directory(there)) return refused(directory + " is not a directory.");
		if (directory == "/" || directory == QDir(QDir::homePath()).canonicalPath())
			return refused("The directory " + directory + " must be a directory of Pi Roam's own.");
		return {{}, directory, {}};
	}
};
