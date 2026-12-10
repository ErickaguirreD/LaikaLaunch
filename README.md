# LAIKA Launch

LAIKA Launch is a dashboard for the Xbox 360, made by the team behind [LAIKA 64](https://github.com/ErickaguirreD/Laika64). It runs on modded consoles (RGH or JTAG) and starts like any other homebrew, or as the console's dashboard.

It's a hobby project, in Spanish for now.

## What you need

- An Xbox 360 with RGH or JTAG.
- Your games installed on the console (Xbox 360 games as folders or GOD, Arcade, original Xbox, apps and emulators).

## Installing

1. Copy the `LAIKA Launch` folder (with `default.xex` inside) to your console, for example to `Hdd1:\Apps\LAIKA Launch\`.
2. Start it from your current dashboard. The first start scans the drives for games.

Newer versions install themselves: **Ajustes > Consola > Actualizar LAIKA Launch** (the console asks GitHub at every start and shows a notice when there is one).

## What it does

- **Home screen** with the last game played, the clock, the weather and several styles (BACK changes them).
- **Game library** in several views: carousel, grid, list, spotlight, shelf, rows, mosaic, wheel and cinema. Box art, fan art and names come from ScreenScraper, XboxUnity and Xbox.com.
- **Game details**: play, favourite, title updates, the game's files.
- **Ajustes**: fans and temperatures, network and FTP server, storage, appearance (resolution up to 1080p, interface zoom, backgrounds), weather by city, LAIKA 64 Online.
- **LAIKA 64 Online**: who is online and in which room, with your LAIKA 64 profile and avatar.
- **Comunidad**: Telegram, Discord and the animated avatars of LAIKA 64.

## Building

Visual Studio 2010 and the Xbox 360 SDK are needed. `build.ps1` builds `platform\xbox360\Release\laika_launch.xex`; `build_release.ps1` also writes the release files (`release\default.xex`, `default.xex.sha1` and the zip).

ScreenScraper needs a developer account: put its keys in `platform/xbox360/xb_ss_secret.h` (not in the repository); without it LAIKA Launch still scrapes from XboxUnity and Xbox.com.

## Credits and licence

LAIKA Launch is free software under the GNU General Public License v2 (`LICENSE`). Code and data from other projects are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

- Discord: https://discord.gg/zHKbWZjRmQ
- Patreon: https://patreon.com/LAIKA64
