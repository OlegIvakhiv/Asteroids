/**
 * components.hpp
 *
 * All the data structures ("components") attached to game entities.
 * These are plain data only — no logic. They live in parallel vectors
 * inside EntityManager, one vector per component type, so that all the
 * data for entity index N is spread across transforms[N], renders[N],
 * physics[N], etc.
 *
 * Author: Oleg Ivakhiv
 * Version: 1.1
 */

#pragma once

#include <SFML/Graphics.hpp>
#include <box2d/box2d.h>
#include "ShipDesign.hpp"   // ship::KitProfile -- pure data, no rendering/Box2D
#include "ShipLivery.hpp"   // ship::Livery -- paint, decals, cockpit

 // ============================================================================
 // COLLISION SHAPE DATA (for debug drawing only)
 // ============================================================================

 // Stores what a Box2D collision shape looks like, purely so DebugSystem can
 // draw it. Box2D itself doesn't need this — it's a copy kept on the side.
struct PhysicsShapeData {
    enum class Type { None, Circle, Polygon } type = Type::None;

    // Used when type == Circle
    float radius = 0.f;

    // Used when type == Polygon. Vertices are in local space, in pixels.
    std::vector<sf::Vector2f> vertices;

    // Offset from the body's origin (almost always {0,0})
    sf::Vector2f offset;
};

// Which scripted dash animation the player is currently playing.
enum class DashAnim : uint8_t {
    None = 0,
    BankLeft,        // Side dash left  — tail swings out
    BankRight,       // Side dash right — tail swings out
    SpinBack,        // Backward dash — full spin
    WiggleForward    // Forward dash — tail wiggle
};

// ============================================================================
// TRANSFORM — position, movement, rotation
// ============================================================================

struct TransformComponent {
    uint32_t entityId = 0;              // Persistent ID (survives vector reshuffling)
    sf::Vector2f position;              // World position, pixels
    sf::Vector2f velocity;              // Pixels/sec
    sf::Vector2f acceleration;          // Pixels/sec^2
    float rotation = 0.f;               // Degrees

    // ---- Visual-only offsets ----
    // These NEVER affect physics or gameplay. They exist so animation systems
    // (dash banking, hit shudder, idle bob, etc.) can distort how a ship LOOKS
    // without touching its actual transform.
    float        visualOffsetAngle = 0.f;   // Extra rotation on top of `rotation`
    sf::Vector2f visualPivot = { 0.f, 0.f }; // Local point that offset rotates around
    sf::Vector2f visualScale = { 1.f, 1.f }; // Local squash/stretch
};

// ============================================================================
// PLAYER — everything specific to the player ship
// ============================================================================

/**
 * @brief What the fitted gear does to the ship, ready to multiply (Stage 6.4).
 * InventorySystem fills it every logic pass from the fitted items' rolls;
 * every system that owns a number reads its own field. The defaults change
 * nothing, so a ship with no gear -- and every ShadowWorld ship -- flies as
 * before.
 */
/// Named Rig and faction gear effects (6.7): bits of PlayerComponent::fx.
namespace fx {
    enum : std::uint32_t {
        TALLY = 1u << 0, ECHO = 1u << 1, VENT_CHOIR = 1u << 2, STATIC_HOARD = 1u << 3,
        RIFT_SIPHON = 1u << 4, AFTERIMAGE = 1u << 5, DRIFT_GYRO = 1u << 6, GRAVE_MAGNET = 1u << 7,
        LAST_BREATH = 1u << 8, HOLLOW_HEART = 1u << 9, TROPHY = 1u << 10, GLAND = 1u << 11,
        BLOODRAGE = 1u << 12, GRUDGE = 1u << 13, RAM_DRIVE = 1u << 14, BLOOD_DIVE = 1u << 15,
        FUSION_CHOKE = 1u << 16, WHISPER = 1u << 17, KENNEL = 1u << 18,
        CORRUPTS = 1u << 19,   ///< a Void item is fitted: the pilot corrupts (6.8b)
    };
}

struct GearMods {
    float hullMul = 1.f, resist = 0.f;                     // max hull x, resistance 0..1 (combined with class)
    float energyFlat = 0.f, energyMul = 1.f, regenMul = 1.f;
    float thrustMul = 1.f, turboPowerMul = 1.f, turboDrainMul = 1.f, turnMul = 1.f;
    float dashCostMul = 1.f, dashDistMul = 1.f, iframesMul = 1.f;
    float shotEnergyMul = 1.f, plasmaDmgMul = 1.f, fireRateMul = 1.f, projSpeedMul = 1.f;
    float riftDmgMul = 1.f, riftChargeMul = 1.f, riftRadiusMul = 1.f;
    float heatCapMul = 1.f, coolingMul = 1.f, ventWindowMul = 1.f, overdriveAdd = 0.f;
    float poiseMul = 1.f, staggerMul = 1.f, parryWindowMul = 1.f, parryReflectMul = 1.f;
    float kineticMul = 1.f, meleeMul = 1.f;                // melee = ram + shoulder bash
    float magnetMul = 1.f, scrapGainMul = 1.f;
    // Deflector. kind: 0 none, 1 regenerating shield, 2 Scrap Bulwark (repairs from scrap)
    int   shieldKind = 0;
    float shieldCap = 0.f, shieldRegen = 0.f, shieldDelay = 3.f, shieldBreak = 6.f, shieldOverflow = 0.5f;
    float bulwarkPerCube = 2.f;   // Scrap Bulwark: shield per scrap cube
    float thorns = 0.f;           // Spiked Ram: share of melee damage taken sent back (6.7)
    // 6.8 slot-pool stats
    float rangeMul = 1.f;         // Primary reach (round life / fixed ranges)
    float heatCutMul = 1.f;       // weapon heat, every gun
    float cooldownMul = 1.f;      // Heavy cooldown
};

struct PlayerComponent {
    uint32_t entityId = 0;

    // ---- Dash ----
    float dashCooldown;                 // Time left until dash is available again
    float dashMaxCooldown;              // Total cooldown after a dash

    // ---- Dodge burst (refit ships; see ClassTuning.hpp) ----
    // A controlled burst, not a velocity kick: velocity is driven along an
    // ease-out curve for dashDuration, then handed back. Distance is exact
    // and independent of linear damping.
    float        dashTimer = 0.f;       // >0 while the burst is running
    float        dashDuration = 0.f;
    float        dashPeakSpeed = 0.f;   // px/s at the start of the curve
    float        dashExitSpeed = 0.f;   // px/s the burst ends on (the carry)
    float        dashEntrySpeed = 0.f;  // px/s along dashDir before the dodge; drift returns to it
    float        dashDriftTimer = 0.f;  // >0 while momentum bleeds off after the burst
    float        dashDriftDuration = 0.f;
    sf::Vector2f dashDir;
    float        dashEnergyCost = 30.f; // Written every frame by InputSystem; HUD reads it

    // ---- Dash animation (driven by ShipAnimSystem) ----
    DashAnim dashAnim = DashAnim::None;
    float    dashAnimTimer = 0.f;       // Counts down
    float    dashAnimDuration = 0.f;    // Total duration, used to normalise progress

    // ---- Energy / turbo ----
    float energyDrive = 100.f;          // Current energy (0-100)
    float maxEnergyDrive = 100.f;
    float overheatTimer = 0.f;          // >0 = engine overheated, energy can't regen
    bool isTurbo = false;

    // ---- Parry ----
    bool isParrying = false;            // Currently mid-parry animation
    float parryTimer = 0.f;             // Active parry window (can actually deflect)
    float parryAnimTimer = 0.f;         // Visual spin duration (longer than the window)
    float parryCooldown = 0.f;
    float parryMaxCooldown = 2.0f;
    float parryStartRotation = 0.f;

    // ---- Shooting ----
    float shootTimer = 0.f;             // Cooldown before next shot

    // ---- Rift Shot (charged shot) ----
    bool riftCharging = false;
    float riftChargeTimer = 0.f;
    float riftCooldown = 0.f;           // Seconds until the Rift can charge again
    float riftCooldownMax = 0.f;        // For the HUD sweep
    uint32_t riftBoltEntityId = 0;      // EntityId of the live bolt (0 = none in flight)
    bool riftBoltInFlight = false;

    // ---- Parry whiff (parried and hit nothing) ----
    bool parryHitSomething = false;     // Set by DamageSystem if the parry connected
    bool parryWhiffRecovery = false;    // True during the recovery window
    float parryWhiffTimer = 0.f;

    // ---- Stagger / knockdown ----
    bool  isStaggered = false;          // True during EITHER tumble or recovery
    float staggerTimer = 0.f;           // Tumble phase remaining — no control at all
    float staggerDuration = 0.f;
    float staggerRecoverTimer = 0.f;    // Recovery remaining — aim only
    float staggerRecoverDuration = 0.f;
    float staggerSpinSpeed = 0.f;       // deg/sec, signed, decays over the tumble
    float staggerImmuneTimer = 0.f;     // >0 = cannot be knocked into a new tumble (anti-stunlock)

