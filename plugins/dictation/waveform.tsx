// The voice as it comes in: a row of bars moving left, each as tall as the microphone was loud; dots while it hears
// nothing. It writes the bars itself, so a recording renders no React component many times a second.

import { useEffect, useRef } from "react";
import styles from "./dictate.module.css";

const BARS = 20;
const STEP_MS = 70;

/** The last moments of `level` (0 to 1), as bars. */
export function Waveform({ level }: { readonly level: () => number }) {
	const row = useRef<HTMLSpanElement>(null);
	useEffect(() => {
		const heights: number[] = Array.from({ length: BARS }, () => 0);
		const timer = setInterval(() => {
			heights.shift();
			heights.push(level());
			const bars = row.current?.children ?? [];
			for (const [at, bar] of [...bars].entries()) {
				(bar as HTMLElement).style.blockSize = `${Math.round(2 + (heights[at] ?? 0) * 18)}px`;
			}
		}, STEP_MS);
		return () => clearInterval(timer);
	}, [level]);
	return (
		<span aria-hidden="true" className={styles.wave} data-dictation-wave="" ref={row}>
			{Array.from({ length: BARS }, (_, at) => (
				// biome-ignore lint/suspicious/noArrayIndexKey: the bars stay in place; only their heights change.
				<span className={styles.bar} key={at} />
			))}
		</span>
	);
}
