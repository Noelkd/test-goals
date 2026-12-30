# Goal Island on Android

The same game as on the desktop, on OpenGL ES 3.0 and with touch controls. It is an APK to install by hand, for 64-bit phones with Android 8 or later.

## Build

To run it in an emulator on a PC, add `-Pabi=x86_64`.

You need JDK 17 or later, Gradle 8.13 or later, and an Android SDK (`ANDROID_HOME`) with `platforms;android-36`, `build-tools;35.0.0`, `ndk;28.2.13676358` and `cmake;3.22.1`.

```sh
cd android
gradle assembleRelease -PversionCode=2 -PversionName=0.2   # app/build/outputs/apk/release/app-release.apk
```

`versionCode` has to go up with every APK that is to be installed over an older one.

### The signing key

Android installs a new version over an old one only if both are signed with the same key. Without the settings below, the build uses the debug key of the computer it runs on. The key must not be committed.

```sh
keytool -genkeypair -keystore goalisland.keystore -alias goalisland -keyalg RSA -keysize 4096 -validity 20000
export GOAL_ISLAND_KEYSTORE=/path/to/goalisland.keystore GOAL_ISLAND_KEYSTORE_PASSWORD=...
```

## How it works

- `TEST_GOALS_MOBILE` in `CMakeLists.txt` is on for Android. It puts `src/mobile/remap.h` in front of every file of `src/game`, so that what they ask of raylib goes through `src/mobile`: `screen.cpp` (shaders, resolution, detail), `touch.cpp` (controls) and `assets.cpp` (files out of the APK, log). Desktop builds compile none of it.
- `patch_raylib.cmake` changes two things in raylib 5.5 for Android.
- After a crash the next start offers to share a report. Its lines such as `0x1234 .../libtest_goals.so` turn into source lines with `llvm-addr2line -e <unstripped libtest_goals.so> 0x1234`; the unstripped library is in `app/build/intermediates/merged_native_libs`. Keep it with every APK you hand out.

## Try it without a phone

On Linux, with the OpenGL ES headers installed:

```sh
cmake -S . -B build-mobile -G Ninja -DTEST_GOALS_MOBILE=ON -DTEST_GOALS_BUILD_TESTS=OFF
cmake --build build-mobile --target test_goals
build-mobile/test_goals --width 1186 --height 540 --play
```

The mouse is the finger. `TEST_GOALS_FINGERS=<file>` plays touches from a file; its format is described in `src/mobile/touch.cpp`.
