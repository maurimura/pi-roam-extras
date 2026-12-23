// The Usage app: a card per connected provider. The limit nearest its end leads in large figures; a mark on each bar
// shows how much of the period has passed, so a bar beyond its mark is being used faster than it comes back.

import { Button, Heading, Meter, Text } from "@earendil-works/elanor-react";
import type { KindName } from "@earendil-works/pi-roam/v1";
import {
	type AppProps,
	ErrorLine,
	RefreshIcon,
	useComponent,
	useMe,
	useMessages,
} from "@earendil-works/pi-roam/v1/web";
import { ProviderMark } from "@earendil-works/pi-roam/v1/web/providers";
import { dateOf, levelOf, passedOf, percentOf, tightest, useNow, waitOf } from "./format.ts";
import { messages } from "./messages.ts";
import type { Account, Limit, Reading } from "./own.ts";
import styles from "./usage-screen.module.css";
import { useUsage } from "./use-usage.ts";

export function UsageScreen(_props: AppProps) {
	const { t } = useMessages(messages);
	const me = useMe();
	const owner = me?.kind === "person" && me.owner;
	return (
		<div className={styles.screen}>
			{owner ? <Accounts /> : me === undefined ? null : <Text>{t("ownerOnly")}</Text>}
		</div>
	);
}

function Accounts() {
	const { t } = useMessages(messages);
	const { accounts, ready, pending, error, refresh } = useUsage(true);
	const now = useNow();
	return (
		<>
			<header className={styles.top}>
				<div>
					<Heading level={1} size={3}>
						{t("app")}
					</Heading>
					<p className={styles.quiet}>{t("intro")}</p>
				</div>
				<Button
					disabled={!ready}
					hierarchy="secondary"
					iconStart={<RefreshIcon />}
					onClick={refresh}
					pending={pending}
				>
					{t("refresh")}
				</Button>
			</header>
			<ErrorLine text={error} />
			{accounts === undefined ? (
				error !== undefined ? null : (
					<Text>{t("loading")}</Text>
				)
			) : accounts.length === 0 ? (
				<Text>{t("none")}</Text>
			) : (
				<div className={styles.grid}>
					{accounts.map((account) => (
						<AccountCard account={account} key={account.provider} now={now} />
					))}
				</div>
			)}
		</>
	);
}

function AccountCard({ account, now }: { readonly account: Account; readonly now: number }) {
	const { t, locale } = useMessages(messages);
	const Mark = useComponent(ProviderMark);
	const { usage } = account;
	const clock = (at: number) => new Intl.DateTimeFormat(locale, { timeStyle: "short" }).format(at);
	const reading = usage.kind === "subscription" ? usage.reading : null;
	return (
		<section aria-label={account.name} className={styles.card} data-usage-account={account.provider}>
			<div className={styles.head}>
				{Mark === undefined ? null : <Mark kind={account.kind as KindName} name={account.name} size="24px" />}
				<Heading level={2} size={5}>
					{account.name}
				</Heading>
				{reading === null || reading.plan === null ? null : <span className={styles.plan}>{reading.plan}</span>}
			</div>
			{usage.kind !== "subscription" ? (
				<p className={styles.quiet}>{t(usage.kind)}</p>
			) : (
				<>
					{usage.failure === null ? null : (
						<output className={styles.problem}>
							{reading === null ? t(usage.failure) : t("earlier", t(usage.failure), clock(usage.at))}
						</output>
					)}
					{reading === null ? null : <Limits now={now} reading={reading} />}
					{reading === null || usage.failure !== null ? null : (
						<p className={styles.updated}>{t("updated", clock(usage.at))}</p>
					)}
				</>
			)}
		</section>
	);
}

function Limits({ reading, now }: { readonly reading: Reading; readonly now: number }) {
	const { t, locale } = useMessages(messages);
	const { limits, credits, resets } = reading;
	const first = tightest(limits);
	const facts: (readonly [string, string])[] = [];
	if (credits !== null) {
		const amount =
			credits === "unlimited"
				? t("unlimited")
				: new Intl.NumberFormat(locale, { maximumFractionDigits: 0 }).format(credits);
		facts.push([t("credits"), amount]);
	}
	if (resets !== null && resets > 0) facts.push([t("resetsLeft"), String(resets)]);
	return (
		<>
			{first === undefined ? (
				<p className={styles.quiet}>{t("noLimits")}</p>
			) : (
				<LimitBar large limit={first} now={now} />
			)}
			{limits
				.filter((limit) => limit !== first)
				.map((limit) => (
					<LimitBar key={`${limit.seconds} ${limit.covers}`} limit={limit} now={now} />
				))}
			{facts.length === 0 ? null : (
				<dl className={styles.facts}>
					{facts.map(([name, value]) => (
						<div key={name}>
							<dt>{name}</dt>
							<dd>{value}</dd>
						</div>
					))}
				</dl>
			)}
		</>
	);
}

function LimitBar({
	limit,
	now,
	large = false,
}: {
	readonly limit: Limit;
	readonly now: number;
	readonly large?: boolean;
}) {
	const { t, locale } = useMessages(messages);
	const { seconds, covers, used, resetsAt } = limit;
	const hours = seconds === null ? null : Math.round(seconds / 3600);
	const period =
		hours === null
			? t("limit")
			: hours === 168
				? t("weekly")
				: hours < 48
					? t("hours", hours)
					: t("days", Math.round(hours / 24));
	const name = covers === null ? period : t("only", period, covers);
	const passed = passedOf(limit, now);
	const amount = percentOf(used, locale);
	return (
		<Meter.Root
			aria-valuetext={t("used", amount)}
			className={large ? `${styles.limit} ${styles.large}` : styles.limit}
			semantic={levelOf(used)}
			value={Math.min(100, Math.max(0, used))}
		>
			<div className={styles.line}>
				<Meter.Label>{name}</Meter.Label>
				<span className={styles.used}>
					<strong>{amount}</strong> {t("usedWord")}
				</span>
			</div>
			<div className={styles.bar}>
				<Meter.Track className={styles.track}>
					<Meter.Indicator className={styles.fill} />
				</Meter.Track>
				{passed === null ? null : (
					<span aria-hidden className={styles.mark} style={{ insetInlineStart: `${passed}%` }} />
				)}
			</div>
			<div className={styles.line}>
				{resetsAt === null ? null : (
					<span className={styles.quiet} title={dateOf(resetsAt, locale)}>
						{resetsAt <= now
							? t("resetDue")
							: t("resets", waitOf(resetsAt - now, locale), dateOf(resetsAt, locale))}
					</span>
				)}
				{passed === null ? null : (
					<span className={used > passed ? styles.fast : styles.quiet}>
						{t(used > passed ? "ahead" : "within", percentOf(Math.round(passed), locale))}
					</span>
				)}
			</div>
		</Meter.Root>
	);
}