    // ---- Poise (class feel; InputSystem writes the tuning every frame) ----
    // Legacy defaults (poiseMax 0, scales 1) reproduce the old stagger exactly.
    float poise = 0.f;
    float poiseMax = 0.f;
    float poiseRegen = 0.f;
    float poiseDelay = 0.f;
    float poiseRegenTimer = 0.f;        // counts down after a hit; regen when <= 0
    float knockbackScale = 1.f;
    float tumbleScale = 1.f;
    bool  hyperarmor = false;           // true while a hyperarmor dodge burst runs
    float damageTakenScale = 1.f;       // 1 - passive damage reduction
    float hyperarmorDamageScale = 1.f;  // extra multiplier while hyperarmor is up
    bool  shoulderUsed = false;         // this dodge already bashed something
    float poiseHitFlash = 0.f;          // HUD: absorbed a hit
    float poiseBreakFlash = 0.f;        // HUD: poise broke
    float parryWindowTotal = 0.f;       // The window THIS parry opened with (class-scaled)

    // ---- Parry success feedback ----
    float parryFlashTimer = 0.f;        // Hull flashes white while > 0

    // ---- Weapon heat (separate system from engine overheat) ----
    float weaponHeat = 0.f;
    float maxWeaponHeat = 100.f;
    float heatCoolDelay = 0.f;          // Grace period before it starts cooling
    bool  weaponOverheated = false;     // True = firing locked until it vents

    // ---- Hull-derived (written by EntityFactory from ShipDesign) ----
    float        enginePower = 150.f;   ///< Legacy readout; movement reads `kit`
    sf::Vector2f gunMounts[4];          ///< Local pixels, where shots originate
    int          gunMountCount = 0;

    // ---- Refit kit ----
    // Everything the starting gear reads from the hull. `kit.valid == false`
    // (the legacy createPlayer path) means every system keeps its pre-refit
    // behaviour, so the attract-mode ship and old saves cannot break.
    ship::KitProfile kit;

    // ---- Decorative model (refit ships) ----
    // What the player SEES. The hitbox stays in RenderComponent::shape, whose
    // transform and colours the renderer reuses so every flash, squash and
    // parry effect lands on the model too. Empty = draw the hitbox as before.
    std::vector<sf::Vector2f> modelOutline;   // local px, ring order
    std::vector<sf::Vector2f> modelTris;      // local px, 3 per triangle

    // ---- Livery: paint, decals, cockpit. Defaults are the stock colours. ----
    ship::Livery livery;
    int   plasmaCycle = 0;              ///< Next primary gun in the firing rotation
    float yawDriftVel = 0.f;            ///< deg/s. Off-axis thrust and recoil feed it; aim fights it.

    // ---- Overheat vent QTE ----
    bool  qteActive = false;
    float qtePos = 0.f;            // 0..1 marker position along the bar
    float qteDir = 1.f;
    float qteSpeed = 1.30f;        // Sweeps per second
    float qteGoodCenter = 0.5f;    // Re-randomised every attempt
    float qteGoodHalf = 0.105f;    // Blue zone half-width
    float qtePerfectHalf = 0.028f; // Yellow zone half-width
    float qteTimeout = 0.f;
    int   qteSweeps = 0;
    int   qteResult = 0;           // 0 none, 1 perfect, 2 good, 3 miss
    float qteResultFlash = 0.f;    // Drives the HUD verdict readout
    int   qteStreak = 0;           // Consecutive perfects -> faster marker

    // ---- Overdrive (the perfect-vent reward) ----
    float overdriveTimer = 0.f;    // Heat cannot rise while > 0

    // ---- Parry re-arm (every bullet / ship parry; DamageSystem::onParryRearm) ----
    float parryChainTimer = 0.f;   // >0: the chain is still live
    int   parryChain = 0;          // Consecutive re-arms; each grants fewer i-frames

    // ---- Perfect dodge (refit ships) ----
    // A dodge whose i-frames actually ATE an enemy attack refunds its energy
    // and re-arms on the spot (DamageSystem::onDodgeAte). Classes without a
    // shoulder bash also PHASE through enemy hulls for the i-frames.
    float    dodgeIframeTimer = 0.f;   // >0: inside THIS dodge's i-frames
    bool     dodgeAte = false;         // this dodge already paid out
    bool     dodgePhased = false;      // enemy collisions are off right now
    uint64_t dodgeSavedMask = 0;       // the mask to restore
    int      dodgeChain = 0;           // consecutive paid-out dodges
    float    dodgeChainTimer = 0.f;    // >0: the chain is still live
    float    dodgeTrailTimer = 0.f;    // >0: a perfect dodge is still shedding ghosts
    float    dodgeTrailTick = 0.f;
    float    dodgeVerdictFlash = 0.f;  // HUD "PERFECT DODGE" readout
    bool     dodgeVerdictBash = false; // ...it was a PERFECT SHOULDER BASH

    // ---- Exploration: CRUISE vs HUNT (CruiseSystem) ----
    // 0 = HUNT (an enemy is on you), 1 = full CRUISE. Drops to 0 the instant
    // something engages, fades back in over cruise.fade_in once it is over.
    // InputSystem scales turbo force and drain by it, WeaponSystem shot cost.
    float cruise = 0.f;
    bool  cruiseBlocked = false;       // a dense sub-zone (zones.lua cruise = false)
    int   huntedBy = 0;                // enemies engaged right now (HUD)

    // ---- Repair kits (RepairSystem) ----
    // A kit on the belt (keys 1-8) starts it: the hull slowly mends by half its
    // max. While it runs the ship crawls and cannot shoot or parry (the dodge
    // still works); any hit stops it, and the rest of that kit is lost. The
    // kits themselves live in the inventory (EntityManager::inv).
    bool  repairing = false;
    float repairLeft = 0.f;            // hp still to give
    float repairPulse = 0.f;           // drives the yellow outline

    // ---- Inventory (InventorySystem) ----
    // Equip load band: 0 free, 1 HEAVY (dodge drops a tier), 2 OVERLOADED
    // (half thrust, no dodge). InputSystem reads it.
    std::uint8_t loadBand = 0;
    std::uint8_t primaryLoadout = 0;   // 0 = A, 1 = B
    float swapTimer = 0.f;             // Primary swap in progress: LMB holds fire
    // The weapons actually flying: catalogue def ids, written by
    // InventorySystem every pass (ids, not strings: every entity carries a
    // PlayerComponent). -1 or a stock gun = WeaponSystem's own plasma / Rift;
    // anything else is ArmsSystem's (6.5). Scale = rarity on its damage.
    std::int16_t primaryDef = -1, heavyDef = -1;
    bool  primaryStock = true, heavyStock = true;
    float primaryScale = 1.f, heavyScale = 1.f;
    // 6.8: the tier's SECONDARY scale (fire rate, speed, range; charge and
    // cooldown shorter), and where the cursor is (barrels converge on it).
    float primaryScale2 = 1.f, heavyScale2 = 1.f;
    sf::Vector2f aimWorld{ 0.f, 0.f };
    bool  aimValid = false;
    bool  aimEdge = false;     ///< cursor at the screen's rim: aiming past the screen, converge far
    // Belt consumables
    float regenBoostTimer = 0.f;       // fusion cell: energy regen x regenBoost
    float regenBoost = 1.f;
    float droneHealLeft = 0.f;         // drone worker: hp still to give
    float droneHealRate = 0.f;         // hp per second
    // The frame's own max hull / energy before gear (set on the first logic
    // pass). InventorySystem applies the gear on top of these every pass.
    float baseMaxHp = 0.f;
    float baseMaxEnergy = 0.f;

    // ---- Gear (Stage 6.4) ----
    GearMods gear;
    float shield = 0.f;              // current deflector shield
    float shieldDelayT = 0.f;        // s until regen starts (reset by every hit)
    float shieldBreakT = 0.f;        // s of break recovery left (popped shield)
    float shieldHitFlash = 0.f;      // HUD flash (a hit soaked)
    float shieldBreakFlash = 0.f;    // HUD flash (the shield popped)
    float scrapGainCarry = 0.f;      // fractional scrap from Salvager rigs
    bool  gearInit = false;          // first gear pass done (shield starts full)
    int   shieldDefKey = -1;         // the deflector the shield belongs to

