// The usage button: a ring as full as the fullest limit of any subscription, in its warning colour near the end. A press
// opens the subscriptions over it, with a link to the Usage app.

import { IconButton, Meter, Text, Tooltip } from "@earendil-works/elanor-react";
import type { KindName } from "@earendil-works/pi-roam/v1";
import { homePath, Popover, useComponent, useLinkHref, useMessages } from "@earendil-works/pi-roam/v1/web";
import { ProviderMark } from "@earendil-works/pi-roam/v1/web/providers";
import { levelOf, percentOf, tightest, useNow, waitOf } from "./format.ts";
import { messages } from "./messages.ts";
import { type Account, type Limit, UsageApp } from "./own.ts";
import styles from "./usage-button.module.css";
import { useUsage } from "./use-usage.ts";

/** A subscription's limit nearest its end; none without a reading. */
const fullest = ({ usage }: Account): Limit | undefined =>
	usage.kind === "subscription" && usage.reading !== null ? tightest(usage.reading.limits) : undefined;

export function UsageButton({ side }: { readonly side: "top" | "inline-end" }) {
	const { t, locale } = useMessages(messages);
	const href = useLinkHref();
	const { accounts, error } = useUsage(true);
	const subscriptions = accounts?.filter(({ usage }) => usage.kind === "subscription") ?? [];
	const most = tightest(subscriptions.flatMap((account) => fullest(account) ?? []));
	const label = most === undefined ? t("app") : `${t("app")}: ${t("used", percentOf(Math.round(most.used), locale))}`;
	return (
		<Popover.Root>
			<Tooltip.Root>
				<Tooltip.Trigger
					render={
						<Popover.Trigger
							render={
								<IconButton aria-label={label} data-usage-button="" density="compact">
									<Ring used={most?.used ?? 0} />
								</IconButton>
							}
						/>
					}
				/>
				<Tooltip.Portal>
					<Tooltip.Positioner side={side}>
						<Tooltip.Popup>{label}</Tooltip.Popup>
					</Tooltip.Positioner>
				</Tooltip.Portal>
			</Tooltip.Root>
			<Popover.Portal>
				<Popover.Positioner align="end" side={side}>
					<Popover.Popup aria-label={t("app")}>
						<div className={styles.panel}>
							{subscriptions.length > 0 ? (
								subscriptions.map((account) => <Row account={account} key={account.provider} />)
							) : (
								<Text>{error ?? t(accounts === undefined ? "loading" : "noSubscription")}</Text>
							)}
							<a className={styles.more} href={href(homePath([], UsageApp))}>
								{t("details")}
							</a>
						</div>
					</Popover.Popup>
				</Popover.Positioner>
			</Popover.Portal>
		</Popover.Root>
	);
}

function Row({ account }: { readonly account: Account }) {
	const { t, locale } = useMessages(messages);
	const Mark = useComponent(ProviderMark);
	const now = useNow();
	const limit = fullest(account);
	const failure = account.usage.kind === "subscription" ? account.usage.failure : null;
	return (
		<div className={styles.row}>
			<div className={styles.line}>
				{Mark === undefined ? null : <Mark kind={account.kind as KindName} name={account.name} size="16px" />}
				<span className={styles.name}>{account.name}</span>
				{limit === undefined ? null : <strong>{percentOf(limit.used, locale)}</strong>}
			</div>
			{limit === undefined ? null : (
				<Meter.Root
					aria-label={account.name}
					aria-valuetext={t("used", percentOf(limit.used, locale))}
					semantic={levelOf(limit.used)}
					value={Math.min(100, Math.max(0, limit.used))}
				>
					<Meter.Track className={styles.track}>
						<Meter.Indicator />
					</Meter.Track>
				</Meter.Root>
			)}
			<div className={styles.quiet}>
				{failure !== null
					? t(failure)
					: limit === undefined
						? t("noLimits")
						: limit.resetsAt === null
							? null
							: limit.resetsAt <= now
								? t("resetDue")
								: t("resetsShort", waitOf(limit.resetsAt - now, locale))}
			</div>
		</div>
	);
}

/** A ring filled clockwise from the top to `used` percent; a little shows from the first use on. */
function Ring({ used }: { readonly used: number }) {
	const share = used <= 0 ? 0 : Math.min(100, Math.max(5, used));
	return (
		<svg
			aria-hidden="true"
			className={styles.ring}
			data-level={levelOf(used)}
			height={20}
			viewBox="0 0 20 20"
			width={20}
		>
			<circle className={styles.rest} cx="10" cy="10" r="6.75" />
			{share === 0 ? null : (
				<circle
					className={styles.arc}
					cx="10"
					cy="10"
					pathLength={100}
					r="6.75"
					strokeDasharray={`${share} 100`}
					transform="rotate(-90 10 10)"
				/>
			)}
		</svg>
	);
}
