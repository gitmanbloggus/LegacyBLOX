# LegacyBLOX

A player for old Roblox places on old devices. It combines
[OpenBLOX](https://github.com/EGAMatsu/OpenBLOX) with gameplay rules ported from a decompilation of
the 2007 Roblox client (RBXDecomp).

LegacyBLOX is a fan project. It is not made or endorsed by Roblox.

## What it does

- Loads XML place files (`.rbxl`, `.rbxlx`) from the Roblox Studio versions of roughly 2005-2011.
  The binary place format is not supported.
- Spawning, joints and character movement follow the 2007 client. Joints update while the game
  runs, so parts that scripts or tools set loose start falling.
- The 2006 building tools (Hammer, Clone, Move) in places that include them.
- Trusses can be climbed, and anchored parts with a Velocity carry what rests on them.
- Runs place scripts with Lua 5.1.5 (a basic framework, see [docs/LUA.md](docs/LUA.md)).
- Home screen with local and online places, saved servers, settings and touch controls.
- A top bar with menu, chat and tools, health, a player list, and a pause menu.
- LegacyBLOX Editor, an early place editor app for tablets of 7" and up, with block-based scripting
  ([docs/EDITOR.md](docs/EDITOR.md)).
- Accounts on each server, with profiles, friends and blocking; guests can play too
- Servers can be reached through a web tunnel (`wss://`, see [docs/SERVER.md](docs/SERVER.md))
  ([docs/SERVER.md](docs/SERVER.md)).
- Sound, chat, explosions, fire, smoke and sparkles, and characters that fall apart.
- Avatar editor: body colours, face and player name.
- Early multiplayer: join a server by address, pick a place and play in the same world, with new
  server instances started as they fill ([docs/SERVER.md](docs/SERVER.md)).

## Platforms

| Platform | Build | Tested on |
|---|---|---|
| Android 1.6+ (OpenGL ES 1.1) | `C_Engine/Platform/Android/build.sh` | Kindle Fire, Samsung Galaxy S (4.1.2) |
| Nokia N900 (Maemo 5) | `make n900-dist` | Nokia N900 |
| Linux PC (the N900 code, for development) | `make n900-host` | Linux |

`make` commands are run inside `C_Engine`.

The original OpenBLOX targets (`make ds`, `make wii`, `make pc`) are still in the tree. They do not
have the home screen, avatar editor or scripting, and the DS and Wii builds have not been tested
here.

## Client content

Textures, the sky, fonts and the character model come from a Roblox client's `content` folder.
The game reads:

- `textures/Surfaces.png`, `textures/SpawnLocation.png`, `textures/face.png`
- `fonts/arial.fnt`, `fonts/character.rbxm`
- `sky/null_plainsky512_{bk,dn,ft,lf,rt,up}.jpg`
- optional: `ui/home_bkg.png`, `ui/placeholder.png`, `ui/roblox_logo.png`
  (`C_Engine/tools/extract_apk_ui.sh` takes them from the ROBLOX 1.0 Android app)
- optional: `textures/faces/*.png` for more faces in the avatar editor
- optional: `textures/explosion.png`, `Smoke.png`, `spark.png`, `sparkle.png` for effects
- optional: `sounds/*.wav`. The footsteps are MP3 in the client:
  `sh C_Engine/tools/convert_sounds.sh /path/to/content /path/to/content/sounds` adds WAV copies
  (needs ffmpeg).

Without a content folder the game still runs, with plain colours and no sounds.

## Building and installing

All builds need the **mbedTLS 3** source tarball (`mbedtls-3.x.tar.bz2`, from
[its releases](https://github.com/Mbed-TLS/mbedtls/releases)) beside this folder, or its path in
`MBEDTLS_TAR`. It is built once per platform.

### Android

You need Android NDK r10e, the API 4 `android.jar`, build-tools 30.0.3 and a JDK. The paths can be
set with `ANDROID_NDK`, `ANDROID_JAR` and `BUILD_TOOLS`.

```sh
sh C_Engine/Platform/Android/build.sh
adb install -r C_Engine/Platform/Android/build/legacyblox.apk
adb push content /sdcard/legacyblox/content
adb push MyPlace.rbxl /sdcard/legacyblox/places/
```

On its first start the app makes `legacyblox/places/` on the SD card: places go there (or in
`legacyblox/`).

To save copying the content to every device, build it into the app instead:

```sh
CLIENT_CONTENT=/path/to/content sh C_Engine/Platform/Android/build.sh    # build/legacyblox-full.apk
```

The app unpacks it into its own storage on the first start (about 11 MB) and uses that rather than
anything on the SD card. Such an APK holds Roblox's files: keep it to yourself.

The tablet editor is a second app from the same sources: `build.sh editor` ([docs/EDITOR.md](docs/EDITOR.md)).

### Nokia N900

You need an armel cross compiler and a Maemo 5 sysroot (`SYSROOT`).

```sh
cd C_Engine
make n900-dist CLIENT_CONTENT=/path/to/content
```

Copy `Makefiles/build_n900/dist/legacyblox` to the phone and run `./legacyblox.sh`. Run it from a
folder that allows programs to execute (`MyDocs` does not). Places can go in `MyDocs/legacyblox` or
`MyDocs`.

### Linux

```sh
cd C_Engine
make n900-host
OB_CONTENT=/path/to/content OB_WINDOWED=1 Makefiles/build_n900_host/legacyblox /path/to/places
```

## Multiplayer

On a Linux computer:

```sh
cd C_Engine
make server
Makefiles/build_server/legacyblox-server MyPlace.rbxl   # or a folder of places
```

Then add that computer's address under **Servers** in the game and pick a place under **Online**. Details and
limitations are in [docs/SERVER.md](docs/SERVER.md).

## Release files

```sh
sh C_Engine/tools/release.sh
```

writes the Android APK and an N900 package (`legacyblox_VERSION_armel.deb`) into
`C_Engine/release/`. Neither contains Roblox content. The version is in
`C_Engine/CoreEngine/version.h`. The N900 package installs to `/opt/legacyblox` with a menu icon;
install it with `dpkg -i` as root and put the content folder in `MyDocs/legacyblox/content`. Keep the
Android signing key (`openblox-debug.keystore`): updates must be signed with the same one.

## Controls

| Action | Touch | Keyboard and mouse |
|---|---|---|
| Walk | joystick | W A S D |
| Jump | Jump button, or push the single-touch joystick past its top | Space |
| Turn the camera | drag the screen | arrow keys, drag |
| Zoom | + and - buttons, or pinch | I / O, mouse wheel |
| Chat | chat button | / or Enter |
| Player list | tap your name | Tab |
| Menu | menu button | Backspace or Escape (Back on Android) |
| In the menu | | R resets your character, L leaves |

To use a building tool (the backpack button shows them), tap its button at the bottom of the screen, then tap a brick. Locked
bricks are not affected. In the 2006 boat map, break the part anchoring a boat to set it sailing.

To climb a truss, walk into it. Keep walking forward to go up, back to go down, or jump off.

Tap your name at the top right of the home screen to open the avatar editor.

## Credits

- [OpenBLOX](https://github.com/EGAMatsu/OpenBLOX) by EGAMatsu, Digi-Space Productions and its
  contributors: the engine this is built on.
- [Lua](https://www.lua.org/) 5.1.5.
- [TinyPhysicsEngine](https://gitlab.com/drummyfish/tinyphysicsengine) by drummyfish, and
  [stb_image](https://github.com/nothings/stb).

## License

The upstream OpenBLOX repository has no license, so no license is granted here for that code. Roblox
names and client assets belong to Roblox Corporation. Third-party libraries keep their own licenses.
