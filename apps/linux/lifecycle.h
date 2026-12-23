// What a window shows and when its page counts, after the window state machine of the macOS and Windows apps
// (WindowState.swift, WindowState.cs) and the bridge's host rules (host-bridge/spec/README.md, "The handshake").
// Plain rules without a web view: Window tells what happened, then follows `step()` and what the cover offers.
//
//   Connecting  the Pi is asked for its port, or waited for
//   SigningIn   the page's sign-in is checked or made, in the Pi's own sign-in document
//   Loading     the page is loading or there, covered until it says `ready`
//   Shown       the page is on screen
//   SignedOut   the page said it has no sign-in: only the person's Sign In leads on
//   Failed      what happened, with a button to try again
//
// Only Loading and Shown listen to the page. A document counts from its start until the next one's; each is told by an
// id of its own (page_scripts.h), so nothing a document before said late can show, cover or sign out the one there.
//
// Unlike upstream's, these rules know nothing of a failed `hello` script: Qt doesn't tell of one. A page that never
// heard it stays covered, and the person is offered Reload and Show Anyway.
#pragma once

#include <QString>
#include <QUrl>
#include <utility>

class Lifecycle
{
public:
	enum class Step { Connecting, SigningIn, Loading, Shown, SignedOut, Failed };

	/// The one place that says where the window is; a reference stays valid, and current, as long as this object.
	const Step &step() const { return now; }

	/// Whether the page took so long that the cover offers Reload.
	bool isSlow() const { return now == Step::Loading && slow; }

	/// Whether the cover offers to show the page as it is: only over a document of the Pi.
	bool offersShowAnyway() const { return !document.isEmpty() && (isSlow() || now == Step::Failed); }

	/// Whether `id` is the document whose messages count.
	bool listensTo(const QString &id) const
	{
		return (now == Step::Loading || now == Step::Shown) && !id.isEmpty() && id == document;
	}

	/// The Pi's document that is there; empty: none.
	const QString &current() const { return document; }

	/// Whether the document there takes the app's messages: after the app's `hello`, until the page leaves.
	bool reachesPage() const { return listensTo(document) && latest; }

	/// Whether an answer of `id` numbered `number` counts: with the values of the latest `hello` or newer ones.
	bool counts(const QString &id, qint64 number) const { return listensTo(id) && latest && number >= latest; }

	/// Whether the page said `ready` to the latest `hello`; one shown by Show Anyway may never have.
	bool isAnswered() const { return reachesPage() && answered; }

	// The window's own steps.

	void connecting() { away(Step::Connecting); }
	void signingIn() { away(Step::SigningIn); }

	/// Loads the page anew: nothing of a document before counts.
	void load()
	{
		away(Step::Loading);
		navigating = true;
	}

	/// The end of what the window does by itself. A page that was loading stays there, for Show Anyway.
	void fail()
	{
		if (now != Step::Loading) document.clear();
		enter(Step::Failed);
	}

	/// Whether the window may recover by itself: once between two pages shown, or since the person acted.
	bool recover() { return !std::exchange(recovered, true); }

	// The person.

	void personActed() { recovered = false; }

	void showAnyway()
	{
		if (offersShowAnyway()) show();
	}

	/// The time a page has to say `ready` is over: nothing but an offer to the person.
	void tooSlow() { slow = true; }

	// The page's navigations. Chromium runs one at a time in the main frame: a new one ends the one under way first.

	void navigationStarted()
	{
		navigating = true;
		committed = false;
	}

	/// A new document is there: `id`, or empty for one that isn't the Pi's page. It is covered until it says `ready`.
	///
	/// Its start is told by the document itself, a moment after Chromium shows it. If another navigation starts within
	/// that moment, the document may be shown until the next one's start.
	void documentStarted(const QString &id)
	{
		if (now == Step::Failed) document = id;
		if (now != Step::Loading && now != Step::Shown) return;
		enter(Step::Loading);
		document = id;
		navigating = false;
		committed = true;
		forget();
	}

