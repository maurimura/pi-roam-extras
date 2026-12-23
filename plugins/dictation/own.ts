// What the page and the server share: the route, its limits and its answer.

import { dictationPlugin } from "./plugin.ts";

/** Where a recording is posted. */
export const TRANSCRIBE_PATH = dictationPlugin.route("transcribe");

/** The longest recording: the page stops there, and the server reads no further. */
export const SECONDS_MAX = 600;

/** The largest recording taken (bytes): far above ten minutes of speech at the page's bit rate. */
export const BYTES_MAX = 32 * 1024 * 1024;

/** What became of a recording: its words, nothing heard in it, or why it has none. */
export type Transcribed =
	| { readonly kind: "text"; readonly text: string }
	| { readonly kind: "silence" }
	| { readonly kind: "failed"; readonly why: "missing" | "failed" };
