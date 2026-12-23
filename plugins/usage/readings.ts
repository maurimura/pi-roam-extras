// Asks the providers, and keeps each one's last answer in memory: asked at most once a minute (they refuse frequent
// callers), once every ten seconds when a person presses Refresh, and shown still when a later request fails.

import type { Failure, Reading } from "./own.ts";
import { SOURCES } from "./sources.ts";

type Asked = { readonly reading: Reading | null; readonly at: number; readonly failure: Failure | null };
type Kept = Asked & { readonly asked: number };

const KEPT_MS = 60_000;
const FRESH_MS = 10_000;

export class Readings {
	readonly #kept = new Map<string, Kept>();
	readonly #asking = new Map<string, Promise<Asked>>();
	readonly #fetch: typeof fetch;

	constructor(fetcher: typeof fetch) {
		this.#fetch = fetcher;
	}

	/** `provider`'s usage; `token` is called only when it is asked. */
	async of(provider: string, type: string, fresh: boolean, token: () => Promise<string>): Promise<Asked> {
		const kept = this.#kept.get(provider);
		if (kept !== undefined && Date.now() - kept.asked < (fresh ? FRESH_MS : KEPT_MS)) return kept;
		const asking = this.#asking.get(provider);
		if (asking !== undefined) return asking;
		const run = this.#ask(type, token).then((answer) => {
			const now = Date.now();
			const next: Kept =
				typeof answer === "string"
					? { reading: kept?.reading ?? null, at: kept?.at ?? now, failure: answer, asked: now }
					: { reading: answer, at: now, failure: null, asked: now };
			this.#kept.set(provider, next);
			return next;
		});
		this.#asking.set(provider, run);
		try {
			return await run;
		} finally {
			this.#asking.delete(provider);
		}
	}

	async #ask(type: string, token: () => Promise<string>): Promise<Reading | Failure> {
		const source = SOURCES.get(type);
		if (source === undefined) return "unreadable";
		let key: string;
		try {
			key = await token();
		} catch {
			return "signIn";
		}
		let response: Response;
		try {
			const headers = { ...source.headers(key), authorization: `Bearer ${key}`, accept: "application/json" };
			// A token goes to the provider's own address only, never along a redirect.
			response = await this.#fetch(source.url, { headers, redirect: "error", signal: AbortSignal.timeout(15_000) });
		} catch {
			return "unreachable";
		}
		if (!response.ok) {
			await response.body?.cancel();
			if (response.status === 401 || response.status === 403) return "signIn";
			return response.status === 429 ? "busy" : "unreachable";
		}
		try {
			return source.read(await response.json());
		} catch {
			return "unreadable";
		}
	}
}
