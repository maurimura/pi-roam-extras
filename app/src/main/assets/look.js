// Runs in Radius's page and the Pi's page in it: tells the app (PiActivity) the colors at the page's top and bottom, so
// the phone's status and navigation bars continue them, whichever theme is chosen in Pi.
(() => {
	const app = globalThis.piRoamLook;
	if (app === undefined) return;
	const canvas = document.createElement("canvas");
	canvas.width = canvas.height = 1;
	const pen = canvas.getContext("2d", { willReadFrequently: true });
	/** The opaque color painted at a point; undefined where a frame is, which says its own. */
	const colorAt = (x, y) => {
		for (const element of document.elementsFromPoint(x, y)) {
			if (element.tagName === "IFRAME") return undefined;
			pen.clearRect(0, 0, 1, 1);
			pen.fillStyle = getComputedStyle(element).backgroundColor;
			pen.fillRect(0, 0, 1, 1);
			const [r, g, b, a] = pen.getImageData(0, 0, 1, 1).data;
			if (a === 255) return (r << 16) | (g << 8) | b;
		}
		return undefined;
	};
	let told = "";
	const tell = () => {
		if (document.hidden || innerHeight < 100) return;
		const look = JSON.stringify({ top: colorAt(innerWidth / 2, 1), bottom: colorAt(innerWidth / 2, innerHeight - 2) });
		if (look === told) return;
		told = look;
		app.postMessage(look);
	};
	addEventListener("load", tell);
	setInterval(tell, 700);
})();
