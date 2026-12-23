// The owner's usage (`Usage`): the model providers in Global, each subscription's limits asked with its own sign-in.
// Tokens stay here: they are read for one request as Pi's own server and go to their provider alone.

import {
	type Ctx,
	callerKeyOf,
	defineFacet,
	idOf,
	type PiRoamPrincipal,
	type ThingId,
} from "@earendil-works/pi-roam/v1";
import { ModelProvider } from "@earendil-works/pi-roam/v1/providers";
import { admitOwner, Gives, ServerRuntime, Things, thingAs } from "@earendil-works/pi-roam/v1/server";
import { type Account, Usage } from "./own.ts";
import { Readings } from "./readings.ts";
import { SOURCES } from "./sources.ts";

export default defineFacet((host) => {
	const readings = new Readings((...args) => fetch(...args));
	host.serve(
		Usage,
		(_params, _principal, _admitted, self) => {
			const runtime = self.registry(ServerRuntime);
			const asProvider = thingAs(self, ModelProvider);

			async function accountOf(
				at: Omit<Account, "usage"> & Pick<Parameters<typeof asProvider>[0], "workspace">,
				fresh: boolean,
				ctx: Ctx<PiRoamPrincipal>,
			): Promise<Account> {
				const { workspace, ...account } = at;
				const ref = await asProvider({ workspace, thing: at.provider }, ctx);
				try {
					const info = ref.info?.value;
					if (info?.method === "api_key") return { ...account, usage: { kind: "apiKey" } };
					const authorize = ref.authorize;
					if (info === undefined || authorize === undefined || !SOURCES.has(info.providerType)) {
						return { ...account, usage: { kind: "unsupported" } };
					}
					const asked = await readings.of(at.provider, info.providerType, fresh, async () => {
						const { auth } = await authorize({}, ctx);
						if (auth.apiKey === undefined) throw new Error("usage: the sign-in gave no token");
						return auth.apiKey;
					});
					const { reading, at: readAt, failure } = asked;
					return { ...account, usage: { kind: "subscription", reading, at: readAt, failure } };
				} finally {
					ref.release();
				}
			}

			return {
				// As the server: a model provider gives its sign-in to agents and the server, never to a person.
				read: ({ fresh }, context) =>
					runtime.value.host.root(async (ctx) => {
						const things = await ctx.get(Things, {});
						const workspace = await things.pi({}, ctx);
						const owner = callerKeyOf({ kind: "person", person: await things.owner({}, ctx) });
						const answers = (await ctx.get(Gives, { workspace, callerKey: owner })).answers.value;
						const providers = Object.entries(answers).flatMap(([thing, answer]) => {
							const provider = idOf(ModelProvider, { ...answer, thing: thing as ThingId });
							return provider === undefined
								? []
								: [{ workspace, provider, kind: answer.kind, name: answer.name }];
						});
						const accounts = await Promise.all(providers.map((at) => accountOf(at, fresh, ctx)));
						return accounts.sort((a, b) => a.name.localeCompare(b.name));
					}, context),
			};
		},
		{ admit: admitOwner },
	);
});
