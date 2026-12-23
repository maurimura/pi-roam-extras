// The microphone beside Send: a press records, the next one puts the words at the caret for the person to edit. While it
// records, Send finishes it, puts the words in and sends the message, through the message box's own submit.

import { Composer, IconButton } from "@earendil-works/elanor-react";
import { PAGE_SIGN_IN_STORAGE } from "@earendil-works/pi-roam/v1";
import { type Command, Popover, useKeyMatch, useMe, useMessages, usePopup } from "@earendil-works/pi-roam/v1/web";
import type { ComposerButtonProps } from "@earendil-works/pi-roam/v1/web/transcript";
import { useCallback, useEffect, useRef, useState } from "react";
import styles from "./dictate.module.css";
import { messages } from "./messages.ts";
import { SECONDS_MAX, TRANSCRIBE_PATH, type Transcribed } from "./own.ts";
import { canRecord, type MicFailure, micFailure, type Recording, record } from "./recorder.ts";
import { Waveform } from "./waveform.tsx";

type Phase = "idle" | "starting" | "recording" | "working";
type Problem = MicFailure | "silence" | "missing";

/** The message box's Send, by its id: `useKeyMatch` answers the keys the person set for it (Enter by default). */
const SEND: Command = { id: "pi.transcript.send", title: messages.message("send"), keys: ["enter"] };

/** The composer's dictation button. */
export function Dictate(props: ComposerButtonProps) {
	const me = useMe();
	return me?.kind === "person" && me.owner ? <OwnerDictate {...props} /> : null;
}

