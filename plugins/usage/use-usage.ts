// The owner's usage as the app and the sidebar button read it: when shown, every five minutes while the page is in front, and
// when asked. The server answers both from one request a minute.

import { useAction, useHeld } from "@earendil-works/pi-roam/v1/web";
import { useEffect, useRef, useState } from "react";
import { type Account, Usage } from "./own.ts";

/** `Usage` has no state to follow: its method only. */
const NOTHING_READ = [] as const;
const EVERY_MS = 5 * 60_000;

export function useUsage(owner: boolean) {
	const hold = useHeld(Usage, owner ? {} : undefined, NOTHING_READ);
	const usage = hold.kind === "ready" ? hold.held.plain : undefined;
	const action = useAction(hold.kind === "ready" ? hold.held : undefined);
	const [accounts, setAccounts] = useState<readonly Account[]>();
	const load = async (fresh: boolean) => {
		if (usage === undefined || action.pending) return;
		const result = await action.run((ctx) => usage.read({ fresh }, ctx));
		if (result.kind === "done") setAccounts(result.value);
	};
	const loading = useRef(load);
	useEffect(() => {
		loading.current = load;
	});
	const ready = usage !== undefined;
	useEffect(() => {
		if (!ready) return;
		void loading.current(false);
		const again = () => {
			if (document.visibilityState === "visible") void loading.current(false);
		};
		const timer = setInterval(again, EVERY_MS);
		document.addEventListener("visibilitychange", again);
		return () => {
			clearInterval(timer);
			document.removeEventListener("visibilitychange", again);
		};
	}, [ready]);
	return {
		accounts,
		ready,
		pending: action.pending,
		error: hold.kind === "failed" ? hold.error : action.error,
		refresh: () => void load(true),
	};
}