    // ---- Named Rigs and faction gear (6.7) ----
    // `fx` = which effects are fitted (fx:: bits, InventorySystem every pass).
    // The fx* multipliers are GearFxSystem's live answer to them, read where
    // each number is used (1 = no effect).
    std::uint32_t fx = 0;
    float fxDmgMul = 1.f, fxTakenMul = 1.f, fxFireRateMul = 1.f, fxThrustMul = 1.f;
    float fxHeatMul = 1.f, fxPoiseMul = 1.f, fxRegenMul = 1.f, fxScrapMul = 1.f;
    float hoard = 0.f;               // Static Hoard: energy banked past full
    float primarySpent = 0.f;        // 6.9: energy the Primary spent since InputSystem last looked
    float primarySpendRate = 0.f;    // 6.9: smoothed Primary spend, energy/s (caps regen while firing)
    float heavyTurnK = 1.f;          // 7.2: a hull swung on the Grapple drags the turn (ArmsSystem sets it)
    float heavyChargeU = -1.f;       // 7.3: the Heavy's charge 0..1 this frame (-1 = not charging); the HUD reads and clears it
    bool  lastBreathUsed = false;    // Last Breath Relay: once per sector (a new ship each sector)
    float rage = 0.f;                // Bloodrage Inhibitor, 0..100
    float grudgeHeld = 0.f;          // Grudge Engine: damage held right now (HUD)
    bool  choked = false;            // Fusion Core under 20 % until 50 %
    bool  ramming = false;           // Ganked Ram-Drive charge in progress
    float corruption = 0.f;          // 6.8b Void corruption: share of max hull lost (0..0.6); only a Disruptor clears it
    float lastBreathT = 0.f;         // 6.8b Last Breath: infinite energy, no heat while > 0
};

// ============================================================================
// BULLET — any projectile (player, enemy, rift bolt, reflected shot)
// ============================================================================

struct BulletComponent {
    uint32_t entityId = 0;
    float lifetime = 2.0f;              // Seconds until it auto-destroys
    bool markedForDestroy = false;      // Set true the instant it hits something
    bool isActive = false;
    bool isEnemyBullet = false;
    uint32_t ownerEntityId = 0;         // Who fired it (so it can't hit its owner)

    bool isRiftBolt = false;
    bool isReflected = false;           // True if this came from a parry reflection
    float damageMultiplier = 1.0f;      // e.g. 2.0 for reflected shots

    // ---- Per-projectile stats ----
    // Each bullet carries its own numbers, set at spawn time from Lua.
    // DamageSystem just reads these instead of hardcoding "bullet damage".
    float damage = 25.f;
    float knockback = 0.f;
    float stunOnHit = 0.f;

    // i-frames granted to the PLAYER when an enemy round lands. Per bullet so a
    // high-rate spray can use short ones: at a flat 0.8s, a unit firing every
    // 0.25s can land at most one round in three, and -- worse -- each graze
    // hands the player 0.8s of immunity against that same unit's melee.
    float playerIframes = 0.8f;

    // ---- Homing (used by reflected shots) ----
    uint32_t homingTargetEntityId = 0;  // 0 = flies straight, no target
    float    homingTurnRate = 0.f;      // Degrees/sec of steering

    // ---- Rockets ----
    // `lifetime` doubles as the fuse: a rocket that runs out of it detonates
    // where it is instead of quietly vanishing, which is what makes a missed
    // volley still worth moving away from.
    bool  isRocket = false;
    float trackTimer = 0.f;             // While >0 it steers hard (homingTurnRate).
    // On expiry homingTurnRate drops to
    // skidTurnRate and it starts to drift --
    // committed, not cancelled.
    float skidTurnRate = 0.f;
    float spin = 0.f;                   // deg/s of visual roll. A parried rocket
    // tumbles; a live one does not.
    bool  isWild = false;               // Parried: no target, hurts everyone

    // ---- Wild flight (parried rockets only) ----
    // NOTE: wander steering is retired. Arcing rockets looked chaotic but
    // meant a parried rocket usually connected with nothing -- high risk, no
    // reward. A parried rocket now behaves like a parried bullet: it goes
    // where you sent it, tumbling, and detonates on the first thing it meets
    // or when it runs out of speed.
    float wildDrag = 0.f;               // >0: bleeds speed until it self-detonates
    float wildStallSpeed = 0.f;         // Below this it goes off on its own
    float tumblePhase = 0.f;            // Drives the parried rocket's squash (WeaponSystem)
    float blastRadius = 0.f;
    float blastDamage = 0.f;
    float armTimer = 0.f;               // Contacts ignored this long after launch,
    // so it does not detonate on its own hull

// ---- Mines ----
// Dropped, not fired. Arms after a moment, then a proximity trigger starts
// a fuse the player can still walk out of -- the hazard is the ROUTE it
// denies, not the damage, so it has to be escapable once triggered.
// Two separate trigger channels, because they answer different questions:
//   ZONE  — proximity, PLAYER ONLY. This is what denies a route.
//   TOUCH — any damaging event: gunfire, blasts, a bash, a ram, an
//           asteroid. Open to everyone, which is how a Rakshari sets off
//           his own squadmate's minefield.
// A Rakshari simply flying over one does nothing: no zone, no damage.
    bool  isMine = false;
    bool  mineArmed = false;
    float mineTrigger = 0.f;            // Zone radius once armed (player only)
    float mineFuse = 0.f;               // >0 once triggered: counting down
    float mineFuseTime = 2.f;           // Fuse length, carried per mine so the
    // countdown comes from the archetype
    // rather than from a global

    // ---- Death-chaos (Bloodseeker) ----
    // >0 = fired by a FERAL Rakshari: it damages other enemy ships too, by
    // damage x this. 0 (every ordinary round) = enemy hulls stop it dead and
    // take nothing, exactly as before. LAST on purpose: createRiftBolt builds
    // this struct positionally, and a field added in the middle would shift
    // its arguments onto the wrong members.
    float feralMult = 0.f;

    // ---- Appended after feralMult, same reason ----
    // Poise this round chips off the player, x the usual. 1 = unchanged.
    // Wardogs fire at 0.1: chaff damage, next to no stagger pressure.
    float poiseMult = 1.f;
    // A Maniac TOSS mine: thrown armed and already lit. Does not count
    // against mine_max_active (it is gone in a second and a half).
    bool  mineTossed = false;
    // 1 = leaves a hot trace (the Barge's heavy slug). WeaponSystem emits it.
    uint8_t trail = 0;
    // A parried Maniac rocket that has picked a victim: steered every frame
    // onto this entity (0 = none). See DamageSystem::parryRocket.
    uint32_t seekTargetId = 0;
    float    seekWobble = 0.f;          // phase of its drunken weave
    float    seekSpeed = 0.f;           // >0 = seeking (px/s, constant)
    float    seekTurn = 0.f;            // deg/s it can bend
    float    seekWobbleAmp = 0.f;       // deg of weave at range; shrinks as it closes
    // ---- Rakshari ordnance (23 Nov) ----
    // molten: a cast-scrap bolt. It cools from yellow-white to dull iron over
    // `life0` and is never seen to vanish: past its range it keeps flying
    // while on screen, and only an off-screen bolt is retired (WeaponSystem).
    // scrap: 1..3 = a jagged scrap pellet (shotgun-type attacks); its range
    // stays its range, the wedge is drawn to it.
    uint8_t molten = 0;
    uint8_t scrap = 0;
    // endless (7.2): a ballistic player round (autocannon, slug, flak,
    // scrapcannon, Gutter Flak). No range and no fade: it flies until it has
    // left the screen (plus a margin), like a Rakshari bolt.
    uint8_t endless = 0;
    float   life0 = 0.f;                // the lifetime it was fired with
    float   age = 0.f;
    // A looted Primary's round (ArmsSystem, 6.5): stays bright and fades only
    // over the last 40 % of its own lifetime (plasma fades over all of it).
    bool    armsRound = false;
};

// ============================================================================
// RENDER — what an entity looks like
// ============================================================================

struct RenderComponent {
    uint32_t entityId = 0;
    sf::ConvexShape shape;              // SFML shape: fill, outline, vertices

    /// Ear-clipped triangle list, used ONLY by hull-shaped wrecks.
    ///
    /// sf::ConvexShape fills from a fan off point 0, so a concave outline --
    /// a ship with mandibles, a notched tail -- renders folded and wrong.
    /// Anything with a real silhouette therefore carries its own triangles
    /// and skips `shape` for the fill, keeping `shape` purely for the outline
    /// and the colour the fracture path reads back.
    ///
    /// Empty for every ordinary rock, bullet and particle, so the cost to
    /// them is 24 bytes of empty vector and no allocation.
    std::vector<sf::Vector2f> tris;

    /// Layered interior detail, generated once at spawn with colours already
    /// baked in: overlapping chunk plates, welded struts, punched gaps,
    /// craters and facets. When this is non-empty it REPLACES `shape` and
    /// `tris` as the thing that gets drawn -- the object is a small scene
    /// rather than a polygon.
    ///
    /// Empty for every bullet, particle and ship, so they pay two empty
    /// vectors and no allocation.
    std::vector<sf::Vertex> detailTris;
    std::vector<sf::Vertex> detailLines;

    /// Damage tier of a ship wreck, or -1 for anything that is not one.
    ///   0 powered down (pristine -- the ambush disguise)
    ///   1 light   2 heavy   3 destroyed hulk
    /// Kept on the entity so a later ambush system can tell a dormant hull
    /// from a dead one without re-deriving it.
    int8_t wreckTier = -1;

