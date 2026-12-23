// Where each provider tells a subscription's usage, and its answer as a `Reading`. Both addresses are the ones the
// providers' own apps use; neither is documented, so every field is checked and an unknown answer is an error.

import type { Limit, Reading } from "./own.ts";

type Source = {
	readonly url: string;
	headers(token: string): Record<string, string>;
	read(body: unknown): Reading;
};

type Fields = Readonly<Record<string, unknown>>;
const fields = (value: unknown): Fields | undefined =>
	value !== null && typeof value === "object" && !Array.isArray(value) ? (value as Fields) : undefined;
const list = (value: unknown): readonly unknown[] => (Array.isArray(value) ? value : []);
const number = (value: unknown): number | null => (typeof value === "number" && Number.isFinite(value) ? value : null);
const text = (value: unknown): string | null => (typeof value === "string" && value !== "" ? value : null);
const time = (value: unknown): number | null => {
	const at = typeof value === "string" ? Date.parse(value) : Number.NaN;
	return Number.isNaN(at) ? null : at;
};

const HOUR = 3600;
const WEEK = 7 * 24 * HOUR;

function understood(body: unknown): Fields {
	const found = fields(body);
	if (found === undefined) throw new Error("usage: the answer is no object");
	return found;
}

/** Claude's answer: its `limits` list, or the older fields (`five_hour`, `seven_day`, …) where there is none. */
export function readClaude(body: unknown): Reading {
	const answer = understood(body);
	if (!("limits" in answer) && !("seven_day" in answer)) throw new Error("usage: no limits in Claude's answer");
	const listed = list(answer.limits).flatMap((entry): Limit[] => {
		const limit = fields(entry);
		const used = number(limit?.percent_precise) ?? number(limit?.percent);
		if (limit === undefined || used === null) return [];
		const scope = fields(limit.scope);
		const group = limit.group;
		return [
			{
				seconds: group === "weekly" ? WEEK : group === "session" ? 5 * HOUR : null,
				covers: text(fields(scope?.model)?.display_name) ?? text(scope?.surface),
				used,
				resetsAt: time(limit.resets_at),
			},
		];
	});
	const older = CLAUDE_FIELDS.flatMap(([name, seconds, covers]): Limit[] => {
		const limit = fields(answer[name]);
		const used = number(limit?.utilization);
		return used === null ? [] : [{ seconds, covers, used, resetsAt: time(limit?.resets_at) }];
	});
	return { plan: null, limits: listed.length > 0 ? listed : older, credits: null, resets: null };
}

const CLAUDE_FIELDS = [
	["five_hour", 5 * HOUR, null],
	["seven_day", WEEK, null],
	["seven_day_opus", WEEK, "Opus"],
	["seven_day_sonnet", WEEK, "Sonnet"],
] as const;

/** Codex's answer: up to two windows for everything, and more for single features. */
export function readCodex(body: unknown): Reading {
	const answer = understood(body);
	if (!("rate_limit" in answer)) throw new Error("usage: no limits in Codex's answer");
	const windows = (rate: unknown, covers: string | null): Limit[] =>
		["primary_window", "secondary_window"].flatMap((name) => {
			const window = fields(fields(rate)?.[name]);
			const used = number(window?.used_percent);
			if (window === undefined || used === null) return [];
			const resetsAt = number(window.reset_at);
			return [
				{
					seconds: number(window.limit_window_seconds),
					covers,
					used,
					resetsAt: resetsAt === null ? null : resetsAt * 1000,
				},
			];
		});
	const credits = fields(answer.credits);
	const balance = Number.parseFloat(text(credits?.balance) ?? "");
	return {
		plan: text(answer.plan_type),
		limits: [
			...windows(answer.rate_limit, null),
			...windows(answer.code_review_rate_limit, "Code review"),
			...list(answer.additional_rate_limits).flatMap((entry) => {
				const more = fields(entry);
				return windows(more?.rate_limit, text(more?.limit_name) ?? text(more?.metered_feature));
			}),
		],
		credits:
			credits?.unlimited === true
				? "unlimited"
				: credits?.has_credits === true && Number.isFinite(balance)
					? balance
					: null,
		resets: number(fields(answer.rate_limit_reset_credits)?.available_count),
	};
}

/** The ChatGPT account a Codex token is for, which its requests name. */
function codexAccount(token: string): string {
	const claims = fields(JSON.parse(Buffer.from(token.split(".")[1] ?? "", "base64url").toString("utf8")));
	const account = text(fields(claims?.["https://api.openai.com/auth"])?.chatgpt_account_id);
	if (account === null) throw new Error("usage: the Codex sign-in names no account");
	return account;
}

/** The providers that can be asked, by pi-ai's provider id. */
export const SOURCES: ReadonlyMap<string, Source> = new Map<string, Source>([
	[
		"anthropic",
		{
			url: "https://api.anthropic.com/api/oauth/usage",
			headers: () => ({ "anthropic-beta": "oauth-2025-04-20" }),
			read: readClaude,
		},
	],
	[
		"openai-codex",
		{
			url: "https://chatgpt.com/backend-api/wham/usage",
			headers: (token) => ({ "chatgpt-account-id": codexAccount(token) }),
			read: readCodex,
		},
	],
]);
