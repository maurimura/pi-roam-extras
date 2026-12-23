# Usage limits

An app showing how much of each connected subscription's limits is used and when each limit resets, for the owner of this Pi.

A ring at the bottom of the coding app's sidebar, beside the things switch and Settings, is as full as your fullest limit; press it for each subscription, and **Open Usage** for everything. Usage also opens from Home's app tiles or ⌘K / Ctrl+K, "Switch app". Each subscription shows its limits (weekly, a 5-hour one while the provider reports it, limits for one model), how much is used, when each starts over and how much of its period has passed (the mark on the bar); for Codex also the plan, credits left and limit resets you can spend. It reads when opened, every five minutes while in front, and at Refresh.

The button replaces Pi's whole sidebar foot (`RailFootView`, the only way in), with Pi's own buttons redrawn in `usage-foot.tsx`: compare it with Pi's `plugins/coding/rail-foot-view.tsx` after a Pi update.

## Where the numbers come from

The providers' own usage addresses, the ones their apps use: `api.anthropic.com/api/oauth/usage` (Claude) and `chatgpt.com/backend-api/wham/usage` (Codex). Neither is documented, so either may change; the card then says so (`sources.ts` reads them). They count everything on the subscription, not only what Pi used.

- Only model providers in Global are shown, not those in a project.
- A provider signed in with an API key, or another subscription, is listed without limits. To add one: a new entry in `SOURCES`.
- A provider with a configuration of its own (address, headers, models) can't be read.
- Sign-in tokens stay on Pi's server and go only to their own provider. Only owners of the Pi see the numbers. Nothing is stored: the last answer is kept in memory.

## Develop

```sh
npm install --ignore-scripts
npm run format
npm run check
npm test
npm run test:page
```

Until `@earendil-works/pi-roam` is on npm, `npm install` can't find it: install the other dev dependencies and copy the packages of the Pi's own install (`~/.local/share/pi/install/pi-roam/<version>/node_modules/`) into `node_modules`.
