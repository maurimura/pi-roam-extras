// The windows of one Pi signing in, after the macOS app's SignInGroup.swift and PageSignIn.swift.
//
// Each new owner link uses up the one before, so windows redeeming at once would spend each other's links. The windows
// of a Pi (by their profile, which holds the sign-in) share one sign-in in flight: the first that needs one asks for a
// link and posts it in its page; the others wait and keep the sign-in it gave in their own documents, whose copy of the
// origin's storage may lag behind. Flights run one at a time, also to another origin (the Pi started again).
//
// What is bounded: a window retries once after another's flight failed, takes one more link after its own was refused,
// and writes over a storage that changed under it `keepTries` times; every step in a page and every ask has a deadline.
// A turn counts while its window lives and says so (`Member::counts`); a late answer does nothing. Unlike on macOS a
// post ends with its window (its page goes at once): a flight abandoned so costs the windows waiting no retry.
//
// Included by main.cpp after PiChannel. No Q_OBJECT: it needs no moc.
#pragma once

#include <QtCore>
#include <functional>
#include <memory>
#include <optional>

class SignInGroup : public QObject
{
public:
	enum class Outcome {
		Kept, // The window's document keeps a sign-in the Pi accepted.
		Unchecked, // The Pi didn't say whether it accepts a sign-in.
		NoLink, // The Pi gave no owner link of its origin.
		Refused, // The Pi refused two links: used up by someone else's.
		Failed,
	};

	/// A window signing in. Its functions are called only while `window` lives.
	struct Member {
		QObject *window;
		/// The Pi's origin, as the page's `location.origin`.
		QUrl origin;
		/// Whether this sign-in is still the window's current one.
		std::function<bool()> counts;
		/// Whether the window goes on waiting for a Pi that is starting.
		std::function<bool()> patient;
		/// Runs the body of an async function in the window's sign-in document and gives the string it returned.
		std::function<void(const QString &, std::function<void(QString)>)> run;
		/// Told once, unless the sign-in stopped counting.
		std::function<void(Outcome)> done;
	};

	/// The group of the windows sharing `profile`, whose sign-ins `channel` (which outlives the event loop) gives.
	static SignInGroup *of(QObject *profile, const PiChannel &channel)
	{
		static const QString name = QStringLiteral("pi-sign-in-group");
		if (auto *found = profile->findChild<QObject *>(name, Qt::FindDirectChildrenOnly))
			return static_cast<SignInGroup *>(found);
		auto *group = new SignInGroup(profile, channel);
		group->setObjectName(name);
		return group;
	}

	/// Signs `member` in: with the sign-in its document keeps, else the one the Pi's windows kept, while the Pi accepts
	/// it; else with a fresh one. A window has one turn: an earlier one ends.
	void takeTurn(Member member)
	{
		turns.removeIf([&](const TurnRef &turn) { return !turn->window || turn->window == member.window; });
		auto turn = std::make_shared<Turn>();
		turn->window = member.window;
		turn->member = std::move(member);
		turns.append(turn);
		if (!watch.isActive()) watch.start();
		lookUp(turn);
	}

private:
	static constexpr int keepTries = 3;
	/// Longer than a step's request (5 s) and Window::run's own patience: only a page that hangs reaches it.
	static constexpr int stepLimit = 15000;

	struct Turn {
		QPointer<QObject> window;
		Member member;
		std::optional<QString> held; // The refused sign-in its document holds.
		int step = 0; // Numbers its steps: the answer of an earlier one is dropped.
		QDeadlineTimer deadline{QDeadlineTimer::Forever};
		bool waiting = false, retried = false, refusedOnce = false;
	};
	using TurnRef = std::shared_ptr<Turn>;

	struct Flight {
		enum Stage { Asking, Pausing, Posting };
		QUrl origin;
		TurnRef owner;
		Stage stage = Asking;
		QDeadlineTimer deadline{QDeadlineTimer::Forever};
	};
	using FlightRef = std::shared_ptr<Flight>;

	enum class Ended { Kept, Refused, NoLink, Failed, Abandoned };

	struct Kept {
		QUrl origin;
		QString token;
	};

	const PiChannel &channel;
	QList<TurnRef> turns; // In the order the windows came.
	FlightRef flight;
	std::optional<Kept> kept; // The last sign-in the Pi gave or accepted, while windows sign in: never longer.
	QTimer watch;

	SignInGroup(QObject *profile, const PiChannel &channel) : QObject(profile), channel(channel)
	{
		watch.setInterval(100);
		QObject::connect(&watch, &QTimer::timeout, this, [this] { tick(); });
	}

	bool counts(const TurnRef &turn) const { return turn->window && turns.contains(turn) && turn->member.counts(); }