    // ---- Field object models (utils/FieldObjectModels.hpp) ----
    /// Which lab model this is. Everything static is already in detailTris;
    /// the style tells RenderSystem which per-frame layer goes on top:
    ///   Rock          ore flecks flicker
    ///   Scrap         rivets shimmer, an occasional glint catches a corner
    ///   UnstableCore  the vessel breathes orange (and faster when hurt)
    /// None for everything else, including the MAGMATIC rock, which keeps
    /// its own renderer untouched.
    enum class FieldStyle : uint8_t { None = 0, Rock, Scrap, UnstableCore, Poi };
    FieldStyle fieldStyle = FieldStyle::None;

    /// Poi: fieldFx are LIGHTS -- `c` their colour, `blink` steady or flashing.
    struct FieldFx { sf::Vector2f p; float r = 1.f; float phase = 0.f; sf::Color c{ 255, 170, 60 }; bool blink = false; };
    std::vector<FieldFx>      fieldFx;       ///< ores (rock) / rivets (scrap), local px
    std::vector<sf::Vector2f> glintSpots;    ///< scrap corners, local px
    float fieldGlowR = 0.f;                  ///< core pulse radius / glint radius, px
    float fieldPhase = 0.f;                  ///< per-object pulse phase
    float glintTimer = 2.f;                  ///< scrap: seconds to the next glint
    float glintLife = 0.f;                   ///< scrap: >0 while a glint is showing
    float glintMax = 1.f;
    sf::Vector2f glintPos;
};

// ============================================================================
// PHYSICS — link to the Box2D body
// ============================================================================

struct PhysicsComponent {
    uint32_t entityId = 0;
    b2BodyId bodyId;                    // Opaque Box2D handle
};

// ============================================================================
// VISUAL EFFECTS
// ============================================================================

// A single particle (explosion spark, debris, impact flash, etc).
// Non-colliding, short-lived, purely visual.
struct Particle {
    // No entityId: particles are never looked up by id, and giving each one
    // an id used to burn ~120 of nextEntityId on a single magma explosion.
    sf::Vector2f position;
    sf::Vector2f velocity;
    sf::Color color;                    // Alpha fades out as lifetime runs down
    float lifetime;                     // Time left
    float maxLifetime;                  // Starting value, used to compute fade
    float size;                         // Width/height (square)
};

// A decorative rock shard from an asteroid breaking apart.
// Deliberately NOT a full entity — no Box2D body, no collision, no ECS slot.
// Making every shard physical would triple the collision load for no gameplay
// benefit; these exist purely to sell the visual of the rock cracking.
struct DebrisChunk {
    sf::Vector2f position;
    sf::Vector2f velocity;
    float rotation = 0.f;
    float angularVelocity = 0.f;
    sf::Color color;
    float lifetime = 1.f;
    float maxLifetime = 1.f;
    sf::Vector2f points[5];             // Local-space polygon (up to 5 points)
    int pointCount = 0;
};

// A decorative piece of a destroyed SHIP (utils/ShipShatter.hpp cuts them).
// Same contract as DebrisChunk -- no body, no collision, no ECS slot -- but a
// ship piece is an arbitrary shape cut from a concave hull, so it carries its
// own triangles instead of a 5-point polygon, plus the two kinds of edge it
// draws: SKIN (the ship's original outline) and SCAR (the fresh fracture
// face, which starts hot and cools). Vectors allocate, but only on a kill,
// never per frame.
struct WreckShard {
    sf::Vector2f position;
    sf::Vector2f velocity;
    float rotation = 0.f;               // Degrees
    float angularVelocity = 0.f;        // Degrees/sec
    float lifetime = 3.f;               // Seconds left, fade included
    float fadeTime = 0.8f;              // Final stretch over which alpha falls to 0
    float drag = 0.45f;                 // Velocity decay rate (1/s)
    float heat = 1.f;                   // 1 = fracture faces white-hot, 0 = cold
    float coolRate = 1.f;               // Heat lost per second
    float emberTimer = 0.f;
    float radius = 4.f;                 // Furthest vertex, for ember placement
    float lineWidth = 1.4f;
    sf::Color fill;
    sf::Color skinColor;
    std::vector<sf::Vector2f> tris;     // Local, 3 per triangle
    std::vector<sf::Vector2f> skin;     // Local segment pairs
    std::vector<sf::Vector2f> scar;     // Local segment pairs
};

// A loose piece of SCRAP -- the currency. Dropped by kills, drifts, and is
// vacuumed up by the player's magnet (ScrapSystem). Like the wreckage it is
// not an entity and has no body: a pickup the player can bump off course, or
// that blocks a shot, would be a hazard rather than a reward.
struct ScrapPickup {
    sf::Vector2f position;
    sf::Vector2f velocity;
    float rotation = 0.f;               // Degrees
    float spin = 0.f;                   // Degrees/sec
    float age = 0.f;                    // Seconds since it dropped
    float size = 4.f;                   // Cube edge, px
    int   value = 1;                    // Scrap credited on pickup
    uint8_t kind = 0;                   // 0 scrap, 1 repair kit, 2 beacon map
    bool  pulled = false;               // Inside the magnet this frame (drawn with a streak)
};

// Full-screen color wash — used for parry connects, heavy impacts.
struct ScreenFlash {
    float timer = 0.f;
    float maxTimer = 0.f;
    float peakAlpha = 120.f;
    sf::Color color = sf::Color::White;
};

// An expanding ring outline in world space (explosions, parry hits, etc).
/**
 * @brief A hitscan beam to resolve (the Bloodseeker's lancer).
 *
 * AISystem raises it the frame the lancer fires; DamageSystem resolves it
 * at the top of the next frame (like a bash strike): everything on the line
 * is hit at once -- it is light, it does not travel. A parry reflects it
 * like a mirror off the shield's curve and the reflection is the player's.
 */
struct BeamShot {
    sf::Vector2f origin;
    sf::Vector2f dir;                   ///< Unit
    float    range = 1200.f;
    float    width = 14.f;              ///< Hit width, px
    float    damage = 45.f;             ///< To the player
    float    iframes = 0.6f;
    float    knockback = 1000.f;
    float    pierceDamage = 600.f;      ///< To a ship too big to kill outright
    float    killHp = 500.f;            ///< maxHp at or under this: destroyed
    float    objectDamage = 9999.f;     ///< Rocks and wrecks
    uint32_t ownerId = 0;               ///< Never hits this entity
    bool     byPlayer = false;          ///< A reflection: the player's now
    int      bounce = 0;

    // ---- The Dreadnought's proton laser ----
    /// Wall bounces left inside a boss arena (EntityManager::bossArena):
    /// -1 = walls ignored (the Bloodseeker), 0 = stops at the wall,
    /// N = reflects off it N more times.
    int      wallBounces = -1;
    /// A parry sends it straight home to this hull (not off the shield's
    /// curve) for `parryDamage`, past the armour, and breaches it.
    uint32_t parryHome = 0;
    float    parryDamage = 0.f;
    bool     breach = false;            ///< This one breaches a boss's armour
    int      style = 0;                 ///< 0 bone-white (Bloodseeker), 1 proton green
};

/// The drawn beam: core + rim, fading over its life.
struct BeamFx {
    sf::Vector2f a, b;
    float timer = 0.35f;
    float maxTimer = 0.35f;
    float width = 14.f;
    bool  reflected = false;
    int   style = 0;                    ///< BeamShot::style
};

struct ShockRing {
    sf::Vector2f position;
    float startRadius = 20.f;
    float maxRadius = 250.f;
    float timer = 0.f;
    float maxTimer = 0.4f;
    float thickness = 6.f;
    float peakAlpha = 255.f;
    sf::Color color = sf::Color::White;
};

// ============================================================================
// HEALTH — hit points, invulnerability, and death-related flags
// ============================================================================

struct HealthComponent {
    uint32_t entityId = 0;
    float maxHp = 100.f;
    float currentHp = 100.f;            // <= 0 means dead

    // ---- Invulnerability frames ----
    float invulTimer = 0.f;             // Full i-frames: no damage at all
    float cheapInvulTimer = 0.f;        // Partial i-frames: blocks minor collision spam

    // ---- Explosive asteroids (magmatic) ----
    bool isExplosive = false;
    float explosionRadius = 150.0f;
    float explosionDamage = 30.0f;

    // ---- Parry / homing state (asteroids only) ----
    bool isHoming = false;              // True if this rock is actively steering
    uint32_t homingTargetEntityId = 0;

    bool wasParryLaunched = false;      // Parry-launched: goes straight, no tracking
    bool isKineticWeapon = false;       // Launched as an actual weapon (parry or rift
    // hijack). Distinct from isHoming — a rock can
    // steer without being a weapon, and vice versa.

// ---- Stun ----
    float stunTimer = 0.f;              // >0 = can't move

