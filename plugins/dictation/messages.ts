// The plugin's texts people read.

import { dictationPlugin } from "./plugin.ts";

export const messages = dictationPlugin.messages({
	en: {
		start: "Dictate",
		stop: "Stop and insert the text",
		send: "Stop and send",
		working: "Transcribing…",
		denied: "The microphone is blocked. Allow it for this page, then try again.",
		noMic: "No microphone was found.",
		insecure: "The microphone only works on localhost or over HTTPS.",
		silence: "Nothing was heard. Check which microphone your system uses.",
		missing: "The speech engine isn't installed. Run setup.sh in the dictation plugin's folder.",
		failed: "The recording couldn't be transcribed. Try again.",
	},
	de: {
		start: "Diktieren",
		stop: "Beenden und Text einfügen",
		send: "Beenden und senden",
		working: "Wird transkribiert…",
		denied: "Das Mikrofon ist blockiert. Erlaube es für diese Seite und versuche es erneut.",
		noMic: "Kein Mikrofon gefunden.",
		insecure: "Das Mikrofon funktioniert nur auf localhost oder über HTTPS.",
		silence: "Es war nichts zu hören. Prüfe, welches Mikrofon dein System verwendet.",
		missing: "Die Spracherkennung ist nicht installiert. Führe setup.sh im Ordner des Diktier-Plugins aus.",
		failed: "Die Aufnahme konnte nicht transkribiert werden. Versuche es erneut.",
	},
});