	/// Drops the turns that stopped counting (nothing tells of it), then ends what is late.
	void tick()
	{
		turns.removeIf([](const TurnRef &turn) { return !turn->window || !turn->member.counts(); });
		if (const auto now = flight) {
			// A link being asked for is waited for even without its window: another ask meanwhile could be used up by it.
			if (now->stage != Flight::Asking && !counts(now->owner)) end(now, Ended::Abandoned);
			else if (now->deadline.hasExpired())
				end(now, now->stage == Flight::Asking ? Ended::NoLink : Ended::Failed);
		}
		for (const auto &turn : QList<TurnRef>(turns))
			if (turn->deadline.hasExpired() && counts(turn)) finish(turn, Outcome::Unchecked);
		endIfIdle();
	}

	void endIfIdle()
	{
		if (!turns.isEmpty() || flight) return;
		kept.reset();
		watch.stop();
	}

	void finish(const TurnRef &turn, Outcome outcome)
	{
		if (!counts(turn)) return;
		turns.removeOne(turn);
		endIfIdle();
		turn->member.done(outcome);
	}

	// The steps in a window's page.

	static QString literal(const QString &text)
	{
		const auto array = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
		return QString::fromUtf8(array.mid(1, array.size() - 2));
	}

	void step(const TurnRef &turn, const QString &body, std::function<void(const QString &)> then)
	{
		if (!counts(turn)) return;
		turn->deadline.setRemainingTime(stepLimit);
		turn->member.run(body, [self = QPointer<SignInGroup>(this), turn, mine = ++turn->step, then](const QString &answer) {
			if (!self || mine != turn->step || !self->counts(turn)) return;
			turn->step++;
			turn->deadline = QDeadlineTimer(QDeadlineTimer::Forever);
			then(answer);
		});
	}

	/// Splits `valid:<token>` into its kind and what follows; a kind alone has nothing.
	static std::pair<QString, QString> split(const QString &answer)
	{
		const auto colon = answer.indexOf(':');
		return colon < 0 ? std::pair{answer, QString("")} : std::pair{answer.left(colon), answer.mid(colon + 1)};
	}

	/// Asks the Pi about `token`, or the one the document keeps: `valid:…`, `refused:…`, `none` or `failed`.
	///
	/// A refused one stays: removing it could remove a newer one another window kept meanwhile.
	void check(const TurnRef &turn, const std::optional<QString> &token,
		std::function<void(const QString &, const QString &)> then)
	{
		step(turn, QString(R"js(
			const kept = %1;
			if (kept === null) return "none";
			const response = await fetch(%2, { headers: { authorization: "Bearer " + kept },
				cache: "no-store", redirect: "error", signal: AbortSignal.timeout(5000) });
			if (response.status === 200) return "valid:" + kept;
			return response.status === 401 ? "refused:" + kept : "failed";)js")
			.arg(token ? literal(*token) : QString(R"(localStorage.getItem("pi.sign-in"))"),
				literal(turn->member.origin.toString() + "/_pi-roam/signed-in")),
			[then](const QString &answer) {
				const auto [kind, about] = split(answer);
				then(kind, about);
			});
	}

	void lookUp(const TurnRef &turn)
	{
		check(turn, std::nullopt, [=, this](const QString &kind, const QString &own) {
			if (kind == "valid") {
				kept = Kept{turn->member.origin, own};
				return finish(turn, Outcome::Kept);
			}
			if (kind == "none") turn->held.reset();
			else if (kind == "refused") turn->held = own;
			else return finish(turn, Outcome::Unchecked);

			if (!kept || kept->origin != turn->member.origin) return needSignIn(turn);
			check(turn, kept->token, [=, this](const QString &kind, const QString &others) {
				if (kind == "valid") return reuse(turn, others, keepTries);
				if (kind != "refused") return finish(turn, Outcome::Unchecked);
				if (kept && kept->token == others) kept.reset();
				needSignIn(turn);
			});
		});
	}

	/// Keeps `token`, which the Pi accepted, in the turn's document over what that held, never over another valid one.
	void reuse(const TurnRef &turn, const QString &token, int tries)
	{
		if (tries == 0) return finish(turn, Outcome::Failed);
		step(turn, QString(R"js(
			if (localStorage.getItem("pi.sign-in") !== %1) return "other";
			localStorage.setItem("pi.sign-in", %2);
			return "kept";)js").arg(turn->held ? literal(*turn->held) : QString("null"), literal(token)),
			[=, this](const QString &answer) {
				if (answer == "kept") return finish(turn, Outcome::Kept);
				if (answer != "other") return finish(turn, Outcome::Failed);
				check(turn, std::nullopt, [=, this](const QString &kind, const QString &own) {
					if (kind == "valid") {
						kept = Kept{turn->member.origin, own};
						return finish(turn, Outcome::Kept);
					}
					if (kind == "none") turn->held.reset();
					else if (kind == "refused") turn->held = own;
					else return finish(turn, Outcome::Failed);
					reuse(turn, token, tries - 1);
				});
			});
	}

