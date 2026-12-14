# Pixel Gun 3D: Redux

Open-source (GPLv3) mod for **Pixel Gun 3D 23.1.3** (Android, `arm64-v8a`): the game runs without the official servers, matches go through a fan-run **Photon Cloud** application, and dozens of weak weapons are rebalanced. Based on the [Old Pixel Gun 3D Online Project](https://github.com/SMH01-MOD-NEXT/OLD-PIXEL-GUN-3D-ONLINE-PROJECT).

> **Test version.** Crashes and lost progress are possible. A start from zero and matches between two real players are still being checked.

## Установка (для игроков)

**Проще всего:** скачай [Redux-Installer.apk](https://samvelhiden-boop.github.io/pg3d-redux/Redux-Installer.apk), установи и делай, что он подскажет. Он один раз попросит оригинальный APK игры (ссылка есть внутри), соберёт Redux и откроет установку. Через него же ставятся обновления.

**Без приложения:**

1. Скачай оригинальный APK **23.1.3 (268411), arm64-v8a** с [APKMirror](https://www.apkmirror.com/apk/pixel-gun-3d/pixel-gun-3d-pocket-edition/pixel-gun-3d-pocket-edition-23-1-3-release/) (83 648 951 байт). Устанавливать его не нужно.
2. Открой с телефона **[страницу-установщик](https://samvelhiden-boop.github.io/pg3d-redux/)** и выбери этот файл. Мод добавится к нему прямо в браузере, файл никуда не отправляется.
3. Сохрани готовый APK и установи. Обычную Pixel Gun 3D сначала придётся удалить, вместе с ней удалится её прогресс на телефоне.

Обновления ставятся поверх. Все начинают с нуля: уровень и предметы нужно заработать. Самой игры в этом репозитории нет.

## What the mod does

A single native library, `libopg3d.so`, is loaded into the game process and hooks managed (C#) methods of this exact build.

- **Online through Photon Cloud.** The AppID is replaced at its source and every connection uses the EU region, so all players share one room pool. The AppID comes from a build secret.
- **No official servers.** Their host names do not resolve inside the game. Requests are answered by a small backend emulator inside the library.
- **Weapon rebalance.** About 100 rules in [`redux-weapons.txt`](opg3d/src/main/embedded/redux-weapons.txt): new attributes, projectiles, ammo and mobility. The table is compiled in, so everyone has the same balance. Some gadgets, wear and full sets are buffed too.
- **Bots.** A random loadout for each bot and a sharper AI.
- **Modes and lobby.** Repairs for offline game modes, Arena, the Gallery, the Lucky Chest and the profile; clans work on one device.
- **Nothing is granted.** `REDUX_GRANTS` is off: no level, items, modules or craft details for free.

## How it works

1. **Loading.** The patcher gives the mod the name `libmain.so`, the first library Unity loads, and keeps the game's own one as `libmainstock.so`, which the mod loads in turn. The game's code is not changed, and Unity cannot start without the mod.
2. **Early init.** Before Unity starts, the library blocks the official servers. A thread then waits for `libil2cpp.so` and for the IL2CPP assembly list to settle.
3. **Hooks.** Methods are found through the IL2CPP metadata or at addresses checked for this build, and hooked with a statically linked ShadowHook v2.0.1.
4. **The patch.** `redux.patch` describes the signed APK as ranges of the original plus the mod's bytes. The page checks SHA-256 of both the original and the result.

## Building

The Photon AppID is a credential and is never stored in the source code.

**GitHub Actions:** create the repository secret `PHOTON_APP_ID` (Settings → Secrets and variables → Actions). The workflow builds `main` and publishes the `libopg3d-arm64-v8a` artifact with one `libopg3d.so`.

**Local** (JDK 17, Android SDK, NDK `27.3.13750724`, CMake `3.31.5`, Gradle `8.11.1`):

```bash
gradle :opg3d:assembleRelease -PPHOTON_APP_ID="xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
```

Without the AppID the library still builds, but online play does not work.

**Putting it into your own APK** (Python 3.11+, Android build-tools, your own signing key):

```bash
python tools/release/repack.py original.apk libopg3d.so unsigned.apk
zipalign -p 4 unsigned.apk aligned.apk
apksigner sign --ks my.keystore --out redux.apk aligned.apk
python tools/release/make_patch.py original.apk redux.apk v12.0 redux.patch
```

**Installer app:** `gradle -p installer :app:assembleRelease`, then zipalign and sign. It installs only an APK whose SHA-256 is in `redux.patch` and whose certificate is the one in `MainActivity.java`; change `SITE` and `REDUX_CERT` for a build of your own.

## Diagnostics

All runtime logs go to the `OPG3D` logcat tag:

```bash
adb logcat -s OPG3D
```

A healthy startup contains:

```text
redux-netlock: on (official servers blocked)
loader: stock libmain loaded, JNI_OnLoad found
init: [6/6] Assembly-CSharp.dll ready; installing 23.1.3 hooks
init: 23.1.3 bootstrap initialization finished cleanly
```

The AppID is logged only as a length and a fingerprint.

## Project structure

```text
index.html, redux.patch       # the installer page and the mod it applies
Redux-Installer.apk           # the installer app, built from installer/
installer/                    # its source: plain Java, no libraries
opg3d/src/main/cpp/
├── main.cpp                  # loading, init thread, list of enabled modules
├── net_lock_2313.h           # blocks the official servers
├── photon_2313.h             # AppID and EU routing
├── backend_emu_*.h           # in-library backend emulator
├── weapon_attrs_2313.h       # weapon table; wear_buffs_2313.h, gadget_buffs_2313.h
├── bots_loadout_2313.h       # bots
├── game_modes_2313.h, arena_*.h, clans_local_2313.h
└── CMakeLists.txt
opg3d/src/main/embedded/      # the balance table compiled into the library
tools/release/                # repacking and the patch
docs/                         # notes on each part, mostly from the original project
```

## Status

- Target build: 23.1.3 (268411), Android arm64. Other versions do not work.
- Checked on a phone: installing, starting, reaching the menu with the profile kept.
- Not checked yet: a fresh profile, the first download of the game's data, two real players in one match.
- Not working: friends between players (they need a shared server); Lobby Craft content may be missing.

## License and disclaimer

GPLv3, see [LICENSE](LICENSE); ShadowHook is MIT, see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Modified for Redux in 2026. A non-commercial fan project, not affiliated with Cubic Games or Photon. The repository contains no files of the game.
