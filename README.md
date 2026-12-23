# LAIKA Launch

LAIKA Launch is a dashboard for the Xbox 360, made by the team behind [LAIKA 64](https://github.com/ErickaguirreD/Laika64). It runs on modded consoles (RGH or JTAG) and starts like any other homebrew, or as the console's dashboard.

It's a hobby project, written in Spanish and translated into nine languages.

## Screenshots

| | |
|---|---|
| ![Home: Xbox 360](screenshots/home-xbox360.jpg) | ![Home: Canales](screenshots/home-canales.jpg) |
| ![Social: online players](screenshots/social-online.jpg) | ![Ranking: Xbox 360](screenshots/ranking-xbox360.jpg) |
| ![Settings](screenshots/settings.jpg) | ![Home: Reloj](screenshots/home-reloj.jpg) |
| ![Library: carousel](screenshots/library-carousel.jpg) | ![Library: 3D cases](screenshots/library-3d-cases.jpg) |
| ![Library: wheel](screenshots/library-wheel.jpg) | ![Library: mosaic](screenshots/library-mosaic.jpg) |
| ![Library: spotlight](screenshots/library-spotlight.jpg) | ![Library: tiles](screenshots/library-tiles.jpg) |

## What you need

- An Xbox 360 with RGH or JTAG.
- Your games installed on the console (Xbox 360 games as folders or GOD, Arcade, original Xbox, apps and emulators).
- DashLaunch, for LAUNCH's plugin (optional).

## Installing

1. Copy the `LAIKA Launch` folder (with `default.xex` inside) to your console, for example to `Hdd1:\Apps\LAIKA Launch\`.
2. Start it from your current dashboard. The first start scans the drives for games and asks once whether to turn on LAUNCH's plugin.

Newer versions install themselves: **Ajustes > Consola > Actualizar LAIKA Launch** (the console asks GitHub at every start and shows a notice when there is one). The plugin is updated with it.

## What it does

- **Home screen** in six styles (Xbox 360, Saludo, Reloj, Lista, Canales, Mosaico; BACK changes them):
  - **Xbox 360**: tabs like the original dashboard, "Seguir jugando" in 16:9, Favoritos, Buscar, LAIKA Online and the weather; every section in its own tab.
  - **Canales**: "Seguir jugando" with each game's fan art, then a row per section.
  - Your wallpaper behind (or an animated background), the sections you hide in START > Interfaz left out.
- **Game library** in many views: carousel, 3D cases, grid, gallery, list, table, columns, spotlight, mosaic, wheel and cinema. Box art, fan art and names come from ScreenScraper, XboxUnity and Xbox.com.
- **Game details**: play, favourite, cover, background and name, title updates, saves and content, move to another section, hide, lock with a PIN, and delete a game from the drive (with a confirmation: A held 2 seconds).
- **LAIKA Media**: TV, Pluto TV, radio, films and series from the Internet Archive, your own videos.
- **Social (LAIKA 64 Online)**: your inbox, friend requests, friends, who is online (flag, what they play, hours played, ping; add a friend or write to one), the general chat, the rankings (LAIKA 64 and Xbox 360 games, weekly and all time) and search.
- **LAUNCH's plugin** (a DashLaunch plugin, loaded at power-on):
  - in the Guide: CPU, GPU, RAM and case temperatures in ºC and ºF, and a LAIKA Online button with who is online;
  - inside any game: LAIKA 64 invitations, messages and friends coming online;
  - the time played in Xbox 360 games, for the Xbox 360 ranking.
- **Ajustes** in LAIKA 64's style: appearance, backgrounds, music and sounds, library, LAIKA Online, console (fans, temperatures, FTP, updates, backup, parental control, LAUNCH's plugin), tools (files, DashLaunch's plugins) and community.
- **Quick settings with START**: music, volume, FTP, do not disturb, background, fans, files, turn off or restart.
- **9 languages**: Spanish, English, Portuguese, French, German, Italian, Russian, Arabic and Chinese (simplified and traditional).

## Building

Visual Studio 2010 and the Xbox 360 SDK are needed. `build.ps1` builds `platform\xbox360\Release\laika_launch.xex`; `build_release.ps1` also builds the plugin (`platform\xbox360\plugin`) and writes the release files (`release\default.xex`, `laika_plugin.xex`, their `.sha1` and the zip).

ScreenScraper needs a developer account: put its keys in `platform/xbox360/xb_ss_secret.h` (not in the repository); without it LAIKA Launch still scrapes from XboxUnity and Xbox.com.

## Credits and licence

LAIKA Launch is free software under the GNU General Public License v2 (`LICENSE`). Code and data from other projects are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

- Discord: https://discord.gg/zHKbWZjRmQ
- Patreon: https://patreon.com/LAIKA64