    // ---- Size info (cached at spawn, used by fracture / damage scaling) ----
    float   visualRadius = 0.f;         // Rendered radius in pixels, post-variance
    uint8_t asteroidTier = 0;           // 0=SMALL 1=MEDIUM 2=LARGE 3=MAGMATIC

    // ---- What this rock breaks INTO ----
    // Cached at spawn from `child_type` in asteroids.lua. Empty = the old
    // rule (tier >= 2 -> MEDIUM, else SMALL), so every existing type is
    // unaffected. It lives here rather than being looked up at fracture time
    // because by then the only thing left of the parent is this component --
    // nothing carries its Lua table, or even its type name.
    //
    // A fixed buffer, not std::string: this struct sits in a hot SoA vector
    // 8192 entries long, and a heap pointer per rock to hold "SCRAP" would be
    // worse in every way than 16 bytes inline.
    char childType[16] = { 0 };

    /// CODEX entry this object opens (`codex` in asteroids.lua): ASTEROID,
    /// MAGMATIC, SALVAGE, WRECK... Same inline-buffer reasoning as childType.
    /// Empty = not catalogued (nothing is recorded for it).
    char codexKey[16] = { 0 };

    /// A SECOND thing it can break into, and the percent chance per child.
    /// Rolled independently for each fragment, so a dying Barge can shed one
    /// reactor and two scrap piles rather than all-or-nothing.
    ///
    /// This is what turns clearing a big wreck into a decision instead of a
    /// chore: the salvage is worth points, and it might hand you a live bomb
    /// at point-blank range.
    char    childAlt[16] = { 0 };
    uint8_t childAltPct = 0;

    /// How many `childType` pieces an EXPLOSIVE object throws when it goes
    /// off. Ordinary rocks take their child count from their tier; explosives
    /// used to leave nothing but shards. The unstable core spits out four
    /// scrap chunks -- spawned AFTER the blast resolves, so the blast does not
    /// instantly erase its own debris. 0 = the old behaviour.
    uint8_t burstChildren = 0;

    /// Children take this rock's colour instead of their own type's.
    ///
    /// A grey hull does not shatter into rust, and a rust pile does not
    /// shatter into steel. Without this the cascade announced the CHILD's
    /// type rather than the parent's, so every wreck -- whatever colour --
    /// broke into the same brown scrap.
    bool childInheritColor = false;

    /// Glowing core radius, as a fraction of the rock's own radius.
    /// Cached per entity so a Rakshari reactor can burn while an ordinary
    /// magmatic rock stays dark -- they share the explosive contract and the
    /// renderer, but not the look.
    float magmaCore = 0.f;

    /// White damage flash, in seconds. Enemies had one; nothing else did, so
    /// shooting a rock gave no confirmation that the shot had landed beyond
    /// the health bar you cannot see. Set at every damage site, decayed once
    /// per frame in DamageSystem, read by RenderSystem.
    float hitFlash = 0.f;

    /// Metal, not stone. Decides which impact palette a hit throws: plasma
    /// on hull sprays the same yellow sparks and red micro-burst as a hit on
    /// an enemy ship, because it IS the same event -- the only difference is
    /// that nobody is flying this one.
    bool metallic = false;

    /// Scrap this object drops when destroyed, rolled in [scrapMin, scrapMax].
    /// Cached at spawn from `scrap_drop = { min, max }` in asteroids.lua, for
    /// the same reason childType is: by death time nothing else of the rock's
    /// Lua table is left. Enemies do NOT use these -- their drop is read from
    /// the archetype at death, so an F5 retune applies to ships already alive.
    uint16_t scrapMin = 0;
    uint16_t scrapMax = 0;
    /// Extra loot on destruction (POI caches, loot barges): chance of a repair
    /// kit pickup and of a beacon map pickup.
    float kitChance = 0.f;
    float beaconChance = 0.f;
    /// Gear on destruction (LootSystem): chance, how many rolls, lowest tier
    /// (0..4), and the faction whose gear it may hold (index into a short
    /// table: 0 none, 1 Rakshari).
    float itemChance = 0.f;
    std::uint8_t itemCount = 1, itemMinTier = 0, itemFaction = 0;
    /// A POI structure: takes hits (the flash shows them) and never breaks.
    bool  indestructible = false;

    // ---- Boss (BossSystem) ----
    /// Damage reduction 0..1, applied in ONE place: DamageSystem folds every
    /// HP drop since `armourMark` by (1 - armour) before its death check, so
    /// bullets, blasts, rams and the Rift burst are all armoured alike.
    /// armourMark < 0 = armour off (every ordinary unit).
    float armour = 0.f;
    float armourMark = -1.f;
    /// HP floors at 0 instead of dying: the owner (BossSystem) plays the
    /// death out, then sets this false and HP below zero.
    bool  holdDeath = false;
    /// Never culled by distance (the arena wall: the camera holds it all).
    bool  noCull = false;

    // ---- Player weapon statuses (ArmsSystem, 6.5) ----
    /// Ember Thrower burn: stacks (to burn_stacks), each `burnDps`; refreshed
    /// by every flame tick, runs out after `burnT`.
    float burnT = 0.f, burnDps = 0.f, burnBuild = 0.f;   // build: exposure toward the next stack
    std::uint8_t burnStacks = 0;
    /// Void Needler: needles stuck in this hull right now (each bursts after
    /// burst_delay; tear_count of them at once open a Void tear).
    std::uint8_t needles = 0;
    /// Barb Thrower (6.6): barbs in this hull. Each makes melee (ram, shoulder
    /// bash) hit harder by `barbBonus`; that hit rips them all out for
    /// `barbRip` each (DamageSystem).
    std::uint8_t barbs = 0;
    float barbBonus = 0.f, barbRip = 0.f;
    /// Trophy Rig (6.7): seconds since a parry or kinetic hit from the player.
    /// A kill inside it is a trophy kill.
    float trophyMark = 0.f;
};

// ============================================================================
// STAR — background parallax star
// ============================================================================

struct Star {
    sf::Vector2f position;              // Screen-space pixels
    float parallaxFactor;               // Lower = farther away = moves slower
    float size;
    sf::Color color;
};

// ============================================================================
// ENEMY AI — presentation/state data shared with RenderSystem & DamageSystem
// ============================================================================
// (Decision-making itself lives in AIState below, which is private to
// AISystem. This struct only holds what OTHER systems need to read or write.)

// Top-level behaviour state.
enum class EnemyState {
    PATROL,     // Wandering, hasn't noticed the player
    ALERT,      // Suspicious — saw something, not confirmed yet
    COMBAT      // Confirmed hostile, actively fighting
};

// A committed combat movement choice.
//
// Movement is DISCRETE rather than recalculated every frame because a
// continuous "chase if far, orbit if near" loop always converges onto the
// same clean circle at the same radius — which reads as every enemy being
// magnetically drawn to the player. Committing to one maneuver for
// 0.6-1.8 seconds produces movement with visible intent instead.
enum class Maneuver {
    APPROACH,    // Close the distance
    STRAFE,      // Hold range, slide sideways
    FALLBACK,    // Back off (usually after being hit)
    ATTACK_RUN,  // Fast committed pass straight at the player
    REPOSITION,  // Break off toward a random offset point
    CIRCLE       // Wolf orbit: hard tangential with a steady inward bite
};

// Which icon pops above an enemy's head on a state change.
enum class AlertIcon : uint8_t {
    None = 0,
    Suspicion,   // Yellow — entered ALERT
    Spotted,     // Red — entered COMBAT
    Lost         // Grey — lost track of the player
};

// A committed line charge. Distinct from a Maneuver because it overrides the
// entire movement/damage pipeline rather than being one option the maneuver
// picker can choose.
enum class RamState : uint8_t {
    None = 0,
    Windup,     // Glow builds, hull aligns. The read.
    Charge,     // Invulnerable, unparryable, clears asteroids.
    Recover     // Vulnerable. Longer than the charge, on purpose.
};

// A committed melee lunge. Deliberately the mirror image of RamState: same
// three beats, opposite contract. The ram cannot be parried and must be
// dodged; the bash is the one attack in the roster that is MEANT to be
// parried. Keeping them as separate machines (rather than a flag on the ram)
// is what lets the two tells never share a frame of visuals.
/**
 * @brief The Maniac's low-HP override.
 *
 * Ignite -> Charge -> (contact) -> Thrown or gone. One-way: once a Maniac
 * ignites there is no route back to ordinary combat, which is the point --
 * the player's decision is made for them the moment his HP crosses the line.
 */
 /// The Maniac's mine-laying dash.
enum class MineRunState : uint8_t { None = 0, Windup, Run, Recover };

enum class FrenzyState : uint8_t {
    None = 0,
    Ignite,     // Colour shift + laugh. The "rules just changed" beat.
    Charge,     // Ranged kit abandoned. Straight at the player.
    Thrown      // Parried. No AI left: a spinning bomb with physics.
};

