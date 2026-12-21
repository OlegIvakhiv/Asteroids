# Audio integration (AudioSystem 1.0)

Written against commit `aae2133`. Every file in this package is a **complete replacement** at the same path. Nothing else in the repo changes.

## What's in the package

| Path | Status | What changed |
|---|---|---|
| `Include/systems/AudioSystem.hpp` | **new** | The whole audio side: `sounds.lua` loader, 32-voice pool, buses, watchers |
| `scripts/sounds.lua` | **new** | 151 sounds: files, gain, caps, priority, `peak_at` for tells. F5 reloads it |
| `assets/sfx/*.wav` | **new** | 193 files, mono, 44.1 kHz (copied to the build by the existing assets step) |
| `Include/core/EntityManager.hpp` | +39 | `SoundEvent`, the `sounds` queue, `sfx()` / `sfxUi()`; `spawnScrap` raises `scrap.drop` |
| `Include/core/SystemManager.hpp` | +15 | Owns `m_audioSystem`; init/restart/F5; `updateAudio()`; raised sounds survive `restart()` |
| `Include/systems/DamageSystem.hpp` | +40 −7 | Parry type, stone vs metal hits, field breaks, deaths, kinetic, shoulder bash, wrong-tool parry, rock on hull |
| `Include/systems/WeaponSystem.hpp` | +3 | One line per Rift detonation mode |
| `Include/systems/MenuSystem.hpp` | +61 | Terminal sounds (boot, cursor, confirm, fold, SEALED, ENGAGE, pause, game over) |
| `Include/utils/ShadowWorld.hpp` | +3 | Clears its own sound queue every pass (feed/doctrine stay silent for now) |
| `src/game.cpp` | +1 | `manager.updateAudio(dt);` after `manager.update(dt);` |
| `CmakeLists.txt` | ±2 | `SFML 3 COMPONENTS Graphics Audio`, links `SFML::Audio` |
| `A_New_new_game_2.0.vcxproj` | +5 −4 | `sfml-audio-s.lib` was already linked; added its static decoders `FLAC.lib; vorbisenc.lib; vorbisfile.lib; vorbis.lib; ogg.lib` (they live in `sfml/lib`). Without them the first `SoundBuffer` use fails to link |

`AISystem`, `InputSystem`, `VentQTESystem`, `TurretSystem`, `ScrapSystem`, `HudSystem`: **untouched**.

## How it works (one page)

**Raised.** At the line where something happens, a system calls `m_em->sfx("rock.break.large", pos)`. This is the same raise-then-drain shape as `codexKills`. It's used only where that line alone knows *what* happened: which of the six parries landed, the Rift detonation mode, stone or metal, which death.

**Watched.** Almost everything else is already state in components. `AudioSystem` keeps last frame's copy and plays on the **edge**: `RamState::Windup`, `BashState`, `DuelShift::FeintBreak`, `DuelAttack::LancerLock`, `frenzyState`, `qteResult`, `dodgeVerdictFlash`, `weaponOverheated`, `riftBoltInFlight`... It reads the exact fields the renderer reads, so a sound cannot drift from its visual. That's why `AISystem` needed no edits.

**Tells are time-aligned.** Each tell has `peak_at` in `sounds.lua` (the lunge, the lock click, the release). When a windup starts, the sound is offset (shorter windup) or delayed (longer windup) so its peak lands on the frame the attack fires. It reads the windup from the component (`bashDuration`, `ramDuration`, `duelAtkDuration`...), so **retuning a windup in Enemy.lua keeps the cue on the lunge**. The Rift charge uses the same rule: it starts partway into the file and peaks on release.

**Loops are keep-alive.** A watcher asks for a loop every frame it should play. A loop that stops being asked for fades out. Loops are keyed by **persistent entity id**, never by index, so swap-and-pop can't hand an engine loop to the wrong ship.

**Buses.**
- World sounds are panned and attenuated from the camera (`hear_radius` 1900 px).
- They slide down with hitstop/slow-mo, except the player's rewards (parry, perfect dodge, vent). The parry plays *during* its own hitstop and must not be buried.
- Under the pause screen the world is muffled (low-pass) and ducked.
- In the terminal the world is silent. UI sounds are none of these.

**Limits.**
- 32 voices.
- `max_voices` per sound: the next one restarts the oldest copy.
- When the pool is full, a sound may only steal a *less* important one (`priority` 1 = tells, 5 = ambience), and never a loop.
- One shot sound per gun per frame: a Barge fan of six is one report.

## Where each sound comes from

