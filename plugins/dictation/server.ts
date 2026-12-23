// The route a recording is posted to. The server admits only signed-in callers; only a person may dictate.

import { contribute, defineFacet, type PiRoamPrincipal, reportError } from "@earendil-works/pi-roam/v1";
import { Http } from "@earendil-works/pi-roam/v1/server";
import { BYTES_MAX, TRANSCRIBE_PATH, type Transcribed } from "./own.ts";
import { dictationPlugin } from "./plugin.ts";
import { transcribe } from "./transcribe.ts";

export default defineFacet((host) => {
	contribute(host, dictationPlugin.id("transcribe"), (self) => {
		self.contribute(Http, {
			routes: {
				[`POST ${TRANSCRIBE_PATH}`]: {
					handler: async (request, ctx) => {
						if ((ctx.principal as PiRoamPrincipal | undefined)?.kind !== "person") {
							return { kind: "error", status: 403 };
						}
						const chunks: Uint8Array[] = [];
						for await (const chunk of request.body(BYTES_MAX)) chunks.push(chunk);
						let value: Transcribed;
						try {
							value = await transcribe(Buffer.concat(chunks), ctx.abortSignal);
						} catch (error) {
							if (ctx.abortSignal?.aborted === true) throw error;
							reportError("dictation: a recording was not transcribed", error, ctx);
							value = { kind: "failed", why: "failed" };
						}
						return { kind: "json", value };
					},
				},
			},
		});
	});
});
