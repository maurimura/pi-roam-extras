// Runs in Radius's page and the Pi's page in it, before their own scripts. Android's page view saves nothing by itself:
// this takes each click on a download link, reads the file here and hands it to the app (Saves.java) in pieces.
(() => {
	const app = globalThis.piRoamSaves;
	if (app === undefined) return;
	const PIECE = 192 * 1024;
	const waiting = new Map();
	app.addEventListener("message", ({ data }) => {
		const id = data.slice(3);
		const waiter = waiting.get(id);
		waiting.delete(id);
		if (data.startsWith("ok ")) waiter?.resolve();
		else waiter?.reject(new Error("not saved"));
	});
	const send = (message) =>
		new Promise((resolve, reject) => {
			waiting.set(message.id, { resolve, reject });
			app.postMessage(JSON.stringify(message));
		});

	// A policy of the page may forbid fetching its own blob addresses, so the blobs are kept by address.
	const blobs = new Map();
	const make = URL.createObjectURL;
	const revoke = URL.revokeObjectURL;
	URL.createObjectURL = function (object) {
		const url = make.call(URL, object);
		if (object instanceof Blob) blobs.set(url, object);
		return url;
	};
	URL.revokeObjectURL = function (url) {
		blobs.delete(String(url));
		revoke.call(URL, url);
	};

	const base64 = (bytes) => {
		let text = "";
		for (let i = 0; i < bytes.length; i += 8192) text += String.fromCharCode(...bytes.subarray(i, i + 8192));
		return btoa(text);
	};
	const nameIn = (response) => {
		const header = response.headers.get("content-disposition") ?? "";
		const wide = /filename\*=UTF-8''([^;]+)/i.exec(header);
		try {
			if (wide) return decodeURIComponent(wide[1]);
		} catch {}
		return /filename="?([^";]+)/i.exec(header)?.[1];
	};

	const save = async (href, given) => {
		const id = crypto.randomUUID();
		const blob = blobs.get(href);
		try {
			const response = blob === undefined ? await fetch(href) : new Response(blob);
			if (!response.ok) throw new Error(`answered ${response.status}`);
			const name = given || nameIn(response) || new URL(href).pathname.split("/").pop();
			await send({ kind: "start", id, name });
			const reader = response.body.getReader();
			for (let next = await reader.read(); !next.done; next = await reader.read()) {
				for (let i = 0; i < next.value.length; i += PIECE)
					await send({ kind: "piece", id, data: base64(next.value.subarray(i, i + PIECE)) });
			}
			await send({ kind: "end", id });
		} catch (error) {
			console.error("Pi Roam for Android: download failed", error);
			await send({ kind: "failed", id }).catch(() => {});
		}
	};
	const takes = (link) =>
		link.hasAttribute("download") && (link.protocol === "blob:" || link.protocol === "data:" || link.origin === location.origin);

	addEventListener("click", (event) => {
		const link = event.composedPath().find((node) => node instanceof HTMLAnchorElement);
		if (link === undefined || !takes(link)) return;
		// Heard last, at the window: the page's own handlers may have stopped the click.
		if (event.defaultPrevented) return;
		event.preventDefault();
		void save(link.href, link.download);
	});
	// A link never put in the page: its click reaches no listener above.
	const click = HTMLAnchorElement.prototype.click;
	HTMLAnchorElement.prototype.click = function () {
		if (this.isConnected || !takes(this)) return click.call(this);
		void save(this.href, this.download);
	};
})();
