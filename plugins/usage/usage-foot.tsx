// The coding app's sidebar foot with a usage button before the things switch. Pi has no place for one more button there,
// only the whole foot to replace, so the rest is Pi's own (`plugins/coding/rail-foot-view.tsx`, as of 1.10.0) over the
// same model: the Pi mark, Collapse, Inbox, the things switch and Settings, with Pi's texts.

import { IconButton, type IconButtonProps, Sidebar, Tooltip } from "@earendil-works/elanor-react";
import { messages as codingMessages } from "@earendil-works/pi-roam/v1/coding";
import {
	DockToRightIcon,
	homePath,
	InboxIcon,
	PiMark,
	SettingsIcon,
	useLinkHref,
	useMe,
	useMessages,
} from "@earendil-works/pi-roam/v1/web";
import type { RailFootModel } from "@earendil-works/pi-roam/v1/web/coding";
import type { ReactElement, ReactNode } from "react";
import { UsageButton } from "./usage-button.tsx";
import styles from "./usage-foot.module.css";

type Side = "top" | "inline-end";

export function UsageFoot({ model }: { readonly model: RailFootModel }) {
	const { t } = useMessages(codingMessages);
	const href = useLinkHref();
	const me = useMe();
	const { frame, settings, inbox, things } = model;
	const compact = frame.kind === "sidebar" && frame.collapsed;
	const side = compact ? "inline-end" : "top";
	const mark = (
		<Tipped side={side} tip={t("home")}>
			<a aria-label={t("home")} className={styles.mark} data-coding-pi-mark="" href={href(homePath([]))}>
				<PiMark size={20} />
			</a>
		</Tipped>
	);
	const inboxButton =
		inbox === undefined ? null : (
			<FootButton
				aria-current={inbox.pressed ? "page" : undefined}
				aria-pressed={inbox.pressed}
				data-coding-inbox-entry=""
				label={inbox.label}
				onClick={inbox.toggle}
				side={side}
				tip={inbox.tip}
			>
				<span className={styles.glyph}>
					<InboxIcon />
					{inbox.waiting ? <span aria-hidden className={styles.dot} data-coding-inbox-badge="" /> : null}
				</span>
			</FootButton>
		);
	const gear =
		settings === undefined ? null : (
			<FootButton
				aria-pressed={settings.pressed}
				data-coding-pi-settings={settings.pressed ? "on" : "off"}
				label={t("settings")}
				onClick={settings.toggle}
				side={side}
			>
				<SettingsIcon />
			</FootButton>
		);
	const usage = me?.kind === "person" && me.owner ? <UsageButton key="usage" side={side} /> : null;
	const turn = TURN[things.shown];
	// The collapse control keeps its place among the children in both states, so it keeps the focus.
	return (
		<div
			className={`${styles.foot} ${frame.kind === "drawer" ? styles.drawer : compact ? styles.compact : styles.wide}`}
			data-coding-rail-foot=""
		>
			{compact ? null : mark}
			{compact ? inboxButton : null}
			{compact ? usage : null}
			{compact ? gear : null}
			{frame.kind === "sidebar" ? (
				<Sidebar.Trigger
					aria-expanded={!compact}
					aria-label={t(compact ? "expandRail" : "collapseRail")}
					// biome-ignore lint/a11y/useValidAriaValues: a disclosure says `aria-expanded`, not Elanor's toggle state.
					aria-pressed={undefined}
					className={styles.collapse}
					data-coding-rail-collapse=""
				>
					<DockToRightIcon aria-hidden="true" />
				</Sidebar.Trigger>
			) : null}
			{compact ? mark : null}
			{compact ? null : inboxButton}
			{compact ? null : usage}
			{compact ? null : (
				<FootButton
					data-coding-things-switch={things.shown}
					label={t(turn.label)}
					onClick={() => things.show(turn.next)}
					side="top"
				>
					<svg aria-hidden="true" fill="currentColor" height={20} viewBox="0 -960 960 960" width={20}>
						<path d={turn.icon} />
					</svg>
				</FootButton>
			)}
			{compact ? null : gear}
		</div>
	);
}

/** What a press of the things switch does from each state, and the state's icon: one, two or three layers. */
const TURN = {
	none: {
		next: "content",
		label: "showContent",
		icon: "M480 -216L144 -480L480 -744L816 -480ZM480 -308L698.9 -480L480 -652L261.1 -480Z",
	},
	content: {
		next: "all",
		label: "showAllThings",
		icon: "M480 -312L144 -576L480 -840L816 -576ZM480 -404L698.9 -576L480 -748L261.1 -576ZM480 -120L144 -384L202 -430L480 -211.6L758 -430L816 -384Z",
	},
	all: {
		next: "none",
		label: "hideThings",
		icon: "M480 -394L180 -630L480 -866L780 -630ZM480 -486L663.1 -630L480 -774L296.9 -630ZM480 -244L180 -480L238 -526L480 -335.6L722 -526L780 -480ZM480 -94L180 -330L238 -376L480 -185.6L722 -376L780 -330Z",
	},
} as const;

function FootButton({
	label,
	tip = label,
	side,
	children,
	...props
}: Omit<IconButtonProps, "children" | "density"> & {
	readonly label: string;
	readonly tip?: string;
	readonly side: Side;
	readonly children: ReactNode;
}) {
	return (
		<Tipped side={side} tip={tip}>
			<IconButton aria-label={label} density="compact" {...props}>
				{children}
			</IconButton>
		</Tipped>
	);
}

/** `children`, one control, with a tooltip. */
function Tipped({
	tip,
	side,
	children,
}: {
	readonly tip: string;
	readonly side: Side;
	readonly children: ReactElement;
}) {
	return (
		<Tooltip.Root>
			<Tooltip.Trigger render={children} />
			<Tooltip.Portal>
				<Tooltip.Positioner side={side}>
					<Tooltip.Popup data-coding-tip="">{tip}</Tooltip.Popup>
				</Tooltip.Positioner>
			</Tooltip.Portal>
		</Tooltip.Root>
	);
}
