# Voice dictation

For Pi owners only. The microphone button sends audio to the Pi's own machine, where Whisper turns it into text at the caret. No external transcription service is used. The server deletes its private temporary audio files after each request; an abrupt shutdown can leave files behind.

Press the microphone beside Send, speak, press again. The words go in at the caret for you to edit; nothing is sent. Or press the Send arrow, or Enter (your key for Send), while recording: it finishes, puts the words in and sends the message. Enter while it transcribes sends too. The bars move with your voice; a flat row of dots means the microphone hears nothing. The language is detected. A recording ends by itself after ten minutes, and is dropped if you leave the message box's page.

"The machine" is the one Pi runs on: from another device, the recording goes to it over your connection to Pi. Browsers offer a microphone only on `localhost` or over HTTPS.

## The engine

`./setup.sh` puts whisper.cpp and the `large-v3-turbo` model (about 620 MB together) into `~/.local/share/pi-dictation` (`PI_DICTATION_DIR` for elsewhere; Pi must see the same variable). It needs Arch or CachyOS, and `ffmpeg`. It uses the GPU through Vulkan, else the CPU. Run it again after system updates if the engine stops starting. To remove everything, remove the plugin and that folder.

## Develop

From the repository's folder: see [its README](../../README.md#plugins).