enum class BashState : uint8_t {
    None = 0,
    Windup,     // Coil back, cyan crescent grows. The read: "parry this".
    Lunge,      // Short burst forward. Strike resolves on reach, once.
    Recover     // Short. Longer if it whiffed.
};

/**
 * @brief The Bloodseeker's two fighting modes.
 *
 * MELEE is the Berserker kit (spray while closing, bash, ram chain). RANGE
 * keeps distance and fights with the gun; it never bashes or rams. Each mode
 * reads its own Lua table (the archetype for MELEE, `duel_range` for RANGE),
 * so a mode is a whole config swap rather than a pile of if-statements.
 */
enum class DuelMode : uint8_t { Melee = 0, Range };

/**
 * @brief The committed move between the two modes. Each owns the ship.
 *
 *   Disengage    MELEE -> RANGE. Backpedals for distance, nose on the
 *                player, and perfectly dodges plasma and Rift bolts while it
 *                does. Parry, contact, kinetic rocks and AoE still land.
 *   DiveWindup   RANGE -> MELEE, the read: brake, swing on, prow flare.
 *   Dive         The rush. No contact damage and no i-frames -- shoot him,
 *                sidestep him, or parry him. Reaching bash range hands off to
 *                a normal bash with its FULL cyan windup.
 *   DiveRecover  Overshot or ran out of rush. The punish window.
 *
 * Two MELEE tricks reuse this machine rather than adding a third one:
 *
 *   FeintBreak     A bash windup that stops halfway. The cyan crescent is
 *                  gone the same frame, the hull stops dead, retros flare.
 *                  The half-beat hesitation: this is the tell.
 *   FeintFallback  Backpedals and fires a short spray. Hits a player still
 *                  stuck in a parry whiff; a player who waited just steps.
 *
 * The ram cancel needs no state of its own: the charge stops, and he goes
 * straight into DiveWindup/Dive with `duelTrick` set.
 */
enum class DuelShift : uint8_t {
    None = 0, Disengage, DiveWindup, Dive, DiveRecover, FeintBreak, FeintFallback,
    ExecApproach,   // flying at a wounded ally; his back is to you
    ExecStrike      // the gold windup, then the kill
};

/**
 * @brief The Bloodseeker's RANGE-mode signature attacks. Each owns the ship.
 *
 *   LANCER  one fast, heavy round aimed where you WILL be.
 *     Charge   aim tracks your lead; thin red lane from the prow.
 *     Lock     aim frozen; the lane snaps bone-white. Change course NOW.
 *     Recover  short. It is a shot, not a commitment.
 *
 *   CONE    suppressing fire into a locked wedge.
 *     Windup   brakes to a stop, swings on, the wedge is drawn and fills in.
 *     Fire     ROOTED: no movement, no turning, no dodging, no switching.
 *     Recover  still rooted, barrels venting. The punish window.
 *
 * Both are parried, stunned or staggered out of like anything else; a stun or
 * a tumble cancels the attack outright rather than pausing it.
 */
enum class DuelAttack : uint8_t {
    None = 0,
    LancerCharge, LancerLock, LancerRecover,
    ConeWindup, ConeFire, ConeRecover
};

struct EnemyComponent {
    uint32_t entityId = 0;

    // ---- Identity ----
    // Index into EnemyRegistry::all(), assigned at creation and never changed.
    // Everything that needs to know WHAT this unit is -- AI behaviour, colour,
    // hull, spawn accounting -- resolves through this. 0xFF means unassigned,
    // which should never survive createEnemy.
    uint8_t archetype = 0xFF;

    enum State { IDLE, CHASE, AVOID } state = IDLE;  // Legacy, unused — see EnemyState
    float detectionRadius = 600.f;

    // ---- Weapon ----
    float fireTimer = 0.f;
    float fireRate = 1.5f;
    float attackRange = 500.f;

    // ---- Shot telegraph ----
    // The enemy visibly winds up BEFORE firing. This is the single biggest
    // fairness improvement available: an unannounced shot from off-screen
    // can't be reacted to, but a 0.3s wind-up turns every shot into something
    // dodgeable.
    float telegraphTimer = 0.f;         // Counts DOWN to the shot
    float telegraphDuration = 0.f;
    bool  telegraphActive = false;
    sf::Vector2f telegraphDir;          // Aim is locked at wind-up start, NOT at fire
    float asteroidShotTimer = 0.f;      // Separate cooldown for shooting rocks out of the way

    // ---- Burst fire ----
    // A unit with `burst_count` fires that many rounds, then takes a real
    // pause. Without it a low fire_rate reads as a hose: continuous fire has
    // no rhythm to learn and no gap to move into.
    int   shotsInBurst = 0;
    // Charged burst (burst_windup): charge, then a committed volley.
    bool  burstCharging = false;
    int   volleyLeft = 0;
    float volleyTimer = 0.f;
    bool  burstBusy() const { return burstCharging || volleyLeft > 0; }
    float shotPauseTimer = 0.f;         // >0 = between bursts (drives a visible sway)
    float shotClearTimer = 0.f;         // Time since the last round left the barrel.
    // Melee units will not commit until it
    // expires, so a bash never lands on top
    // of their own bullets.
    int   timesHit = 0;                 // Lifetime hit count (drives instant-aggro on 2nd hit)

    // ---- State indicator ("!" / "?") ----
    AlertIcon alertIcon = AlertIcon::None;
    float alertIconTimer = 0.f;
    float alertIconDuration = 0.f;

    // ---- Hurled (7.2): thrown by the player's Grapple or Graviton ----
    // While > 0 this hull is the player's projectile: what it slams into
    // takes damage by its speed (DamageSystem). ArmsSystem keeps hurlSpeed
    // (last frame's, i.e. before the impact) and counts hurled down.
    float    hurled = 0.f;
    float    hurlSpeed = 0.f;
    uint32_t hurlLast = 0;              // the last thing it hit (no double hits per contact)
    float    panic = 0.f;               // >0: held by the Graviton, thrashing to get free

    // ---- Stagger / knockdown (mirrors the player's version) ----
    float staggerTimer = 0.f;
    float staggerDuration = 0.f;
    float staggerRecoverTimer = 0.f;
    float staggerRecoverDuration = 0.f;
    float staggerSpinSpeed = 0.f;

    // ---- Bullet Storm (panic spin-and-spray attack) ----
    bool  stormActive = false;
    float stormSide = 1.f;            // 8.1: +1 / -1, the way a walking storm circles
    // ---- 8.1 Blade Spin (Raider Veteran) ----
    // 0 none, 1 spin-up (the tell), 2 spinning (melee and parry immune, a
    // share of plasma / ballistic rounds ricochet, contact hurts), 3 recover
    // (the punish window).
    uint8_t bladeState = 0;
    float bladeTimer = 0.f;
    float bladeDuration = 0.f;
    float bladeCooldown = -1.f;       // <0 = not rolled yet (first one comes 4-8 s in)
    float bladeSpin = 0.f;            // deg/s right now
    // ---- 8.1 Maniac Soldier+: the mine LINE and the RING round you ----
    // 0 none, 1 windup (landing points marked), 2 throwing, 3 recover.
    uint8_t throwState = 0;
    uint8_t throwKind = 0;            // 1 line, 2 ring
    float throwTimer = 0.f, throwDuration = 0.f;
    float lineCooldown = -1.f, ringCooldown = -1.f;   // <0 = not rolled yet
    int   throwN = 0, throwDone = 0;
    sf::Vector2f throwPts[12];
    float stormTimer = 0.f;             // Spin-and-fire phase
    float stormDuration = 0.f;
    float stormRecoverTimer = 0.f;      // Dizzy afterward, vulnerable, can't shoot
    float stormFireTimer = 0.f;
    float stormSpin = 0.f;              // deg/sec, ramps up then down

    // ---- Turret (independent of hull facing) ----
    // World-space, NOT relative to the hull. A turret that stored a local
    // angle would swing whenever the ship turned, which is exactly the
    // coupling this whole feature exists to remove.
    float   turretAngle = 0.f;
    float   turretCooldown = 0.f;
    float   turretTelegraphTimer = 0.f;
    float   turretTelegraphDuration = 0.f;
    bool    turretTelegraphActive = false;
    uint8_t turretMode = 0;              // 0 = aimed, 1 = burst
    int     turretBurstLeft = 0;
    float   turretBurstTimer = 0.f;
    float   turretBurstBaseAngle = 0.f;  // Fan centre, locked at wind-up end
    float   turretMuzzleFlash = 0.f;

    // Turret vision (TurretSystem). The gun has its own eye: a cone along
    // turretAngle. AISystem ORs turretSees into the hull's own sight, so
    // either one spotting you triggers both -- they share one brain.
    bool         turretSees = false;
    float        turretScanPhase = 0.f;  // PATROL / ALERT sweep clock
    sf::Vector2f turretLook;             // ALERT: where the brain last saw you
    bool         turretHasLook = false;

