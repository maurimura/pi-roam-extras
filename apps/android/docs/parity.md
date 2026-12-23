# Parity with the desktop apps

What this unofficial Android companion covers, compared with Pi Roam's macOS and Windows apps, and what parity would
take. Upstream was read at commit `0e3a2b51` (2026-12-22, `apps/roam` 1.11.0). Rows about this app describe the phase 1
contract; nothing here has been tested on an Android device yet.

**In short:** phase 1 gives phone access, not desktop parity. It is a launcher that opens Pi Roam's own phone page in
the person's browser. Sessions, chat, files and settings come from that page. The native desktop features (Pi list,
starting Pis, deep links, background control) are missing.

## Getting a Pi onto the phone

The Pi keeps running on its computer. A default Pi's `localhost:8799` address never works from a phone.

**Through Radius (recommended; also works for a Pi on Linux)**

1. On the computer, as owner: Global → Radius → Sign in to Radius, then turn on **Remote access** (off by default) and
   wait for Online. [R1]
2. On the phone: **Open Radius**, sign in with the same Radius account, choose the Pi. [R1, R2]

The Radius address is `https://radius.earendil.com`: it is `DEFAULT_SHELL` upstream [R3], and answered 200 when checked.
`https://radius.pi.dev` is the gateway, not the page to open.

**At your own HTTPS address**

1. Put a reverse proxy or tunnel with a certificate the phone trusts in front of the Pi. Pi Roam does no TLS or DNS. [R4]
2. Add that host name in the Pi's **Public address** settings, or the Pi refuses the request. [R4]
3. On the computer: Your settings → Sign-ins and security → **Sign in another device**. Open the link, or scan its QR
   code, in the phone's **default browser**. It works once and expires after 10 minutes. [R5]
4. In this app: **+ Add Pi**, with the address only. Never save the sign-in link.

## Authentication limits

- **The app signs nobody in** and cannot tell whether you are signed in. The browser does all of it.
- **Sign-ins belong to one browser.** Pi Roam keeps its token in that browser's `localStorage` for the address [R5].
  Changing the default browser, clearing site data or using a private tab means signing in again.
- **The desktop sign-in does not carry over.** Desktop apps get an owner link over a private local socket or pipe
  [M1, W1]. A phone has no such channel.
- **A Pi's direct relay address (`https://<label>.rdtun.com`) signs nobody in** outside the Radius page [R2]. Saving it
  as a Pi is a dead end; use Open Radius.
- **One Radius Pi cannot be saved.** Its page is `https://radius.earendil.com/pi/<organization>/<server>` [R3], and this
  app stores origins without paths. All Radius Pis are reached through Open Radius.
- **Removing a saved Pi does not sign out.** Use Sign out in Pi Roam, or end the sign-in from another device.
- **Browser version:** the page needs the Navigation API (upstream names Chrome 102 and Firefox 147 or newer) [R6].

## Feature matrix

**Now**: in the phase 1 contract. **Browser**: provided by Pi Roam's page or the browser, not by this app.
**Planned**: on the roadmap below. **Blocked**: needs something from upstream. **N/A**: no sensible Android equivalent.

| Feature | macOS | Windows | Android companion |
| --- | --- | --- | --- |
| Sessions, chat, workspaces, settings | page in a native window | same | **Browser**: upstream designs the page for phones [R7] |
| Saved list of Pis | automatic: this Mac's and the Radius account's [M2] | none; one Pi, chosen with `--pi` or `--dir` [W1] | **Now**, typed by hand; labels and addresses only |
| Radius Pis, own and shared | listed and opened natively [M2] | not built yet [W1] | **Browser**, through Open Radius; native list **Blocked** |
| Pi online or offline status | yes [M2] | only for the Pi it shows | **Blocked**; the app shows no status |
| Automatic sign-in | yes [M1, M2] | yes, local Pi [W1] | **Browser**: sign in once per browser |
| Start and stop a Pi | yes [M1, M3] | no; `pi-roam start` does it [W1] | **N/A**: the server is on another machine |
| Several windows, switch in place | yes [M2] | one window [W1] | **Browser** tabs |
| Back, Forward, Reload | native controls [M4] | WebView2 keys and mouse button [W2] | **Browser** |
| Downloads | native list [M5] | WebView2's own [W2] | **Browser** |
| Drag files out to other apps | yes [H1] | not offered [W2] | **N/A**; share sheet **Planned** |
| Open a link in the app | `com.earendil.pi-roam://open/…` [M6] | none found | **Planned**, partly **Blocked** |
| Menu bar item, launch at login | yes [M3] | none found | **N/A**; launcher shortcuts **Planned** |
| App updates itself | Sparkle [M7] | App Installer feed [W3] | **Planned**: signed releases, then a store or feed |
| Page fitted around native controls | host bridge [H1] | host bridge [H1] | **N/A** in a browser tab |
| Home screen install, offline start | not needed | not needed | **Browser**: at a Pi's own address only [R8] |
| Notifications | none found | none found | **Blocked**: no web push in the page or service worker |

