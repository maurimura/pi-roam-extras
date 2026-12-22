# Pi Roam for Android (unofficial)

An Android companion for an existing Pi. The native screen opens Radius or a saved HTTPS address in an Android Custom Tab, falling back to a browser. The browser handles sign-in and runs Pi Roam's own phone interface. The phone does not run the Pi server. This is an independent project, not an official Earendil app.

[Design concept](docs/preview.svg) · [Phone setup, desktop feature comparison and limitations](docs/parity.md)

## Connect

Keep your Pi running on its computer. To use Radius, choose Global → Radius on the computer, sign in, and enable **Remote access** if you want to allow it. Once online, use **Open Radius** on the phone with the same account. You can also try [Radius](https://radius.earendil.com) in your phone browser before installing the app.

**Add Pi** is for a Pi with its own trusted HTTPS address configured in Public address settings. Use **Sign in another device** in Pi Roam and open the one-time link in your phone's default browser. Save only a label and the base address in the app, never the one-time link. Removing an entry does not end the browser session. Don't expose the local Pi port directly to the internet.

## Build a debug APK

Use JDK 17 and Android SDK Platform 35 with the corresponding build tools. Point `ANDROID_HOME` to your SDK or set `sdk.dir` in an untracked `local.properties`. The first build downloads dependencies.

```sh
./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

The expected output is `app/build/outputs/apk/debug/app-debug.apk`. On a development phone (Android 8.0 or newer) with USB debugging enabled and authorized, install with `adb install -r app/build/outputs/apk/debug/app-debug.apk`. This is not a signed production release.
