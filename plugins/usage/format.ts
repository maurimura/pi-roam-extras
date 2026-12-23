// Percentages, waits and dates in the reader's language, and what a limit's numbers say.

import { useEffect, useState } from "react";
import type { Limit } from "./own.ts";

const MINUTE = 60_000;

export type Level = "neutral" | "warning" | "negative";

/** How near its end a limit is, as Pi's own meters colour it. */
export const levelOf = (used: number): Level => (used >= 90 ? "negative" : used >= 75 ? "warning" : "neutral");

export function percentOf(value: number, locale: string | undefined): string {
	return new Intl.NumberFormat(locale, { style: "percent", maximumFractionDigits: 1 }).format(value / 100);
}

/** How much of the limit's period has passed (percent); `null`: not known. */
export function passedOf({ seconds, resetsAt }: Limit, now: number): number | null {
	if (seconds === null || resetsAt === null || resetsAt <= now) return null;
	return Math.min(100, Math.max(0, 100 - (resetsAt - now) / (seconds * 10)));
}

/** The limit nearest its end: the one that stops work first; the first of equals. */
export function tightest(limits: readonly Limit[]): Limit | undefined {
	return limits.reduce<Limit | undefined>(
		(most, limit) => (most === undefined || limit.used > most.used ? limit : most),
		undefined,
	);
}

/** A wait as its two largest units ("5d 20h", "3h 12m"), at least a minute. */
export function waitOf(ms: number, locale: string | undefined): string {
	const minutes = Math.max(1, Math.ceil(ms / MINUTE));
	const parts: [number, string][] = [
		[Math.floor(minutes / 1440), "day"],
		[Math.floor((minutes % 1440) / 60), "hour"],
		[minutes % 60, "minute"],
	];
	const first = parts.findIndex(([count]) => count > 0);
	return parts
		.slice(first, first + 2)
		.filter(([count]) => count > 0)
		.map(([count, unit]) =>
			new Intl.NumberFormat(locale, { style: "unit", unit, unitDisplay: "narrow" }).format(count),
		)
		.join(" ");
}

export function dateOf(at: number, locale: string | undefined): string {
	const format = { weekday: "short", day: "numeric", month: "short", hour: "numeric", minute: "2-digit" } as const;
	return new Intl.DateTimeFormat(locale, format).format(at);
}

/** The time, each minute. */
export function useNow(): number {
	const [now, setNow] = useState(Date.now);
	useEffect(() => {
		const timer = setInterval(() => setNow(Date.now()), MINUTE);
		return () => clearInterval(timer);
	}, []);
	return now;
}
