// The app on page stand-ins: what an owner sees of each kind of account, and what anyone else sees.
import assert from "node:assert/strict";
import { afterEach, it } from "node:test";
import { Sidebar } from "@earendil-works/elanor-react";
import { allow, constant, BACKGROUND_CONTEXT as context } from "@earendil-works/pi-roam/v1";
import type { ProviderId } from "@earendil-works/pi-roam/v1/providers";
import { ids } from "@earendil-works/pi-roam/v1/testing";
import { type PageStandIns, pageStandIns } from "@earendil-works/pi-roam/v1/testing/page";
import { waitFor } from "@testing-library/dom";
import type { ReactNode } from "react";
import { type Account, Usage } from "../own.ts";
import { UsageFoot } from "../usage-foot.tsx";
import { UsageScreen } from "../usage-screen.tsx";
import usageWeb from "../web.tsx";

const HOUR = 3_600_000;
let page: PageStandIns;
let asked: boolean[];
afterEach(() => page.close(context));

async function open(isOwner: boolean, accounts: readonly Account[], shown?: ReactNode) {
	asked = [];
	pressed = [];
	page = await pageStandIns(
		{
			as: { person: ids.person("anna"), name: "Anna", owner: isOwner },
			tree: { workspace: ids.workspace("pi"), kind: ids.kind("pi.things.pi"), name: "Root", things: [] },
			serve: [
				{
					serve: (host) =>
						host.serve(
							Usage,
							() => ({
								read: async ({ fresh }) => {
									asked.push(fresh);
									return [...accounts];
								},
							}),
							{ admit: () => constant(allow({})) },
						),
				},
			],
			builtIns: ["things", "transcript", "mentions", "preferences", "layout", "sessions", "coding"],
			facets: [{ name: "m.usage", facet: usageWeb }],
		},
		context,
	);
	page.render(shown ?? <UsageScreen focus={null} path={[]} root={null} route={undefined as never} />);
}

let pressed: string[];
/** The foot as Pi's sidebar holds it. */
function Foot({ collapsed }: { readonly collapsed: boolean }) {
	const press = (what: string) => () => {
		pressed.push(what);
	};
	return (
		<Sidebar.Root aria-label="Sidebar" collapsed={collapsed} onCollapsedChange={press("collapse")}>
			<UsageFoot
				model={{
					frame: { kind: "sidebar", collapsed },
					settings: { pressed: false, toggle: press("settings") },
					inbox: { pressed: false, toggle: press("inbox"), label: "Inbox, 2", tip: "Inbox", waiting: true },
					things: { shown: "none", show: (shown) => pressed.push(shown) },
				}}
			/>
		</Sidebar.Root>
	);
}

const account = (name: string, usage: Account["usage"]): Account => ({
	provider: name as ProviderId,
	kind: "pi.providers.anthropic",
	name,
	usage,
});

it("shows each limit with what is used and when it starts over, and asks anew at Refresh", async () => {
	const resetsAt = Date.now() + 84 * HOUR + 1000;
	await open(true, [
		account("Claude", {
			kind: "subscription",
			reading: {
				plan: "max",
				limits: [
					{ seconds: 604800, covers: null, used: 80, resetsAt },
					{ seconds: 18000, covers: "Opus", used: 6.5, resetsAt: null },
				],
				credits: 12345,
				resets: 3,
			},
			at: Date.now(),
			failure: null,
		}),
		account("Key", { kind: "apiKey" }),
		account("Out", { kind: "subscription", reading: null, at: Date.now(), failure: "signIn" }),
	]);
	const { screen, user } = page;
	const weekly = await screen.findByRole("meter", { name: "Weekly limit" });
	assert.equal(weekly.getAttribute("aria-valuetext"), "80% used");
	assert.match(weekly.textContent ?? "", /Resets in 3d 12h .*Ahead of pace · 50% of time passed/);
	screen.getByRole("meter", { name: "5-hour limit, Opus only" });
	screen.getByText("12,345");
	screen.getByText(/billed per use/);
	screen.getByText(/Sign in again/);
	assert.deepEqual(asked, [false]);
	await user.click(screen.getByRole("button", { name: "Refresh" }));
	await waitFor(() => assert.deepEqual(asked, [false, true]));
	assert.deepEqual(page.errors, []);
});

it("shows nothing of it to someone who is no owner", async () => {
	await open(false, []);
	await page.screen.findByText(/Only an owner/);
	assert.deepEqual(asked, []);
});

const busy = account("Claude", {
	kind: "subscription",
	reading: {
		plan: null,
		limits: [
			{ seconds: 604800, covers: null, used: 3, resetsAt: null },
			{ seconds: 604800, covers: "Opus", used: 91.2, resetsAt: Date.now() + 50 * HOUR },
		],
		credits: null,
		resets: null,
	},
	at: Date.now(),
	failure: null,
});

it("shows the fullest limit at the sidebar's foot, and each subscription over it with a way to the app", async () => {
	await open(true, [busy, account("Key", { kind: "apiKey" })], <Foot collapsed={false} />);
	await page.user.click(await page.screen.findByRole("button", { name: "Usage: 91% used" }));
	const meter = await page.screen.findByRole("meter", { name: "Claude" });
	assert.equal(meter.getAttribute("aria-valuetext"), "91.2% used");
	assert.equal(page.screen.getAllByRole("meter").length, 1);
	assert.equal(page.screen.getByRole("link", { name: "Open Usage" }).getAttribute("href"), "/?app=m.usage.app");
	assert.deepEqual(page.errors, []);
});

it("keeps Pi's own buttons at the foot, wide and collapsed, and no usage for someone who is no owner", async () => {
	await open(false, [busy], <Foot collapsed={false} />);
	const { screen, user } = page;
	for (const name of ["Collapse sidebar", "Inbox, 2", "Show content", "Settings"]) {
		await user.click(await screen.findByRole("button", { name }));
	}
	assert.deepEqual(pressed, ["collapse", "inbox", "content", "settings"]);
	screen.getByRole("link", { name: "Home" });
	assert.equal(screen.queryByRole("button", { name: /Usage/ }), null);
	page.render(<Foot collapsed />);
	await screen.findByRole("button", { name: "Expand sidebar" });
	assert.equal(screen.queryByRole("button", { name: "Show content" }), null);
	assert.deepEqual(asked, []);
	assert.deepEqual(page.errors, []);
});
