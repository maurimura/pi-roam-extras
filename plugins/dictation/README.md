# Voice dictation

A microphone button in the message box: speak, and a Whisper model on the Pi's own machine turns it into text at the caret. Audio never leaves the machine and is not kept.

Press the microphone beside Send, speak, press again. The words go in at the caret for you to edit; nothing is sent. Or press the Send arrow, or Enter (your key for Send), while recording: it finishes, puts the words in and sends the message. Enter while it transcribes sends too. The bars move with your voice; a flat row of dots means the microphone hears nothing. The language is detected. A recording ends by itself after ten minutes, and is dropped if you leave the message box's page.

"The machine" is the one Pi runs on: from another device, the recording goes to it over your connection to Pi. Browsers offer a microphone only on `localhost` or over HTTPS.

## The engine

`./setup.sh` puts whisper.cpp and the `large-v3-turbo` model (about 620 MB together) into `~/.local/share/pi-dictation` (`PI_DICTATION_DIR` for elsewhere; Pi must see the same variable). It needs Arch or CachyOS, and `ffmpeg`. It uses the GPU through Vulkan, else the CPU. Run it again after system updates if the engine stops starting. To remove everything, remove the plugin and that folder.

## Develop

```sh
npm install --ignore-scripts
npm run format
npm run check
npm test
npm run test:page
```

Until `@earendil-works/pi-roam` is on npm, `npm install` can't find it: install the other dev dependencies and copy the packages of the Pi's own install (`~/.local/share/pi/install/pi-roam/<version>/node_modules/`) into `node_modules`.