    // SHOTGUN BLAST (TurretSystem): close-range cone, telegraphed.
    // 0 none, 1 tracking, 2 locked. Fires on the frame the lock runs out.
    uint8_t shotgunState = 0;
    float   shotgunTimer = 0.f;
    float   shotgunDuration = 0.f;
    float   shotgunCooldown = 0.f;
    float   shotgunFlash = 0.f;          // >0 just after it went off: wedge flares

    // SUMMON (AISystem, the Barge): the hull charges and spits Wardogs out
    // of both sponsons. 0 none, 1 windup, 2 recover.
    uint8_t  summonState = 0;
    float    summonTimer = 0.f;
    float    summonDuration = 0.f;
    float    summonCooldown = -1000.f;   // sentinel: first delay not rolled yet
    uint32_t summonedBy = 0;             // a summoned Wardog: who called it in

    // ---- Ram charge ----
    RamState     ramState = RamState::None;
    float        ramTimer = 0.f;
    float        ramDuration = 0.f;
    float        ramCooldown = 0.f;
    sf::Vector2f ramDir;
    float        ramGlow = 0.f;          // 0..1, drives the wind-up tell
    int          ramChainLeft = 0;       // Extra charges queued after this one.
    bool         ramLanded = false;      // 8.1: a link of this chain hit -> no Charge finisher
    float        ramSide = 1.f;          // 8.1: steering ram -- the side its bursts fan to (+1 right)
    float        ramSideFireT = 0.f;     // 8.1: until the next side burst
    // Zeroed by DamageSystem when a charge
    // connects: a chain that lands stops.

// ---- Ram trail ----
    static constexpr int RAM_TRAIL_MAX = 16;
    sf::Vector2f ramTrail[RAM_TRAIL_MAX];
    int   ramTrailCount = 0;      // Valid samples, newest at index 0
    float ramTrailTimer = 0.f;    // Sample cadence
    float ramTrailFade = 0.f;    // 1 while charging, decays to 0 after

    // ---- Bash (parriable melee) ----
    // AISystem runs the state machine and raises bashStrikePending on the one
    // frame the lunge reaches the player. DamageSystem consumes it next frame
    // and decides parry vs. hit using the SAME code path as a contact parry,
    // so there is exactly one definition of "what a parried ship does".
    BashState    bashState = BashState::None;
    float        bashTimer = 0.f;
    float        bashDuration = 0.f;
    float        bashCooldown = 0.f;
    sf::Vector2f bashDir;                 // Locked at lunge start
    bool         bashStrikePending = false;
    uint32_t     bashTargetId = 0;        // 0 = the player; else a ship (feral, death-chaos)
    bool         bashConnected = false;   // Strike resolved this lunge (hit OR parried)

    // ---- Mine run ----
    // A committed forward dash that lays a wall of mines across the player's
    // ground. Harmless on contact -- the hazard is what it leaves behind, not
    // the ship -- which is what separates it from a Berserker charge.
    MineRunState mineRunState = MineRunState::None;
    float        mineRunTimer = 0.f;
    float        mineRunDuration = 0.f;
    float        mineRunDrop = 0.f;
    sf::Vector2f mineRunDir;
    float        mineRunCooldown = 0.f;
    // The carpet can bend: 0 straight, 1 arc (bends round the player's
    // side), 2 S-curve (flips half way). Signed turn rate, deg/s.
    uint8_t      mineRunShape = 0;
    float        mineRunCurve = 0.f;

    // ---- Mine toss (Maniac) ----
    // Get-off-me: he brakes, spins, and throws a ring of armed, lit mines
    // round himself. 0 none, 1 windup, 2 spin, 3 recover.
    uint8_t      tossState = 0;
    float        tossTimer = 0.f;
    float        tossDuration = 0.f;
    float        tossCooldown = 0.f;
    int          tossThrown = 0;
    float        tossSpin = 1.f;         // +1 / -1
    float        tossBaseAngle = 0.f;    // radians, first mine's bearing

    // ---- Frenzy (Maniac suicide charge) ----
    FrenzyState  frenzyState = FrenzyState::None;
    float        frenzyTimer = 0.f;
    float        frenzyFuse = 0.f;       // Counts down while charging
    float        frenzyGrace = 0.f;      // Catch-up window once the fuse is out
    float        frenzyBlinkHz = 2.f;    // Written by AI from range; read by
    // RenderSystem. Faster = closer.
    float        frenzy = 0.f;           // 0..1 visual ramp: colour, sparks, shake
    sf::Vector2f frenzyDir;              // Locked when Thrown
    bool         detonated = false;      // Blast already played; death FX must
    // not stack a second explosion on it

// ---- Micro-recovery ----
// A short mandatory pause after a rocket volley. Not a stun -- he still
// moves -- but no attack may start, so greed has a window to be punished in.
    float        microRecover = 0.f;

    // ---- Rockets ----
    float        mineTimer = 0.f;        // Countdown to the next mine drop
    float        rocketCooldown = 0.f;
    float        rocketVolleyTimer = 0.f;   // Spacing between rounds in one volley
    int          rocketsLeft = 0;

    // ---- Visual feedback ----
    float hitFlashTimer = 0.f;          // White flash when damaged
    float dodgeFlashTimer = 0.f;        // Brief streak when a dodge burst fires
    EnemyState visualState = EnemyState::PATROL;  // Mirrors AI state, for RenderSystem

    // ---- Ambush: spawned TURNED OFF ----
    // A dormant unit is an object, not a pilot: no AI, no engines, no turret,
    // drifting like a wreck and drawn as its own pristine powered-down hull
    // (wreck tier 0, baked into RenderComponent::detailTris at spawn). It
    // has no vision cone; it wakes on either of two things, both the
    // PLAYER's doing:
    //   - the player inside `ambush_wake_range` of its hull, any direction
    //   - any damage the player deals it, from any distance (provoke())
    // Damage from anything else -- a stray rock, another pirate's rocket --
    // does not count. A wreck does not wake up because a rock hit it.
    bool  dormant = false;
    bool  provoked = false;             // Player damage landed; AISystem wakes it
    float wakeTimer = 0.f;              // >0 = rebooting: visible, turning, cannot attack
    float wakeDuration = 0.f;

    /// Call at every site where the PLAYER damages this unit. Harmless on an
    /// awake one, so call sites never need to check.
    void provoke() { if (dummy) return; playerHitTimer = 5.f; attackedByPlayer = true; if (dormant) provoked = true; }
    /// Dev target dummy (TargetDummies, 6.8b): never provoked, never HUNT.
    bool dummy = false;
    /// Set by provoke(): the player hurt this unit, by ANY means (plasma, a
    /// rift bolt, a thrown rock, a blast). AISystem's social pass turns it
    /// into COMBAT next frame -- whoever is shot knows he is in a fight.
    bool attackedByPlayer = false;
    /// Units that fight as ONE: a POI's guards, a Barge and its Wardogs, a
    /// Bloodseeker and his escort, a squad, a hunter party. One of them in
    /// COMBAT puts them all in COMBAT. 0 = on its own.
    uint32_t linkGroup = 0;
    /// >0 for a few seconds after the player last damaged this unit -- that
    /// engages it for CRUISE/HUNT even before its AI turns round.
    float playerHitTimer = 0.f;
    /// A POI's loot carrier (the barge in a squad): more scrap, and its own
    /// odds of a repair kit and a beacon map on top of the usual.
    float lootScale = 1.f;
    float lootKitChance = 0.f;
    float lootBeaconChance = 0.f;
    /// A POI guard stays near its post while it has not seen you.
    sf::Vector2f guardHome;
    float guardLeash = 0.f;            // 0 = free to roam
    /// No overhead health bar (a boss: its bar is on the HUD).
    bool  hideHpBar = false;

    // ---- Boss (BossSystem drives it; AISystem and TurretSystem skip it) ----
    bool  isBoss = false;
    /// Each turret mount aims on its own: RenderSystem reads these instead of
    /// turretAngle when perMount is set. Heat 0..1 = the barrel tell, 1 = flash.
    bool  perMount = false;
    float mountAngle[4] = { 0.f, 0.f, 0.f, 0.f };
    float mountHeat[4] = { 0.f, 0.f, 0.f, 0.f };
    /// Parried proton beams that struck this hull (BossSystem breaches on it).
    int   protonHits = 0;

    /// Dormant or still rebooting: engines and guns are cold.
    bool powered() const { return !dormant && wakeTimer <= 0.f; }

