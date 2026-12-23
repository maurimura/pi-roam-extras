// A real recording through the real engine, and the route's admission. The engine's tests are skipped without it.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { cpSync, existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { homedir, tmpdir } from "node:os";
import { basename, join } from "node:path";
import { it } from "node:test";
import { fileURLToPath } from "node:url";
import { BACKGROUND_CONTEXT as context } from "@earendil-works/pi-roam/v1";
import { SignIns } from "@earendil-works/pi-roam/v1/server/sign-in";
import { person as guest, owner, testServer } from "@earendil-works/pi-roam/v1/testing";
import { TRANSCRIBE_PATH } from "../own.ts";
import { loudest, transcribe, wordsOf } from "../transcribe.ts";

const SPEECH = fileURLToPath(new URL("speech.wav", import.meta.url));
const skip = !existsSync(join(homedir(), ".local/share/pi-dictation/bin/whisper-cli"));
const converted = (...args: string[]) =>
	execFileSync("ffmpeg", ["-v", "error", ...args, "pipe:1"], { maxBuffer: 1 << 26 });
const left = () => readdirSync(tmpdir()).filter((name) => name.startsWith("pi-dictation-"));

it("writes down a browser's WebM recording and keeps no file", { skip }, async () => {
	const webm = converted("-i", SPEECH, "-c:a", "libopus", "-f", "webm");
	const before = left();
	const answer = await transcribe(webm, undefined);
	assert.equal(answer.kind, "text");
	assert.match(answer.kind === "text" ? answer.text : "", /ask not what your country can do for you/);
	assert.deepEqual(left(), before);
});

it("hears nothing in silence, instead of Whisper's invented words", { skip }, async () => {
	const silence = converted(
		"-f",
		"lavfi",
		"-i",
		"anullsrc=r=48000:cl=mono",
		"-t",
		"3",
		"-c:a",
		"libopus",
		"-f",
		"webm",
	);
	assert.deepEqual(await transcribe(silence, undefined), { kind: "silence" });
});

it("refuses a playlist naming a file of this machine, and goes on with the next recording", { skip }, async () => {
	const playlist = Buffer.from(`ffconcat version 1.0\nfile '${SPEECH}'\n`);
	await assert.rejects(transcribe(playlist, undefined));
	assert.equal((await transcribe(readFileSync(SPEECH), undefined)).kind, "text");
});

it("joins segments and drops punctuation alone", () => {
	assert.equal(wordsOf("\n Hello there.\n How are you?\n"), "Hello there. How are you?");
	assert.equal(wordsOf("\n .\n"), "");
	assert.equal(loudest(Buffer.alloc(3200)), 0);
});

it("refuses strangers and signed-in guests, and keeps recordings out of error reports", async () => {
	// The sources alone: Pi's own plugins may be in this folder's `node_modules`, and no plugin lies in another.
	const root = join(mkdtempSync(join(tmpdir(), "dictation-test-")), "pi-dictation");
	const source = fileURLToPath(new URL("../", import.meta.url));
	cpSync(source, root, { recursive: true, filter: (path) => !["node_modules", "test"].includes(basename(path)) });
	const server = await testServer({ plugins: [root] }, context);
	try {
		const url = `http://127.0.0.1:${server.port}${TRANSCRIBE_PATH}`;
		const body = readFileSync(SPEECH);
		assert.equal((await fetch(url, { method: "POST", body })).status, 401);
		// A sign-in of the real sign-in plugin, sent as the page sends it.
		const post = async ({ person, name }: Awaited<ReturnType<typeof owner>>, recording: Buffer<ArrayBuffer>) => {
			const { token } = await server.host.root(async (ctx) => {
				const signIns = await ctx.get(SignIns, {});
				return await signIns.issue(
					{ person, name, provider: "test", subject: person, label: "test", kind: "browser" },
					ctx,
				);
			}, context);
			const headers = { authorization: `Bearer ${token}`, origin: `http://127.0.0.1:${server.port}` };
			return fetch(url, { method: "POST", body: recording, headers });
		};
		assert.equal((await post(await guest(server, { name: "Guest" }, context), body)).status, 403);
		const me = await owner(server, context);
		const invalid = await post(me, Buffer.from("not audio"));
		assert.equal(invalid.status, 200);
		assert.match(invalid.headers.get("cache-control") ?? "", /no-store/);
		assert.equal(((await invalid.json()) as { kind: string }).kind, "failed");
		if (!skip) {
			const response = await post(me, body);
			assert.equal(response.status, 200);
			assert.equal(((await response.json()) as { kind: string }).kind, "text");
		}
		assert.deepEqual(server.errors, []);
	} finally {
		await server.close(context);
		rmSync(join(root, ".."), { recursive: true });
	}
});