	// The sign-in in flight.

	/// Waits for the flight under way, else starts one.
	void needSignIn(const TurnRef &turn)
	{
		if (flight) {
			turn->waiting = true;
			return;
		}
		flight = std::make_shared<Flight>();
		flight->origin = turn->member.origin;
		flight->owner = turn;
		askForLink(flight);
	}

	void askForLink(const FlightRef &now)
	{
		now->stage = Flight::Asking;
		now->deadline.setRemainingTime(stepLimit);
		// The group's, not the window's: the answer is waited for also once the window went.
		channel.ask(this, {{"kind", "command"}, {"name", "owner-link"}},
			[now, this](auto status, const QJsonObject &answer) {
				if (now != flight || now->stage != Flight::Asking) return;
				if (!counts(now->owner)) return end(now, Ended::Abandoned);
				if (status == PiChannel::Starting && now->owner->member.patient()) {
					now->stage = Flight::Pausing;
					now->deadline = QDeadlineTimer(QDeadlineTimer::Forever);
					QTimer::singleShot(500, this, [now, this] {
						if (now != flight) return;
						if (counts(now->owner)) askForLink(now);
						else end(now, Ended::Abandoned);
					});
					return;
				}
				const QUrl link(answer["value"].toString());
				const auto token = link.fragment(QUrl::FullyEncoded);
				const QStringList paths{"/_pi-roam/sign-in/owner/", "/_p4/sign-in/owner/"};
				if (status != PiChannel::Ok || link.scheme() != now->origin.scheme() ||
					link.host() != now->origin.host() || link.port() != now->origin.port() ||
					!paths.contains(link.path()) || token.isEmpty())
					return end(now, Ended::NoLink);
				post(now, link.path(), token);
			});
	}

	void post(const FlightRef &now, const QString &path, const QString &token)
	{
		now->stage = Flight::Posting;
		now->deadline.setRemainingTime(stepLimit - 1000); // Before its step's: the flight tells the window.
		step(now->owner, QString(R"js(
			const response = await fetch(%1, { method: "POST", headers: { "content-type": "application/json" },
				body: JSON.stringify({ token: %2 }), cache: "no-store", redirect: "error",
				signal: AbortSignal.timeout(5000) });
			if (response.status === 403) return "refused";
			if (response.status !== 200) return "failed";
			const token = (await response.json())?.token;
			if (typeof token !== "string" || token === "") return "failed";
			localStorage.setItem("pi.sign-in", token);
			return "kept:" + token;)js").arg(literal(now->origin.toString() + path), literal(token)),
			[now, this](const QString &answer) {
				const auto [kind, given] = split(answer);
				if (kind == "kept" && !given.isEmpty()) end(now, Ended::Kept, given);
				else end(now, kind == "refused" ? Ended::Refused : Ended::Failed);
			});
	}

	/// Ends the flight before anyone goes on, so none joins one that ended, then tells its window and those waiting.
	void end(const FlightRef &now, Ended ended, const QString &token = {})
	{
		if (now != flight) return;
		flight.reset();
		if (ended == Ended::Kept) kept = Kept{now->origin, token};
		QList<TurnRef> waiting;
		for (const auto &turn : std::as_const(turns))
			if (std::exchange(turn->waiting, false)) waiting.append(turn);

		const auto outcome = ended == Ended::Kept ? Outcome::Kept : ended == Ended::NoLink ? Outcome::NoLink
			: ended == Ended::Refused ? Outcome::Refused : Outcome::Failed;
		if (const auto owner = now->owner; counts(owner)) {
			if (ended == Ended::Refused && !owner->refusedOnce) {
				// Someone else asked for a link meanwhile (`pi-roam` in a terminal): a fresh one, once.
				owner->refusedOnce = true;
				owner->retried = false;
				lookUp(owner);
			} else finish(owner, outcome);
		}
		for (const auto &turn : waiting) {
			if (!counts(turn)) continue;
			const bool joined = turn->member.origin == now->origin;
			if (joined && ended == Ended::Kept) reuse(turn, token, keepTries);
			else if (!joined || ended == Ended::Abandoned || !std::exchange(turn->retried, true)) lookUp(turn);
			else finish(turn, outcome);
		}
		endIfIdle();
	}
};