    // ---- Duelist (Bloodseeker): two modes and the moves between them ----
    // Units with `duel_enabled = false` never touch any of this. AISystem
    // owns the state machine; DamageSystem reads duelShift for the dodge and
    // dive contracts, RenderSystem reads duelMode for the flame tell.
    DuelMode     duelMode = DuelMode::Melee;
    DuelShift    duelShift = DuelShift::None;
    float        duelModeTimer = -1.f;    // Seconds to the next switch roll. <0 = unset
    float        duelSwitchChance = 0.5f; // Chance of the next roll; +step per miss
    float        duelShiftTimer = 0.f;
    float        duelShiftDuration = 0.f;
    sf::Vector2f duelDir;                 // Dive heading (steered, not railed)
    float        duelEvadeTimer = 0.f;    // >0 = post-stun perfect-dodge window
    bool         duelStunEvade = false;   // This stun came from a parry or a
                                          // parried round: arm the window when
                                          // it ends. Set by DamageSystem.
    float        duelEvadeKick = 0.f;     // Disengage: cooldown between sidesteps

    // ---- RANGE attacks (lancer / cone) ----
    DuelAttack   duelAttack = DuelAttack::None;
    float        duelAtkTimer = 0.f;
    float        duelAtkDuration = 0.f;
    sf::Vector2f duelAtkDir;              // Lancer aim / cone centre line
    float        duelAtkFire = 0.f;       // Cone: time to the next round
    float        duelLancerCd = 0.f;
    float        duelConeCd = 0.f;
    float        duelConeHalf = 22.f;     // deg, cached for RenderSystem
    float        duelConeRange = 700.f;   // px, cached for RenderSystem

    // ---- MELEE tricks (feint / ram cancel) ----
    bool         duelTrick = false;       // This dive is a ram cancel: it must
                                          // not reset the mode timer on landing
    bool         bashFeint = false;       // This bash windup will break off
    bool         bashHonest = false;      // Next bash was PROMISED (dive or ram
                                          // cancel hand-off): it may not feint
    bool         lastBashFeinted = false; // Halves the next feint roll
    int          feintShotsLeft = 0;
    float        feintShotTimer = 0.f;
    bool         ramCancelRolled = false; // One reactive roll per ram link
    float        ramCancelAt = -1.f;      // Planned cancel: charge time left
                                          // at which it fires. <0 = none

    /// Disengaging, or inside the post-stun window: plasma and Rift bolts
    /// pass through (DamageSystem).
    // ---- Pack (Bloodseeker aura / execution / death-chaos) ----
    // Written by AISystem each frame; read by AISystem, TurretSystem and
    // RenderSystem. 1.0 for every unit outside a pack, so nothing changes.
    float        packMult = 1.f;          // Move speed + attack-cadence multiplier
    uint8_t      packTier = 0;            // 0 none, 1 aura, 2 execution buff, 3 feral
    float        execBuffTimer = 0.f;     // >0 = +exec_bonus from a recent execution
    float        execBonus = 0.f;
    float        feralTimer = 0.f;        // >0 = death-chaos: fights whoever is nearest
    float        feralRetarget = 0.f;
    float        feralRetargetTime = 1.f; // Stamped from death_chaos_retarget
    uint32_t     feralTargetId = 0;       // 0 = the player
    float        feralFrenzy = 0.25f;     // packMult bonus while feral
    float        feralDamage = 1.5f;      // feralMult stamped on its rounds
    bool         executed = false;        // Killed by a Bloodseeker: no scrap
    uint32_t     execTargetId = 0;        // Bloodseeker: who he is going to kill
    float        execCd = -1000.f;        // Bloodseeker: time to the next attempt.
                                          // -1000 = unset: exec_first_delay
    float        execRoll = 0.f;

    bool duelEvading() const {
        return duelShift == DuelShift::Disengage || duelEvadeTimer > 0.f;
    }
    /// Mid-dive: hull contact is not an attack (DamageSystem).
    bool duelDiving() const {
        return duelShift == DuelShift::DiveWindup || duelShift == DuelShift::Dive;
    }
    /// Any shift a stun, stagger or parry should break: everything except
    /// the disengage, which a stun only pauses (and switches its dodge off).
    bool duelBreakable() const {
        return duelShift == DuelShift::DiveWindup || duelShift == DuelShift::Dive
            || duelShift == DuelShift::DiveRecover || duelShift == DuelShift::FeintBreak
            || duelShift == DuelShift::FeintFallback || duelShift == DuelShift::ExecApproach
            || duelShift == DuelShift::ExecStrike;
    }

    // ---- Scene direction (utils/DoctrineStage). Inert in the game. ----
    // A doctrine scene has to play out the same way on every loop, so it can
    // take the unit's own choices away: no ram / bash / shooting of its own,
    // rounds aimed exactly at the hunter, and `cue` = start that ONE attack
    // now, every range, cooldown, squad and dice gate skipped. The attack
    // itself -- windup, tell, lunge, damage, stagger -- runs on the normal
    // code, which is the point.
    enum class Cue : uint8_t { None = 0, Ram, Bash, Shoot };
    struct Direction {
        bool on = false;
        bool noRam = false, noBash = false, noShoot = false;
        bool perfectAim = false;
        Cue  cue = Cue::None;
    };
    Direction direct;
    bool cued(Cue c) const { return direct.on && direct.cue == c; }
};

// Debug-only area-of-effect marker (drawn as a fading ring by DebugSystem).
struct DebugAoE {
    sf::Vector2f position;
    float radius;
    sf::Color color;
    float lifetime;
    float maxLifetime;
};

// ============================================================================
// AI STATE — private decision-making memory for AISystem
// ============================================================================
// This is the "brain" data: what the AI remembers and is currently deciding.
// It's kept separate from EnemyComponent (the "body" data other systems read)
// so AISystem can freely restructure its own internals without touching
// rendering or damage code.

struct AIState {
    uint32_t entityId = 0;
    EnemyState currentState = EnemyState::PATROL;

    // ---- Vision & memory ----
    sf::Vector2f lastKnownPlayerPos;
    sf::Vector2f lastKnownPlayerVel;    // Lets ALERT search AHEAD, not just the last spot
    float searchTimer = 0.f;
    float suspicion = 0.f;              // 0..1, builds while the player is visible
    float timeSinceSeen = 999.f;
    bool  hasSeenPlayer = false;
    float lookAroundAngle = 0.f;        // Scan sweep offset, used in ALERT
    float lookAroundTimer = 0.f;

    // ---- Patrol ----
    sf::Vector2f patrolTarget;
    float patrolWaitTimer = 0.f;

    // ---- Decision cadence ----
    float reactionTimer = 0.f;          // AI doesn't re-decide every single frame
    float reactionDelay = 0.2f;
    sf::Vector2f smoothedDesiredVel;

    // ---- Combat maneuvering ----
    Maneuver maneuver = Maneuver::STRAFE;
    float maneuverTimer = 0.f;
    float strafeDir = 1.f;              // +1 / -1, flips between maneuvers
    float preferredRange = 300.f;       // Personality: this enemy's preferred fighting distance
    float aggression = 0.5f;            // Personality: 0 = timid, 1 = reckless
    float jitterPhase = 0.f;            // Per-enemy offset so wander noise doesn't sync up

    // ---- Evasive burst ("dash") ----
    float dodgeCooldown = 0.f;
    float dodgeBurstTimer = 0.f;
    sf::Vector2f dodgeBurstDir;

    // ---- Reactive threat dodging ----
    sf::Vector2f pendingDodgeDir;
    float dodgeCommitTimer = 0.f;
    float threatReactionDelay = 0.f;    // Simulated human reaction time
    bool  threatNoticed = false;
    uint32_t trackedThreatId = 0;

    sf::Vector2f bulletDodgeDir;
    float bulletDodgeTimer = 0.f;
    float bulletReactionDelay = 0.f;

    // ---- Bullet Storm gating ----
    float stormCooldown = 0.f;
    float stormUrge = 0.f;              // Builds up under combat/asteroid pressure

    bool  initialised = false;          // Personality gets rolled once, on first update

    // ---- Storm scan throttling ----
    float stormScanTimer = 0.f;         // Limits how often the O(n) asteroid scan runs

    // ---- Unprompted evasive jukes ----
    float chaosDodgeTimer = 0.f;        // Counts down to the next random juke
    float socialCooldown = 0.f;         // social pass: no re-roll on hearing of a fight until this runs out
    float panicLevel = 0.f;             // 0..1, rises when nearby threats stack up

    // ---- Dodge burst envelope (for the animation) ----
    float dodgeBurstDuration = 0.f;
    float dodgeBurstSide = 0.f;         // -1..1, which way to bank (locked at burst start)

    // ---- Flinch: noticed a threat too late to actually evade ----
    float flinchTimer = 0.f;
    float flinchDuration = 0.f;
    sf::Vector2f flinchDir;

    // ---- Punish gating ----
    float dodgePunishCooldown = 0.f;    // Stops one bullet chaining into repeat staggers
    float threatSeenTimer = 0.f;        // >0 = a real threat is inbound, suppresses idle jukes

    // ---- Navigation through placed fields (AISystem::navSteer) ----
    std::vector<sf::Vector2f> navPath;  // corners to the goal, string-pulled
    size_t navIdx = 0;
    float  navRepath = 0.f;             // s until the route may be recomputed
};
