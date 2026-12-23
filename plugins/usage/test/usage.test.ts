// The providers' answers as limits, when they are asked, and who may read them.
import assert from "node:assert/strict";
import { cpSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, join } from "node:path";
import { it } from "node:test";
import { fileURLToPath } from "node:url";
import { BACKGROUND_CONTEXT as context, isChordError, type PiRoamPrincipal } from "@earendil-works/pi-roam/v1";
import { owner, person, testServer } from "@earendil-works/pi-roam/v1/testing";
import { Usage } from "../own.ts";
import { Readings } from "../readings.ts";
import { readClaude, readCodex } from "../sources.ts";

// Synthetic examples in the providers’ response formats.
const CLAUDE = {
	five_hour: null,
	seven_day: { utilization: 33, resets_at: "2030-01-01T00:00:00+00:00" },
	limits: [
		{ group: "weekly", percent: 8, percent_precise: 7.5, resets_at: "2030-01-01T00:00:00+00:00", scope: null },
		{ group: "weekly", percent: 0, resets_at: null, scope: { model: { display_name: "Example" }, surface: null } },
	],
};
const CODEX = {
	plan_type: "test-plan",
	rate_limit: {
		primary_window: { used_percent: 42, limit_window_seconds: 604800, reset_at: 1893456000 },
		secondary_window: null,
	},
	code_review_rate_limit: null,
	additional_rate_limits: null,
	credits: { has_credits: true, unlimited: false, balance: "12345.0000000000" },
	rate_limit_reset_credits: { available_count: 3 },
};
const WEEK = 604800;

it("reads Claude's limits, the older fields where there is no list, and refuses anything else", () => {
	const resetsAt = Date.UTC(2030, 0, 1);
	assert.deepEqual(readClaude(CLAUDE).limits, [
		{ seconds: WEEK, covers: null, used: 7.5, resetsAt },
		{ seconds: WEEK, covers: "Example", used: 0, resetsAt: null },
	]);
	const { limits: _limits, ...older } = CLAUDE;
	assert.deepEqual(readClaude(older).limits, [{ seconds: WEEK, covers: null, used: 33, resetsAt }]);
	assert.throws(() => readClaude({ error: "no" }));
});

it("reads Codex's windows, plan, credits and resets, and refuses anything else", () => {
	assert.deepEqual(readCodex(CODEX), {
		plan: "test-plan",
		limits: [{ seconds: WEEK, covers: null, used: 42, resetsAt: 1893456000000 }],
		credits: 12345,
		resets: 3,
	});
	assert.throws(() => readCodex([]));
});

it("asks once for callers close together, and keeps the last numbers when a later request fails", async (t) => {
	t.mock.timers.enable({ apis: ["Date"], now: 1_000_000 });
	let asked = 0;
	let status = 200;
	const readings = new Readings(async (_url, init) => {
		asked += 1;
		assert.equal(new Headers(init?.headers).get("authorization"), "Bearer secret");
		assert.equal(init?.redirect, "error");
		return Response.json(CLAUDE, { status });
	});
	const read = (fresh: boolean) => readings.of("p", "anthropic", fresh, async () => "secret");
	const [first] = await Promise.all([read(false), read(true)]);
	await read(true);
	assert.equal(asked, 1);
	t.mock.timers.tick(11_000);
	await read(false);
	assert.equal(asked, 1);
	status = 429;
	const later = await read(true);
	assert.equal(asked, 2);
	assert.equal(later.failure, "busy");
	assert.deepEqual(later.reading, first.reading);
	assert.equal(later.at, first.at);
	t.mock.timers.tick(61_000);
	status = 401;
	assert.equal((await read(false)).failure, "signIn");
});

it("answers owners only", async () => {
	const root = join(mkdtempSync(join(tmpdir(), "usage-test-")), "pi-usage");
	const source = fileURLToPath(new URL("../", import.meta.url));
	cpSync(source, root, { recursive: true, filter: (path) => !["node_modules", "test"].includes(basename(path)) });
	const server = await testServer({ plugins: [root] }, context);
	try {
		const read = (principal: PiRoamPrincipal) =>
			server.host.root(async (ctx) => (await ctx.get(Usage, {})).read({ fresh: false }, ctx), context, {
				principal,
			});
		assert.deepEqual(await read(await owner(server, context)), []);
		await assert.rejects(read(await person(server, { name: "Leo" }, context)), (error) =>
			isChordError(error, "forbidden"),
		);
		assert.deepEqual(server.errors, []);
	} finally {
		await server.close(context);
		rmSync(join(root, ".."), { recursive: true });
	}
});
