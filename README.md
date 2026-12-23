# Pi Roam extras

My plugins and apps for Pi Roam, in one repository. Unofficial, for my own use.

| Folder | What it is |
| --- | --- |
| [`plugins/dictation`](plugins/dictation/README.md) | A microphone in the message box, with Whisper on this machine (`m.dictation`) |
| [`plugins/projects-first`](plugins/projects-first/README.md) | Projects above sessions in the sidebar (`m.projectsfirst`) |
| [`plugins/usage`](plugins/usage/README.md) | How much of each subscription's limits is used (`m.usage`) |
| [`apps/linux`](apps/linux/README.md) | A native Qt 6 window for Linux |
| [`apps/android`](apps/android/README.md) | The Android companion |

## Plugins

The three plugins are one plugin source. Install them all into a Pi:

```sh
pi-roam plugin install ~/Projects/pi-roam-extras
```

After an edit, press **Apply** on the Plugins page or run `pi-roam apply`. A new folder in `plugins/` with a `plugin.json` is a new plugin.
Dictation also needs its engine once per machine: `plugins/dictation/setup.sh`.

They share this folder's `package.json`:

```sh
npm run format
npm run check
npm test
npm run test:page
```

Until `@earendil-works/pi-roam` is on npm, `npm install` can't find it: install the other dev dependencies and copy the packages of the Pi's own install (`~/.local/share/pi/install/pi-roam/<version>/node_modules/`) into `node_modules`.

## Apps

```sh
make -C apps/linux install      # into ~/.local
make -C apps/linux test
cd apps/android && JAVA_HOME=~/Android/jdk-17 ANDROID_HOME=~/Android/Sdk ./gradlew :app:testDebugUnitTest :app:assembleDebug
```

The Android release key stays outside the repository, in `~/Android/keys`: back it up separately.
