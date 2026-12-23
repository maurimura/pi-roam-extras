// The button on page stand-ins, with a microphone and a server the test plays.
import assert from "node:assert/strict";
import { afterEach, beforeEach, it } from "node:test";
import { BACKGROUND_CONTEXT as context, PAGE_SIGN_IN_STORAGE } from "@earendil-works/pi-roam/v1";
import { ids } from "@earendil-works/pi-roam/v1/testing";
import { insertText, type PageStandIns, pageStandIns } from "@earendil-works/pi-roam/v1/testing/page";
import { Composer } from "@earendil-works/pi-roam/v1/web/transcript";
import { waitFor } from "@testing-library/dom";
import type { Transcribed } from "../own.ts";
import { loudness } from "../recorder.ts";
import dictationWeb from "../web.tsx";

class FakeRecorder {
	state = "inactive";
	mimeType = "audio/webm";
	#heard = new Map<string, (event: { data: Blob }) => void>();
	addEventListener(type: string, listener: (event: { data: Blob }) => void) {
		this.#heard.set(type, listener);
	}
	start() {
		this.state = "recording";
	}
	stop() {
		this.state = "inactive";
		queueMicrotask(() => {
			for (const type of ["dataavailable", "stop"]) this.#heard.get(type)?.({ data: new Blob(["sound"]) });
		});
	}
}

const pi = ids.workspace("pi");
let page: PageStandIns;
let sent: unknown[];
let released: number;
let posted: number;
let answer: Transcribed;
let refuse: string | undefined;
/** What the server waits for before it answers. */
let answering: Promise<void>;
const realFetch = globalThis.fetch;

beforeEach(async () => {
	sent = [];
	released = 0;
	posted = 0;
	answer = { kind: "text", text: "hello there" };
	refuse = undefined;
	answering = Promise.resolve();
	page = await pageStandIns(
		{
			as: { person: ids.person("anna"), name: "Anna", owner: true },
			tree: { workspace: pi, kind: ids.kind("pi.things.pi"), name: "Root", things: [] },
			serve: [],
			builtIns: ["things", "transcript", "mentions", "preferences"],
			facets: [{ name: "m.dictation", facet: dictationWeb }],
		},
		context,
	);
	sessionStorage.setItem(PAGE_SIGN_IN_STORAGE, "id.secret");
	Object.defineProperty(navigator, "mediaDevices", {
		configurable: true,
		value: {
			getUserMedia: async () => {
				if (refuse !== undefined) throw new DOMException("no", refuse);
				const stop = () => {
					released += 1;
				};
				return { getTracks: () => [{ stop }] };
			},
		},
	});
	Object.assign(globalThis, {
		MediaRecorder: FakeRecorder,
		// Refuses a request without the page's sign-in, as the server does: Pi has no cookie to fall back on.
		fetch: async (_url: string, init: RequestInit) => {
			assert.equal(init.mode, "same-origin");
			assert.equal(init.redirect, "error");
			posted += 1;
			if (new Headers(init.headers).get("authorization") !== "Bearer id.secret") {
				return new Response(null, { status: 401 });
			}
			await answering;
			return Response.json(answer);
		},
	});
	page.render(
		<Composer
			draft="test"
			send={async (parts) => {
				sent.push(parts);
			}}
			where={{ workspace: pi }}
		/>,
	);
});
afterEach(async () => {
	globalThis.fetch = realFetch;
	await page.close(context);
});

const press = async (name: string) => page.user.click(await page.screen.findByRole("button", { name }));

const written = () => document.querySelector("[data-message]")?.textContent?.trim();

it("records, then writes the words without sending, and lets the microphone go", async () => {
	await press("Dictate");
	assert.ok(document.querySelector("[data-dictation-wave]") !== null);
	await press("Stop and insert the text");
	await waitFor(() => assert.equal(written(), "hello there"));
	assert.equal(released, 1);
	assert.deepEqual(sent, []);
	await page.screen.findByRole("button", { name: "Dictate" });
	assert.deepEqual(page.errors, []);
});

it("finishes and sends with Send, once, leaving the message box empty", async () => {
	await press("Dictate");
	await press("Stop and send");
	await waitFor(() => assert.equal(sent.length, 1));
	assert.match(JSON.stringify(sent[0]), /hello there/);
	await waitFor(() => assert.equal(written(), ""));
	assert.equal(posted, 1);
	assert.equal(released, 1);
	assert.deepEqual(page.errors, []);
});

it("finishes and sends with Enter in the message box, with what was typed before, as one message", async () => {
	const box = await page.screen.findByRole("textbox");
	await page.user.click(box);
	insertText(box, "Note:");
	await press("Dictate");
	await page.screen.findByRole("button", { name: "Stop and send" });
	await page.user.keyboard("{Enter}");
	await waitFor(() => assert.equal(sent.length, 1));
	assert.match(JSON.stringify(sent[0]), /Note: hello there/);
	assert.equal(posted, 1);
	assert.deepEqual(page.errors, []);
});

it("finishes and sends with Enter while nothing has the focus", async () => {
	await press("Dictate");
	await page.screen.findByRole("button", { name: "Stop and send" });
	(document.activeElement as HTMLElement | null)?.blur();
	await page.user.keyboard("{Enter}");
	await waitFor(() => assert.equal(sent.length, 1));
});

it("sends once when Enter comes while the words are on their way", async () => {
	const { promise, resolve } = Promise.withResolvers<void>();
	answering = promise;
	await press("Dictate");
	await press("Stop and insert the text");
	await page.screen.findByRole("button", { name: "Transcribing…" });
	await page.user.keyboard("{Enter}{Enter}");
	assert.deepEqual(sent, []);
	resolve();
	await waitFor(() => assert.equal(sent.length, 1));
	assert.match(JSON.stringify(sent[0]), /hello there/);
});

it("says that nothing was heard, writing and sending nothing", async () => {
	answer = { kind: "silence" };
	await press("Dictate");
	await press("Stop and send");
	await page.screen.findByText(/Nothing was heard/);
	assert.equal(written(), "");
	assert.deepEqual(sent, []);
});

it("says that the microphone is blocked", async () => {
	refuse = "NotAllowedError";
	await press("Dictate");
	await page.screen.findByText(/microphone is blocked/);
	assert.equal(posted, 0);
});

it("drops the recording when the message box goes", async () => {
	await press("Dictate");
	await page.screen.findByRole("button", { name: "Stop and insert the text" });
	page.render(<p>elsewhere</p>);
	await waitFor(() => assert.equal(released, 1));
	assert.equal(posted, 0);
});

it("shows a quiet room flat, speech in between and loud speech full", () => {
	const at = (amplitude: number) => loudness(new Float32Array(2048).fill(amplitude));
	assert.equal(at(0), 0);
	assert.equal(at(0.002), 0);
	assert.ok(at(0.03) > 0.3 && at(0.03) < 0.8);
	assert.equal(at(0.5), 1);
});
