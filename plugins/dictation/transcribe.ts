// A recording to text: ffmpeg makes it 16 kHz mono, a silence check keeps Whisper from inventing words, whisper-cli
// writes it down. One recording at a time (they share the GPU). Everything is in a private temporary folder that is
// removed whatever happens.

import { execFile } from "node:child_process";
import { access, mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { homedir, tmpdir } from "node:os";
import { join } from "node:path";
import { promisify } from "node:util";
import { SECONDS_MAX, type Transcribed } from "./own.ts";

const run = promisify(execFile);

/** The containers browsers record in. No playlist format: one could name other files of this machine. */
const FORMATS = "matroska,webm,ogg,mov,mp4,m4a,3gp,3g2,mj2,wav";

/** The loudest 50 ms of a recording with speech is above this (RMS, full scale 1): about -54 dB. */
const SPEECH_RMS = 0.002;

/** How long one program may run. */
const TIMEOUT_MS = 5 * 60_000;

/** Where `setup.sh` put the engine and its model. */
function engine() {
	const folder = process.env.PI_DICTATION_DIR ?? join(homedir(), ".local/share/pi-dictation");
	return {
		program: join(folder, "bin/whisper-cli"),
		libraries: join(folder, "lib"),
		model: join(folder, "models/ggml-large-v3-turbo-q5_0.bin"),
	};
}

let last: Promise<void> = Promise.resolve();

/** The words in `recording`, in the language spoken; waits for the recordings before it. `signal` ends the work. */
export function transcribe(recording: Uint8Array, signal: AbortSignal | undefined): Promise<Transcribed> {
	const turn = last.then(() => transcribeNow(recording, signal));
	// Keep completion only, not the previous transcript or a child process error.
	last = turn.then(
		() => undefined,
		() => undefined,
	);
	return turn;
}

async function transcribeNow(recording: Uint8Array, signal: AbortSignal | undefined): Promise<Transcribed> {
	signal?.throwIfAborted();
	const { program, libraries, model } = engine();
	try {
		await Promise.all([access(program), access(model)]);
	} catch {
		return { kind: "failed", why: "missing" };
	}
	const options = {
		timeout: TIMEOUT_MS,
		maxBuffer: 4 * 1024 * 1024,
		killSignal: "SIGKILL",
		...(signal === undefined ? {} : { signal }),
	} as const;
	const folder = await mkdtemp(join(tmpdir(), "pi-dictation-"));
	try {
		const source = join(folder, "recording");
		const pcm = join(folder, "speech.raw");
		const wav = join(folder, "speech.wav");
		await writeFile(source, recording, { mode: 0o600 });
		const input = ["-nostdin", "-v", "error", "-protocol_whitelist", "file", "-format_whitelist", FORMATS];
		const mono = ["-ac", "1", "-ar", "16000", "-t", String(SECONDS_MAX)];
		await run(
			"ffmpeg",
			[...input, "-i", source, "-vn", ...mono, "-f", "s16le", pcm, "-vn", ...mono, "-f", "wav", wav],
			options,
		);
		if (loudest(await readFile(pcm)) < SPEECH_RMS) return { kind: "silence" };
		const { stdout } = await run(program, ["-m", model, "-f", wav, "-l", "auto", "-nt", "-np", "-sns", "-t", "8"], {
			...options,
			env: { ...process.env, LD_LIBRARY_PATH: libraries },
		});
		const text = wordsOf(stdout);
		return text === "" ? { kind: "silence" } : { kind: "text", text };
	} finally {
		await rm(folder, { recursive: true, force: true });
	}
}

/** The RMS (full scale 1) of the loudest 50 ms of `pcm`, 16-bit little-endian samples at 16 kHz. */
export function loudest(pcm: Buffer): number {
	const window = 800 * 2;
	let most = 0;
	for (let from = 0; from + 2 <= pcm.length; from += window) {
		const to = Math.min(from + window, pcm.length - 1);
		let sum = 0;
		let count = 0;
		for (let at = from; at < to; at += 2) {
			const sample = pcm.readInt16LE(at) / 32768;
			sum += sample * sample;
			count += 1;
		}
		if (count > 0) most = Math.max(most, Math.sqrt(sum / count));
	}
	return most;
}

/** What whisper-cli printed as one line: its segments bring their own leading space where the language has one. */
export function wordsOf(output: string): string {
	const text = output.replace(/\r?\n/g, "").replace(/\s+/g, " ").trim();
	return /[\p{L}\p{N}]/u.test(text) ? text : "";
}