| Sound | Source |
|---|---|
| Engine, turbo (ignite/sustain/release), energy dry | watched: `isTurbo`, `overheatTimer`, body speed |
| Dash (light/medium/heavy by `kit.hullClass`), phase-through | watched: `dashTimer`, `dodgePhased` |
| Perfect dodge / perfect bash (+1 semitone per chain) | watched: `dodgeVerdictFlash`, `dodgeVerdictBash`, `dodgeChain` |
| Plasma (hot variant from 60 % heat) | watched: new player bullets |
| Plasma hits: stone / metal | raised: `DamageSystem::spawnHitFx` (`metallic`) |
| Heat lock/unlock, vent loop/tick/results, overdrive | watched: `weaponOverheated`, `qteActive`, `qteDir`, `qteResult`, `overdriveTimer` |
| Rift charge (aligned) / fire / flight / ready | watched: `riftCharging`, `riftBoltInFlight`, `riftCooldown` |
| Rift burst / hijack / overload | raised: `WeaponSystem::detonate` |
| Parry raise / whiff | watched: `isParrying`, `parryWhiffRecovery` |
| Parry rock / round / bash / lance / rocket / bomb | raised: `onParrySuccess(..., sfx)`, one per caller |
| Parry vs amber (wrong tool) | raised: ram-invulnerable branch |
| Hull hit (minor/normal/heavy by damage), poise chip/break, hull low, death | watched: HP delta, `poiseHitFlash`, `staggerTimer`, player entity gone |
| Rock on hull | raised: contact branch (suppresses the generic hull hit) |
| Kinetic hit, shoulder bash | raised: `DamageSystem` |
| Rock / salvage / wreck / magma / core breaks | raised: `sfxFieldBreak()` (tier, `metallic`, `isExplosive`) |
| Scrap drop / pickup (rising per burst) | raised: `spawnScrap`; watched: `em.scrap` |
| ALERT / COMBAT / lost / stun / tumble / ambush wake (aligned) | watched: `visualState`, `alertIcon`, `stunTimer`, `staggerTimer`, `dormant` |
| Shot telegraph (aligned) and enemy shots by archetype | watched: `telegraphActive`; new enemy bullets |
| BASH windup (aligned, nearest of 0.40/0.37/0.34) | watched: `BashState::Windup` |
| RAM windup / re-aim / Barge (aligned), charge loop | watched: `RamState`, `ramDuration` |
| Storm spin/spray/recover, Barge turret/shotgun/summon | watched: `stormActive`, `turretAngle`, `shotgunState`, `summonState` |
| Bloodseeker feint, cancel, dive, disengage, execution, Lancer, cone | watched: `duelShift`, `duelAttack`, `duelTrick` |
| Maniac rockets/skid/blast, mines (drop/arm/fuse/blast/fizzle), toss | watched: rocket/mine bullets |
| Maniac ignite (aligned) + laugh, charge loop, **beep once per blink** | watched: `frenzyState`, `frenzyBlinkHz` |
| Enemy deaths (standard / visceral / Barge / Bloodseeker), Maniac blast | raised: `spawnEnemyDeath`, `blowUpManiac` |
| Death-chaos bed / end | watched: any `feralTimer` |
| Magma / core hum nearby, homing projectiles | watched: field objects |
| Zone bed (Open Space / Scrapyard + Citadel) | watched: `ZoneState::def()->key` |
| Terminal | `MenuSystem::soundEdges()` |

## Tuning

Everything is in `scripts/sounds.lua`. **F5 reloads it.**
- `gain` is where loudness lives (all files peak at −1 dBFS). The loops' gains are set from measured loudness so beds sit about 15–20 dB under the hits.
- `audio.master` is the future MACHINE RITES slider.
- A typo in an id prints `[Audio] no sound 'x'` once. It does not fail silently the way `get_or` would.

## Test, in this order

1. **Boot.** CRT thunk, then a teletype burst per log line, a low drone on MACHINE SPIRIT ROUSED, and the greeting.
2. **Menu.**
   - The cursor ticks on keys *and* mouse.
   - SEALED rows buzz.
   - ENGAGE is a heavy clamp release.
3. **Flight.**
   - The engine opens up with speed.
   - Turbo catches, roars and releases.
   - Each hull class dashes differently.
4. **Tells.** Dev-spawn a Berserker. The **BASH scrape must peak exactly on the lunge** and the **RAM growl must end on the charge**. If either is early or late, `peak_at` for that file is off. Fix the number in `sounds.lua`, not the code.
5. **Parry each thing.** You should hear six different answers: rock, round, bash, Lancer, rocket and thrown Maniac.
6. **Maniac charge.** The beep should speed up as he closes, in lockstep with his blink.
7. **Pause.** The fight should go muffled and quiet, then come back on resume.
8. **Busy fight** (KILL ALL, many rocks). Nothing should stack into mush; rocks are capped at 3–4 at once.

## Not done yet

- **Voices.** `voice.maniac.laugh` is raised on ignite but not in the table yet (there's a commented row in `sounds.lua`). Barks and bosses come later.
- **Feed / doctrine audio.** ShadowWorld drops its sounds. Next step: the feed through a quiet radio filter, and doctrine with full audio (it teaches the tells).
- **Not hooked yet:**
  - `scrap.expire`
  - `rock.collide`
  - `player.ram.rock`
  - `term.intercept.*`
  - `term.corruption.caution`
  - `term.codex.entry`
  - `term.refit.mount`
- **Compile check only.** Checked with g++ and clang (syntax, `-Wall -Wextra`) against this repo's own SFML 3, Box2D and sol2 headers. **Not linked or run with MSVC here.** First build on Windows is the real test.
