// The microphone, as the button uses it: one recording, stopped into its bytes or dropped.

/** Why no recording began. */
export type MicFailure = "denied" | "noMic" | "insecure" | "failed";

/** A recording under way. */
export type Recording = {
	/** Ends it, lets the microphone go and answers what was recorded. */
	readonly stop: () => Promise<Blob>;
	/** Ends it and lets the microphone go, keeping nothing. */
	readonly drop: () => void;
	/** How loud the microphone is right now: 0 (a quiet room) to 1 (loud speech). */
	readonly level: () => number;
};

/** Asks for the microphone and records from it; rejects as `getUserMedia` does (`micFailure` says why). */
export async function record(): Promise<Recording> {
	const stream = await navigator.mediaDevices.getUserMedia({
		audio: { echoCancellation: true, noiseSuppression: true, autoGainControl: true },
	});
	const meter = meterOf(stream);
	const release = () => {
		meter.close();
		for (const track of stream.getTracks()) track.stop();
	};
	try {
		const recorder = new MediaRecorder(stream, { audioBitsPerSecond: 48_000 });
		const chunks: Blob[] = [];
		recorder.addEventListener("dataavailable", (event) => chunks.push(event.data));
		// It also stops by itself when the microphone is unplugged.
		const stopped = new Promise<void>((resolve) => {
			recorder.addEventListener("stop", () => resolve(), { once: true });
		});
		recorder.start();
		const end = () => {
			if (recorder.state !== "inactive") recorder.stop();
		};
		return {
			stop: async () => {
				end();
				await stopped;
				release();
				return new Blob(chunks, { type: recorder.mimeType });
			},
			drop: () => {
				end();
				release();
			},
			level: meter.level,
		};
	} catch (error) {
		release();
		throw error;
	}
}

/** Listens to `stream` for its loudness only. A meter that can't start stays at 0: the recording doesn't need it. */
function meterOf(stream: MediaStream): { readonly level: () => number; readonly close: () => void } {
	try {
		const audio = new AudioContext();
		const analyser = audio.createAnalyser();
		analyser.fftSize = 2048;
		audio.createMediaStreamSource(stream).connect(analyser);
		const samples = new Float32Array(analyser.fftSize);
		return {
			level: () => {
				analyser.getFloatTimeDomainData(samples);
				return loudness(samples);
			},
			close: () => void audio.close().catch(() => {}),
		};
	} catch {
		return { level: () => 0, close: () => {} };
	}
}

/** The range shown (dB, full scale 0): a quiet room is below the first, loud speech at the second. */
const QUIET_DB = -50;
const LOUD_DB = -14;

/** How loud `samples` (full scale 1) are, from 0 to 1, even steps sounding even. */
export function loudness(samples: Float32Array): number {
	let sum = 0;
	for (const sample of samples) sum += sample * sample;
	const db = 10 * Math.log10(sum / Math.max(1, samples.length) + 1e-12);
	return Math.min(1, Math.max(0, (db - QUIET_DB) / (LOUD_DB - QUIET_DB)));
}

/** Whether this page may ask for a microphone at all: browsers offer none on plain HTTP. */
export function canRecord(): boolean {
	return navigator.mediaDevices?.getUserMedia !== undefined && typeof MediaRecorder !== "undefined";
}

/** Why `record` rejected with `error`. */
export function micFailure(error: unknown): MicFailure {
	const name = error instanceof Error || error instanceof DOMException ? error.name : "";
	if (name === "NotAllowedError" || name === "SecurityError") return "denied";
	if (name === "NotFoundError" || name === "OverconstrainedError") return "noMic";
	return "failed";
}
