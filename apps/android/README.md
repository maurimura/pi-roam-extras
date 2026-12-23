# Pi Roam for Android (unofficial)

An Android companion for an existing Pi. **Open Radius** shows Radius, and your Pi in it, full screen inside the app, and the app reopens at the Pi you last used. A Pi you add by its own HTTPS address opens in your browser instead. The phone does not run the Pi server. This is an independent project, not an official Earendil app.

Since 0.2.0, sign-in to Radius is kept in the app's own page view (`PiActivity`). With Radius at the top of the page, the app asks before granting microphone access or saving a file (up to 256 MiB) for Radius or a Pi. Check the requesting host, particularly for shared Pis. Uploads use the system picker; WebView does not identify which embedded frame requested the file. Only pick files for uploads you initiated. `docs/parity.md` describes 0.1.0, which opened everything in the browser.

[Start screen, light](docs/start-light.png) and [dark](docs/start-dark.png) · [Phone setup, desktop feature comparison and limitations](docs/parity.md)

## Connect

Keep your Pi running on its computer. To use Radius, choose Global → Radius on the computer, sign in, and enable **Remote access** if you want to allow it. Once online, use **Open Radius** on the phone and sign in with the same account. To get back to the start screen, press Back until it shows, or hold the app's icon and choose **Start screen**. You can also try [Radius](https://radius.earendil.com) in your phone browser before installing the app.

**Add Pi** is for a Pi with its own trusted HTTPS address configured in Public address settings. Use **Sign in another device** in Pi Roam and open the one-time link in your phone's default browser. Save only a label and the base address in the app, never the one-time link. Removing an entry does not end the browser session. Don't expose the local Pi port directly to the internet.

## Build a debug APK

Use JDK 17 and Android SDK Platform 35 with the corresponding build tools. Point `ANDROID_HOME` to your SDK or set `sdk.dir` in an untracked `local.properties`. The first build downloads dependencies.

```sh
./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

The expected output is `app/build/outputs/apk/debug/app-debug.apk`. On a development phone (Android 8.0 or newer) with USB debugging enabled and authorized, install with `adb install -r app/build/outputs/apk/debug/app-debug.apk`. This is not a signed production release.

## Build a release APK

`./gradlew :app:assembleRelease` signs with the key named in `~/Android/keys/keystore.properties` (`storeFile`, `storePassword`, `keyAlias`, `keyPassword`), kept outside this project. Back that folder up: without the same key, a new version can't be installed over the old one. A debug build must be uninstalled before a release build goes on.

## Look

Colors, type and control shapes are Pi Roam's own (Elanor's `pi` tokens), copied into `res/values`; the bars follow the page's colors (`assets/look.js`). The Pi mark comes from Pi Roam's macOS app (MIT) and Niphra Sans from `elanor-fonts` (OFL 1.1): their licenses are in `app/src/main/assets/licenses`. The mark is Earendil's: ask them before publishing this app with it.
