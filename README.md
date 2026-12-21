# VOID HUNTER

**A roguelike space-combat game with timing-based melee, a ship you design yourself, and something wrong at the edge of the map.**
Built from scratch in C++17 on a custom Entity-Component-System, with Box2D physics and a fully Lua-scriptable gameplay layer.

[![Build](https://github.com/OlegIvakhiv/Asteroids/actions/workflows/build.yml/badge.svg)](https://github.com/OlegIvakhiv/Asteroids/actions/workflows/build.yml)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux-informational)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

<!-- HERO GIF: replace with a fresh gameplay recording, e.g.
![Void Hunter gameplay](docs/media/hero.gif)
-->

> **Status:** in active development. The current build is an endless test loop of generated sectors; the planned demo is three levels with Rakshari bosses and a final encounter with the Void.

---

## Contents

- [Play it](#play-it) · [Controls](#controls) · [What's in the game](#whats-in-the-game) · [Troubleshooting](#troubleshooting)
- For developers: [Tech stack](#tech-stack) · [Architecture](#architecture) · [Build from source](#build-from-source) · [Modding with Lua](#modding-with-lua) · [Engineering notes](#engineering-notes)

---

## Play it

**[⬇ Download the latest release](https://github.com/OlegIvakhiv/Asteroids/releases/latest)**. Nothing to install: no Visual C++ Redistributable, no runtime libraries.

| | Windows 10 / 11 (64-bit) | Linux (64-bit) |
|---|---|---|
| **Download** | `VoidHunter-windows-x64.zip` | `VoidHunter-linux-x64.tar.gz` |
| **Run** | Unzip, double-click `VoidHunter.exe` | `tar -xzf VoidHunter-linux-x64.tar.gz`<br>`./VoidHunter-linux-x64/VoidHunter` |
| **Needs** | Any GPU with OpenGL drivers | Ubuntu 22.04+, Debian 12+, Fedora 36+ or similar, with OpenGL drivers |

Unzip it into a normal folder (Desktop, Documents, a Games folder) rather than *Program Files*: the game saves your ships and progress next to itself.

---

## Controls

| Key | Action |
|---|---|
| `W` `A` `S` `D` | Thrust and strafe |
| Mouse | Aim |
| `LMB` | Fire primary weapon |
| `RMB` | Rift Bolt: hold to charge, release to fire, press again to detonate |
| `Q` / mouse wheel | Swap primary loadout |
| `Space` | Dash / dodge |
| `R` | Parry |
| `Left Shift` | Turbo (drains energy) |
| `E` | Vent the overheated weapon (timing mini-game) |
| `1` – `8` | Use belt consumables (repair kit starts in slot 1) |
| `I` | Inventory and equipment (pauses the run) |
| `M` | Sector map |
| `Esc` | Pause / back |
| `F11` | Toggle fullscreen |

Every gameplay key can be rebound in `scripts/player.lua` (`key_bindings`).

---

## What's in the game

You're a contract hunter in the **Derant Rim**, taking work from a faceless employer and flying a ship you built yourself.

**Combat built on timing.** Dodges and parries are the core verbs, closer to Sekiro than to a twin-stick shooter. A parried rocket hunts down a random enemy, and a parried asteroid flies off like a billiard ball. Weapons overheat, and venting cleanly is its own skill check. The charged **Rift Bolt** detonates on command, and setting it off against a rock sends the rock homing in on your enemies.

**Enemies that read you back.** The Rakshari scavenger crews (Wardogs, Raiders, Berserkers, Maniacs, Barges, Bloodseekers) hunt with vision cones and suspicion. They commit to manoeuvres, telegraph their shots and dodge yours. Crews come in ranks, and a **Dreadnought** boss holds its own arena.

**Loot and builds.** Gear drops in five rarity tiers: primary and heavy weapons, plating, deflector shields, cores and rigs. Rakshari faction gear brings their brutal tricks to your ship. Consumables go on an 8-slot belt.

**A ship you design.** In the **Refit Bay** you draw your own hull. Its stats come from real physics: mass from area, acceleration from thrust. Guns and drives mount according to the shape. Repaint it, save designs to your hangar, and fly them.

**Generated sectors.** Each sector is built from zone archetypes (asteroid fields with explosive magma rocks, open space, scrapyards) and dotted with guarded points of interest. Kills drop **scrap**, and too much noise brings **bounty hunters** after you.

**A terminal for a menu.** The main screen is a dark-future terminal: a cold-start boot sequence, a live feed of real AI pilots fighting in the background, and a codex of everything you've met.

<!-- GAMEPLAY GIFS: add 2–3 short clips here, e.g.
![Parry](docs/media/parry.gif)
![Refit Bay](docs/media/refit.gif)
![Boss fight](docs/media/dreadnought.gif)
-->

---

## Troubleshooting

| Problem | Fix |
|---|---|
| Windows says *"Windows protected your PC"* | The exe isn't code-signed yet. Click **More info → Run anyway**. |
| **Black screen on an AMD Radeon card** | In AMD Software (Adrenalin), turn **Radeon Image Sharpening** off, for the game or globally. |
| Linux: `Permission denied` when starting | `chmod +x VoidHunter`, then run it again. |
| No sound | The game keeps running without an audio device; check your system's output device. |
| Settings or ships aren't saved | Move the game out of a read-only folder such as *Program Files*. |

---

## Tech stack

| Layer | Tech |
|---|---|
| Language | C++17 |
| Rendering & audio | SFML 3.0 |
| Physics | Box2D 3.1 |
| Scripting | Lua 5.4 + sol2 3.5 |
| Architecture | Entity-Component-System (struct-of-arrays) |
| Build | CMake 3.21+ with presets, vcpkg (manifest mode) |
| CI / releases | GitHub Actions: Windows (MSVC) and Linux (GCC) |

## Architecture

```
scripts/*.lua ──► EntityFactory ──► EntityManager (SoA component storage) ──► Systems
                                                                              (Physics, AI, Weapon, Damage,
                                                                               Zone, Loot, Render, Hud, ...)
```

- **35 systems** implement a common `ISystem` interface (`init` / `update`). Each receives its dependencies through a `SystemContext` rather than global state, and `SystemManager` owns and drives them every frame.
- **Struct-of-arrays storage with swap-and-pop removal.** Destroying an entity moves the last element of every component vector into the freed slot and pops it, which is O(1) instead of shifting arrays. That matters in a game spawning and despawning dozens of rocks, rounds and fragments per second.
- **Stable entity IDs.** Cross-entity references (targets, owners, tethers) use persistent IDs rather than vector indices, so nothing breaks when arrays reorder mid-frame.
- **Stats from geometry.** A ship's mass, thrust and agility are derived from its hull polygon by `ShipDesign`, so player-made and enemy ships obey the same rules.
- **Shadow worlds.** The menu's live feed and the tutorial scenes run a second, hidden instance of the real game (spawner, AI and physics) rendered into a texture.

## Build from source

Everything (SFML, Box2D, Lua, sol2) is installed automatically by **vcpkg** on the first configure. Expect 10–20 minutes the first time; later builds take seconds.

### Windows

**Requirements**
- **Visual Studio 2022** with the *Desktop development with C++* workload, which includes CMake
- **vcpkg**, with the `VCPKG_ROOT` environment variable pointing to it:
  ```powershell
  git clone https://github.com/microsoft/vcpkg C:\vcpkg
  C:\vcpkg\bootstrap-vcpkg.bat
  setx VCPKG_ROOT C:\vcpkg
  ```

**Build**
- **Visual Studio:** double-click `game\open_in_vs.bat`. It generates `VoidHunter.sln` and opens it; press **F5**.
- **Command line:**
  ```powershell
  cd game
  cmake --preset windows
  cmake --build --preset windows-release
  ```
  The game lands in `game\out\build\windows\Release\`.

### Linux

```bash
sudo apt install build-essential cmake ninja-build pkg-config git curl zip unzip tar \
     libx11-dev libxrandr-dev libxcursor-dev libxi-dev libudev-dev libgl1-mesa-dev \
     autoconf autoconf-archive automake libtool
git clone https://github.com/microsoft/vcpkg ~/vcpkg && ~/vcpkg/bootstrap-vcpkg.sh
export VCPKG_ROOT=~/vcpkg

cd game
cmake --preset linux
cmake --build --preset linux-release
./out/build/linux/VoidHunter
```

### Releases

Pushing a version tag builds both platforms on GitHub and publishes them on the Releases page:

```bash
git tag v0.9.0
git push origin v0.9.0
```

### Project layout

```
.github/workflows/build.yml   Windows + Linux builds, releases on v* tags
game/
├─ CMakeLists.txt             build definition
├─ CMakePresets.json          windows / linux presets
├─ vcpkg.json                 library list
├─ open_in_vs.bat             generate + open the Visual Studio solution
├─ cmake/                     Solution Explorer folder layout
├─ src/                       entry point
├─ Include/
│  ├─ core/                   ECS: EntityManager, EntityFactory, SystemManager
│  ├─ systems/                gameplay, AI, rendering and UI systems
│  └─ utils/                  ship design, generation, terminal UI, config
├─ scripts/                   Lua: player, enemies, items, zones, sounds...
└─ assets/                    font, sound effects, UI sprites
```

## Modding with Lua

Gameplay values live in Lua: ship stats, weapons, enemy archetypes and hull shapes, items and rarities, zones, points of interest, sounds and key bindings. Press **F5** in game to reload every script without restarting.

```lua
-- scripts/player.lua
engine_power = 150.0     -- base thrust
bullet_speed = 800.0
fire_rate    = 0.2
max_hp       = 100

key_bindings = {
    dash  = "Space",
    parry = "R",
    vent  = "E",
    -- ...
}
```

Debug builds read `scripts/` straight from the source tree, so an edited file is live on the next F5.

## Engineering notes

| Problem | Fix |
|---|---|
| Fast rounds tunnelling through asteroids | Box2D continuous collision (`isBullet = true`) for projectiles |
| Entity references breaking after swap-and-pop | All cross-entity references use persistent IDs, never vector indices |
| Component vectors drifting out of sync | Hard rule: every component vector is swapped and popped in `destroyEntity` |
| Holding F5 re-parsed every script every frame | Edge-detected input for one-shot actions |
| UI dead after a window resize | UI view rebuilt every frame from the live window size, not the size at creation |
| Game only built on the author's PC | Hardcoded paths replaced by vcpkg manifest + CMake presets; static MSVC runtime so players need no redistributable |
| Linux build loading the wrong script | `Enemy.lua` vs `enemy.lua`: Windows ignores case, Linux doesn't. File names now match the code exactly |
| Black screen on some AMD cards | Traced to the driver's Radeon Image Sharpening override, which conflicts with the game's OpenGL rendering; documented under Troubleshooting |

---

## Author

**Oleg Ivakhiv**: design, direction, QA and code.
Void Hunter started as a single-file Asteroids clone for a university course and grew into a deep dive into engine architecture, ECS design and real-time systems programming in C++.

## License

[MIT](LICENSE) for the code, scripts and assets. The *Upheaval* font (`game/assets/upheavtt.ttf`) and the third-party libraries keep their own licenses; release downloads include them in `third_party_licenses/`.

## References

- [SFML 3.0 documentation](https://www.sfml-dev.org/documentation/) · [Box2D v3 documentation](https://box2d.org/documentation/) · [sol2 documentation](https://sol2.readthedocs.io/) · [Lua 5.4 reference manual](https://www.lua.org/manual/5.4/)
- Gregory, J. *Game Engine Architecture*, 3rd ed. CRC Press, 2018
- Nystrom, R. *Game Programming Patterns*, 2014 ([gameprogrammingpatterns.com](https://gameprogrammingpatterns.com/))
- Fabian, R. *Data-Oriented Design*, 2018 ([dataorienteddesign.com](https://www.dataorienteddesign.com/dodbook/))
