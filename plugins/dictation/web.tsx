// The dictation button in every message box, and its texts.

import { defineFacet, Translations } from "@earendil-works/pi-roam/v1";
import { composerPart } from "@earendil-works/pi-roam/v1/web/transcript";
import { Dictate } from "./dictate.tsx";
import { messages } from "./messages.ts";
import { dictationPlugin } from "./plugin.ts";

export default defineFacet((_host, self) => {
	composerPart(self, { slot: "controls", part: dictationPlugin.id("dictate"), component: Dictate });
	self.contribute(Translations, messages.translations);
});