The offline start loads only the page itself. Pi Roam keeps no session data on the device [R8].

Upstream has no Linux desktop app in `apps/`; Linux runs the server and uses a browser, which is what this app does too.

## Roadmap

1. **Phone access (current contract).** Open Radius, save and remove HTTPS Pis, clear errors, dark mode. Done when both
   setup paths above work on a real phone, including sign-in, a file upload, a download, Back and rotation, in Chrome
   and with Firefox as default browser.
2. **A better launcher.** Edit and reorder Pis, launcher shortcuts, a warning for `rdtun.com` addresses, and saving a
   Radius Pi's page under a strict `/pi/<organization>/<server>` rule. This changes the origin-only contract. Signed,
   reproducible releases.
3. **Links and sharing.** An "open in companion" link that asks before opening, and sharing text or files into Pi. Links
   are untrusted input, so phase 1 accepts none. Pi Roam has no share target today, so sharing in needs upstream work.
4. **Native Radius list and status.** Needs a Radius sign-in and API supported for third-party Android apps. The Mac app
   avoids this by asking its local Pi and never holding a Radius token [M2]. Do not copy tokens or scrape the page.
5. **Notifications.** Needs an upstream event and push design, or a separate Pi Roam plugin with its own security
   review. Keeping a connection open from the phone is not a substitute.
6. **Native window, only if it earns its cost.** Two routes:
   - A Trusted Web Activity keeps the browser's sign-in, but each site must name this app in `assetlinks.json`. Radius
     has none (404 when checked).
   - A WebView with the host bridge [H1] allows native controls, but takes on sign-in, cookies, uploads, downloads and
     crash recovery, and some OAuth providers refuse WebViews.

Desktop parity can be claimed only for rows that are built and tested. Starting and stopping Pis stays out of scope.

## Sources

Paths are in the upstream repository. "Installed" means Pi Roam 1.10.0's package on the development machine, used where
the upstream checkout lacked the plugin.

| Ref | Source |
| --- | --- |
| R1 | `apps/roam/plugins/radius/README.md`: "What it adds", "For people" |
| R2 | `apps/roam/docs/radius-sharing.md`: "The Pi's Radius addresses", "Coming in with a Radius identity" |
| R3 | `apps/roam/plugins/radius/gateway.ts`: `DEFAULT_SHELL`, `shellPageOf` |
| R4 | installed `plugins/public-address/README.md` |
| R5 | installed `plugins/sign-in/README.md`, `plugins/sign-in/link-page.ts` |
| R6 | `apps/roam/README.md`: introduction |
| R7 | `apps/roam/docs/page.md`: "Phone and desktop"; `apps/roam/docs/process.md` asks for checks in Chrome or Firefox on Android |
| R8 | `apps/roam/docs/page.md`: "Installable and offline"; `apps/roam/src/web/public/` |
| H1 | `apps/roam/plugins/host-bridge/README.md` |
| M1 | `apps/roam-mac/README.md`: introduction, "Starting the Pi" |
| M2 | same: "Several Pis" |
| M3 | same: "The menu bar item", "In the background" |
| M4 | same: "History: Back, Forward and Home", "Reload" |
| M5 | same: "Downloads" |
| M6 | same: "Links" |
| M7 | same: "Updates" |
| W1 | `apps/roam-windows/README.md`: introduction |
| W2 | same: "Known limits" |
| W3 | same: "Updates" |

"None found" means a search of the source and README turned up nothing, not that upstream rules it out. The Radius
checks were made without signing in; the signed-in Radius page was not tested on a phone.
