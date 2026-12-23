// Only owners may feed audio to the native programs on the Pi's machine.

import { callerKeyOf, contribute, defineFacet, type PiRoamPrincipal } from "@earendil-works/pi-roam/v1";
import { Http, OwnerAccess } from "@earendil-works/pi-roam/v1/server";
import { BYTES_MAX, TRANSCRIBE_PATH, type Transcribed } from "./own.ts";
import { dictationPlugin } from "./plugin.ts";
import { transcribe } from "./transcribe.ts";

export default defineFacet((host) => {
	contribute(host, dictationPlugin.id("transcribe"), (self) => {
		let active = 0;
		self.contribute(Http, {
			routes: {
				[`POST ${TRANSCRIBE_PATH}`]: {
					handler: async (request, ctx) => {
						const principal = ctx.principal as PiRoamPrincipal | undefined;
						if (principal?.kind !== "person") return { kind: "error", status: 403 };
						const access = await ctx.get(OwnerAccess, {
							callerKey: callerKeyOf({ kind: "person", person: principal.person }),
						});
						if (!access.owner.value) return { kind: "error", status: 403 };
						// Bound uploads before buffering them: one running, at most one waiting.
						if (active >= 2) return { kind: "error", status: 429 };
						active++;
						try {
							const chunks: Uint8Array[] = [];
							for await (const chunk of request.body(BYTES_MAX)) chunks.push(chunk);
							if (!access.owner.value) return { kind: "error", status: 403 };
							let value: Transcribed;
							try {
								value = await transcribe(Buffer.concat(chunks), ctx.abortSignal);
							} catch {
								// execFile errors carry stdout (possibly a transcript), stderr and local paths.
								ctx.abortSignal?.throwIfAborted();
								value = { kind: "failed", why: "failed" };
							}
							return { kind: "json", headers: { "cache-control": "no-store" }, value };
						} finally {
							active--;
						}
					},
				},
			},
		});
	});
});
