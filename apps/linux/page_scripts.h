// The scripts Window puts into each document of the page's main frame as it is created.
#pragma once

#include <QString>

/// Gives the page the WebKit message handler the macOS app has, over Qt's web channel (`library`: qwebchannel.js).
///
/// Each document gets an id. What it posts reaches the app as `{ document, message }`, after a `{ document, started }`
/// of the script's own: Qt tells neither of a new document (not of a reload's) nor whose message it brings. The handler
/// carries the id too, so that what the app sends to one document doesn't reach the next.
inline QString bridgeScript(const QString &library)
{
	return "(() => {" + library + R"js(
		const id = Math.random().toString(36).slice(2) + performance.timeOrigin;
		let host;
		const waiting = [];
		const post = (what) => {
			const text = JSON.stringify({ document: id, ...what });
			if (host) host.post(text); else waiting.push(text);
		};
		const handler = { document: id, postMessage(message) { post({ message }); } };
		Object.defineProperty(window, "webkit", { value: { messageHandlers: { piHost: Object.freeze(handler) } } });
		post({ started: true });
		// Shown again from the back-forward cache (Qt has it off): as new.
		addEventListener("pageshow", (event) => { if (event.persisted) post({ started: true }); });
		new QWebChannel(qt.webChannelTransport, (channel) => {
			host = channel.objects.piHost;
			for (const text of waiting.splice(0)) host.post(text);
		});
	})();)js";
}

/// Keeps the page under the cover out of reach of the keyboard and of screen readers, after the Windows app's
/// PageInert.cs: `inert`, it goes on painting, so it still says `ready`. Each document starts so, as it starts covered.
///
/// Runs in a world apart from the page's scripts, where `piCover(false)` gives the page back, with the focus it had.
/// A modal dialog escapes its root's `inert`, so open ones are made inert too (not those in a shadow root). A focus the
/// page takes while covered goes nowhere.
inline QString inertScript()
{
	return QStringLiteral(R"js((() => {
		const atRoot = (apply) => {
			if (document.documentElement) return apply(document.documentElement);
			new MutationObserver((_, watch) => {
				if (!document.documentElement) return;
				watch.disconnect();
				apply(document.documentElement);
			}).observe(document, { childList: true });
		};
		let focused = null, release = () => {};
		const cover = (root) => {
			if (root.inert) return;
			let element = document.activeElement;
			while (element?.shadowRoot?.activeElement) element = element.shadowRoot.activeElement;
			focused = element === document.body ? null : element;
			root.inert = true;
			const held = [];
			const hold = (dialog) => {
				if (!dialog.matches("dialog:modal") || dialog.inert) return;
				dialog.inert = true;
				held.push(dialog);
			};
			for (const dialog of root.querySelectorAll("dialog")) hold(dialog);
			const watch = new MutationObserver((changes) => { for (const { target } of changes) hold(target); });
			watch.observe(root, { attributeFilter: ["open"], subtree: true });
			release = () => {
				watch.disconnect();
				for (const dialog of held) dialog.inert = false;
			};
		};
		const uncover = (root) => {
			root.inert = false;
			release();
			const element = focused, now = document.activeElement;
			focused = null;
			if (element?.isConnected && (now === null || now === document.body)) element.focus({ preventScroll: true });
		};
		globalThis.piCover = (covered) => atRoot(covered ? cover : uncover);
		piCover(true);
		addEventListener("pageshow", (event) => { if (event.persisted) piCover(true); });
	})();)js");
}
