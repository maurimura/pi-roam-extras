// What the page and the server share: the owner's view of every subscription's limits.

import {
	arr,
	bool,
	lit,
	method,
	nul,
	num,
	obj,
	oneOf,
	Server,
	type Static,
	str,
	union,
} from "@earendil-works/pi-roam/v1";
import { ProviderId } from "@earendil-works/pi-roam/v1/providers";
import { usagePlugin } from "./plugin.ts";

/** The app's id. */
export const UsageApp = usagePlugin.app("app");

/**
 * One limit: how much of it is used (percent), how long its window is (seconds, `null`: not told), when it starts over
 * (ms, `null`: not told), and what it covers when it isn't everything (a model's or a feature's name, the provider's).
 */
export const Limit = obj({
	seconds: union([num(), nul()]),
	covers: union([str(), nul()]),
	used: num(),
	resetsAt: union([num(), nul()]),
});
export type Limit = Static<typeof Limit>;

/** What a provider answered: its plan, its limits, and what a person has beside them. */
export const Reading = obj({
	plan: union([str(), nul()]),
	limits: arr(Limit),
	/** Credits left to go on with at a limit; `null`: none, or not told. */
	credits: union([num(), lit("unlimited"), nul()]),
	/** Resets of a limit a person may still spend; `null`: not told. */
	resets: union([num(), nul()]),
});
export type Reading = Static<typeof Reading>;

/** Why there is no new reading: a sign-in is needed, asked too often, not reached, or an answer not understood. */
export const Failure = oneOf("signIn", "busy", "unreachable", "unreadable");
export type Failure = Static<typeof Failure>;

/** One connected provider: `failure` beside a `reading` means the reading, from `at`, is an earlier one. */
export const Account = obj({
	provider: ProviderId,
	kind: str(),
	name: str(),
	usage: union([
		obj({
			kind: lit("subscription"),
			reading: union([Reading, nul()]),
			at: num(),
			failure: union([Failure, nul()]),
		}),
		/** An API key: paid per token, no subscription. */
		obj({ kind: lit("apiKey") }),
		/** A subscription whose provider this plugin can't ask, or one with a configuration of its own. */
		obj({ kind: lit("unsupported") }),
	]),
});
export type Account = Static<typeof Account>;

/** The connected subscriptions' usage, for owners only. `fresh`: ask the providers again, not the last minutes' answer. */
export const Usage = usagePlugin.remote("usage", {
	version: 1,
	params: {},
	hostAddress: () => Server(),
	admission: obj({}),
	state: {},
	methods: { read: method(obj({ fresh: bool() }), arr(Account)) },
});