function OwnerDictate({ insert, focus }: ComposerButtonProps) {
	const { t } = useMessages(messages);
	const composer = Composer.useActions();
	const [level, setLevel] = useState<() => number>(() => () => 0);
	const [phase, setPhase] = useState<Phase>("idle");
	const [seconds, setSeconds] = useState(0);
	const [problem, setProblem] = useState<Problem>("failed");
	const popup = usePopup();
	const { onOpenChange } = popup;
	const anchor = useRef<HTMLSpanElement>(null);
	const recording = useRef<Recording | undefined>(undefined);
	// Ends with the composer: a recording is dropped then, and an answer still out is not waited for.
	const life = useRef<AbortController | undefined>(undefined);
	useEffect(() => {
		const controller = new AbortController();
		life.current = controller;
		return () => {
			controller.abort();
			recording.current?.drop();
			recording.current = undefined;
		};
	}, []);

	const fail = (why: Problem) => {
		setProblem(why);
		setPhase("idle");
		onOpenChange(true);
	};

	const start = async () => {
		const signal = life.current?.signal;
		onOpenChange(false);
		if (!canRecord()) return fail(window.isSecureContext ? "failed" : "insecure");
		setPhase("starting");
		try {
			const begun = await record();
			// The composer went while the person was being asked.
			if (signal?.aborted !== false) return begun.drop();
			recording.current = begun;
			setLevel(() => begun.level);
			setSeconds(0);
			setPhase("recording");
		} catch (error) {
			if (signal?.aborted === true) return;
			fail(micFailure(error));
		}
	};

	// What happens to the words once they are there; a press of Send's key while they are on their way changes it.
	const then = useRef<"edit" | "send">("edit");
	const finish = async (next: "edit" | "send") => {
		const signal = life.current?.signal;
		const ended = recording.current;
		if (ended === undefined || signal === undefined) return;
		recording.current = undefined;
		then.current = next;
		setPhase("working");
		try {
			const body = await ended.stop();
			// Pi sets no cookies: a request of the page's own carries its sign-in itself, as the sign-in plugin's do.
			const headers = { Authorization: `Bearer ${sessionStorage.getItem(PAGE_SIGN_IN_STORAGE) ?? ""}` };
			const response = await fetch(TRANSCRIBE_PATH, {
				method: "POST",
				headers,
				body,
				signal,
				mode: "same-origin",
				redirect: "error",
			});
			if (!response.ok) throw new Error(`dictation: the server answered ${response.status}`);
			const answer = (await response.json()) as Transcribed;
			if (signal.aborted) return;
			if (answer.kind !== "text") return fail(answer.kind === "silence" ? "silence" : answer.why);
			setPhase("idle");
			insert(answer.text);
			focus();
			// With whatever else is in the message; what the message box won't send yet stays in it.
			if (then.current === "send") composer.submit();
		} catch {
			// A JSON parse error can include the response text. Never report it.
			if (signal.aborted) return;
			fail("failed");
		}
	};

	const finishing = useRef(finish);
	useEffect(() => {
		finishing.current = finish;
	});
	// Send's key does what Send does, from the message box or with the focus nowhere (the microphone's press takes none).
	// Heard before the message box, which would send what is written so far without the words.
	const isSend = useKeyMatch(SEND);
	useEffect(() => {
		if (phase !== "recording" && phase !== "working") return;
		const pressed = (event: KeyboardEvent) => {
			if (event.isComposing || event.repeat || !isSend(event)) return;
			// On a touch screen the message box's Enter adds a line.
			if (window.matchMedia("(pointer: coarse)").matches) return;
			const target = event.target instanceof Element ? event.target : document.body;
			const field = anchor.current?.closest("[data-composer-field]");
			const message = target.closest("[data-message]");
			const here = target === document.body || (message !== null && field?.contains(message) === true);
			// An open list at the caret takes Enter first.
			if (!here || message?.hasAttribute("data-popup-open") === true) return;
			event.preventDefault();
			event.stopPropagation();
			if (phase === "recording") void finishing.current("send");
			else then.current = "send";
		};
		window.addEventListener("keydown", pressed, { capture: true });
		return () => window.removeEventListener("keydown", pressed, { capture: true });
	}, [phase, isSend]);
	const tick = useCallback((since: number) => {
		const passed = Math.floor((Date.now() - since) / 1000);
		setSeconds(passed);
		if (passed >= SECONDS_MAX) void finishing.current("edit");
	}, []);
	useEffect(() => {
		if (phase !== "recording") return;
		const since = Date.now();
		const timer = setInterval(() => tick(since), 250);
		return () => clearInterval(timer);
	}, [phase, tick]);

	const on = phase === "recording";
	const label = t(on ? "stop" : phase === "working" ? "working" : "start");
	return (
		<span className={on || phase === "working" ? `${styles.root} ${styles.busy}` : styles.root} ref={anchor}>
			{on && (
				<>
					<Waveform level={level} />
					<span className={styles.time} data-dictation-time="">
						{Math.floor(seconds / 60)}:{String(seconds % 60).padStart(2, "0")}
					</span>
				</>
			)}
			{phase === "working" && <output>{label}</output>}
			<IconButton
				aria-label={label}
				disabled={phase === "starting" || phase === "working"}
				hierarchy="tertiary"
				onClick={() => void (on ? finish("edit") : start())}
				semantic={on ? "negative" : "neutral"}
				title={label}
			>
				{on ? <Stop /> : <Microphone />}
			</IconButton>
			{on && (
				<IconButton
					aria-label={t("send")}
					density="default"
					hierarchy="tertiary"
					onClick={() => void finish("send")}
					semantic="information"
					title={t("send")}
				>
					<Arrow />
				</IconButton>
			)}
			<Popover.Root popup={popup}>
				<Popover.Portal>
					<Popover.Positioner anchor={anchor} side="top">
						<Popover.Popup finalFocus={false} initialFocus={false}>
							<div role="alert" style={{ maxInlineSize: 280 }}>
								{t(problem)}
							</div>
						</Popover.Popup>
					</Popover.Positioner>
				</Popover.Portal>
			</Popover.Root>
		</span>
	);
}

/** The icons' size, as Pi's are (`/v1/web` has none of the three). */
const ICON = {
	inlineSize: "var(--semantic-dimension-size-icon)",
	blockSize: "var(--semantic-dimension-size-icon)",
};

function Microphone() {
	return (
		<svg
			aria-hidden="true"
			fill="none"
			stroke="currentColor"
			strokeLinecap="round"
			strokeWidth="1.8"
			style={ICON}
			viewBox="0 0 24 24"
		>
			<rect height="11" rx="3" width="6" x="9" y="3" />
			<path d="M5.5 11.5a6.5 6.5 0 0 0 13 0M12 18v3" />
		</svg>
	);
}

function Stop() {
	return (
		<svg aria-hidden="true" fill="currentColor" style={ICON} viewBox="0 0 24 24">
			<rect height="12" rx="2" width="12" x="6" y="6" />
		</svg>
	);
}

function Arrow() {
	return (
		<svg
			aria-hidden="true"
			fill="none"
			stroke="currentColor"
			strokeLinecap="round"
			strokeLinejoin="round"
			strokeWidth="2"
			style={ICON}
			viewBox="0 0 24 24"
		>
			<path d="M12 19V5M6 11l6-6 6 6" />
		</svg>
	);
}