	/// The navigation ended. `unreachable`: it failed as if the Pi were gone. Returns whether the window lost its Pi.
	[[nodiscard]] bool navigationEnded(bool unreachable)
	{
		navigating = false;
		if (now != Step::Loading && now != Step::Shown) return false;
		// A page cut off may never say `ready`; one that did say it is whole enough.
		if (unreachable && (!committed || now == Step::Loading)) return true;
		// No new document came, so the one there meant what it said meanwhile.
		if (signedOutMeanwhile) enter(Step::SignedOut);
		else if (readyMeanwhile) show();
		return false;
	}

	/// The page's process ended, and the document with it.
	void documentLost()
	{
		document.clear();
		forget();
	}

	// The page's messages, from the document `id`.

	/// The page's `hello`: covers it until its `ready`. Returns the number of the `hello` to answer, or 0 for none.
	[[nodiscard]] qint64 hello(const QString &id)
	{
		if (!listensTo(id)) return 0;
		cover();
		return latest = awaited = ++sequence;
	}

	/// The values changed. Returns the number to tell the document with, or 0 if it takes none now.
	[[nodiscard]] qint64 valuesChanged() { return reachesPage() ? ++sequence : 0; }

	/// The page's `bye`, or a `hello` in a version the app doesn't speak: covered, and nothing is asked.
	void hidden(const QString &id)
	{
		if (!listensTo(id)) return;
		cover();
		latest = 0;
	}

	void ready(const QString &id, qint64 number)
	{
		if (counts(id, number)) answered = true;
		if (!listensTo(id) || now != Step::Loading || !awaited || number < awaited) return;
		if (navigating) readyMeanwhile = true;
		else show();
	}

	void signedOut(const QString &id, qint64 number)
	{
		if (!counts(id, number)) return;
		if (navigating) signedOutMeanwhile = true;
		else enter(Step::SignedOut);
	}

private:
	Step now = Step::Connecting;
	QString document; // The Pi's document that is there; empty: none.
	bool recovered = false, slow = false;
	bool navigating = false; // A navigation is under way that may still bring another document.
	bool committed = false; // The latest navigation brought the document there.
	qint64 sequence = 0; // The number of the latest values sent, in a `hello` or not. Grows over all documents.
	qint64 latest = 0; // The number of the latest `hello` the document was sent.
	qint64 awaited = 0; // The same while its `ready` is awaited: none does after Show Anyway.
	bool answered = false; // The latest `hello` got its `ready`, whether that showed the page or not.
	bool readyMeanwhile = false, signedOutMeanwhile = false; // Said while navigating: counts if no document follows.

	/// Entering Loading starts the time for `ready` anew; a page replaced while loading doesn't.
	void enter(Step next)
	{
		if (next == Step::Loading && now != Step::Loading) slow = false;
		now = next;
	}

	void away(Step next)
	{
		enter(next);
		navigating = committed = false;
		documentLost();
	}

	void cover()
	{
		enter(Step::Loading);
		awaited = 0;
		answered = readyMeanwhile = false;
	}

	void show()
	{
		enter(Step::Shown);
		awaited = 0;
		readyMeanwhile = false;
		recovered = false;
	}

	void forget()
	{
		latest = awaited = 0;
		answered = readyMeanwhile = signedOutMeanwhile = false;
	}
};

/// Where a page is within its Pi: its path, query and fragment, escapes kept, for a Pi that may move to another port.
class Route
{
public:
	/// Remembers where `url` is, unless it is one of Pi Roam's own steps (signing in, say), which are never loaded again.
	void learn(const QUrl &url)
	{
		const auto path = url.path(QUrl::FullyEncoded);
		if (!url.isEmpty() && !path.startsWith("/_pi-roam/") && !path.startsWith("/_p4/")) known = url;
	}

	/// The route on the Pi at `origin`; its root if none is known.
	QUrl on(const QUrl &origin) const
	{
		// The rest stays as it was parsed: passing a path through setPath() would escape its escapes.
		QUrl url = known;
		url.setScheme(origin.scheme());
		url.setAuthority(origin.authority());
		if (url.path().isEmpty()) url.setPath("/");
		return url;
	}

private:
	QUrl known;
};
