// The Usage app, its button in the coding app's sidebar foot, and their texts.

import { defineFacet, Translations } from "@earendil-works/pi-roam/v1";
import { appView, Components, componentOf, MonitoringIcon } from "@earendil-works/pi-roam/v1/web";
import { RailFootView } from "@earendil-works/pi-roam/v1/web/coding";
import { messages } from "./messages.ts";
import { UsageApp } from "./own.ts";
import { UsageFoot } from "./usage-foot.tsx";
import { UsageScreen } from "./usage-screen.tsx";

export default defineFacet((_host, self) => {
	appView(self, {
		id: UsageApp,
		title: messages.message("app"),
		icon: MonitoringIcon,
		component: UsageScreen,
	});
	self.contribute(Components, [componentOf(RailFootView, UsageFoot, { replaces: true })]);
	self.contribute(Translations, messages.translations);
});
