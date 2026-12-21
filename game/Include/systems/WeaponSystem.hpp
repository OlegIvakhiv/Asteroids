/**
 * @file WeaponSystem.hpp
 * @brief Player shooting, weapon heat, Rift Shot, and projectile steering
 *
 * CHANGED in 1.5 (playtest pass):
 *  - LIGHT vs HEAVY ATTACK. Plasma is the spam button, the Rift is the big
 *    commitment. The Rift is cheaper in energy but gated by rift_cooldown
 *    (starts when the bolt leaves), so it is slow to SHOOT, not expensive to
 *    own. Charging no longer bleeds much energy.
 *  - Plasma energy per shot x 1/sqrt(guns): energy per SECOND of fire is the
 *    same on every ship. Heat is what limits sustained fire.
 *  - Class thermal profile (ClassTuning.hpp): capacity, cooling, venting.
 *    Replaces the area-based heat capacity from 1.4.
 *
 * CHANGED in 1.4 (refit kit):
 *  - Plasma fires from the MOUNTED guns, cycling left to right while the
 *    trigger is held. Rate x 1/sqrt(guns), per-bolt damage unchanged, heat per
 *    shot rises with each extra gun. Bolts toe in to a convergence range.
 *  - The Rift fires from the SPINAL mount. Power and cost scale with the
 *    hull's energy pool, so it exists on every ship and dominates on none.
 *  - DEDICATED spinal mount (2+ guns): plasma keeps firing while the Rift
 *    charges or flies. SHARED (lone gun, or chosen): the old interlock.
 *  - Detonate with a fresh RMB press on every ship. LMB still detonates on
 *    SHARED ships, exactly as before.
 *  - Off-axis recoil kicks the nose (yaw drift). Weapon heat capacity scales
 *    with hull size.
 *  - Legacy ships (kit.valid == false) keep 1.3 behaviour.
 *
 * CHANGED in 1.3:
 *  - Homing steering for reflected (parried) bullets, in the bullet loop.
 *  - Projectile trails: rift bolts and reflected shots leave visible streaks.
 *  - EVERY trauma / hitstop / flash value is now a Lua lookup. They were
 *    partly hardcoded, which made the "too shaky" complaint untunable without
 *    a recompile.
 *
 * TWO RESOURCES (unchanged from 1.2):
 *   ENERGY � strategic budget, shared with dash and turbo.
 *   HEAT   � tactical rhythm, weapon-only, hard-locks the gun at max.
 *
 * @author Oleg Ivakhiv
 * @version 1.5
 */

#pragma once

#include "ISystem.hpp"
#include "utils/LuaConfig.hpp"
#include "core/EntityManager.hpp"
#include "core/EntityFactory.hpp"
#include "utils/InputRegistry.hpp"
#include "utils/GameConfig.hpp"
#include "utils/ClassTuning.hpp"
#include "utils/SeekTarget.hpp"
#include "systems/CruiseSystem.hpp"
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <algorithm>

class ArmsSystem;

class WeaponSystem : public ISystem {
    friend class ArmsSystem;   // the 6.5 weapons share heat, recoil and muzzles
public:
    void init(const SystemContext& ctx) override {
        m_em = ctx.em;
        m_ef = ctx.ef;
        m_worldId = ctx.worldId;
        m_playerEntityId = ctx.playerEntityId;
        m_lua = ctx.lua;
        m_riftKeyWasDown = false;
        m_riftRearmLock = false;
    }

    void update(float dt) override {
        if (!m_em || !m_lua || !m_ef) return;

        sol::table binds = (*m_lua)["key_bindings"];
        size_t playerIdx = m_em->getEntityIndex(m_playerEntityId);
        if (playerIdx == (size_t)-1) return;

        auto& playerStats = m_em->players[playerIdx];
        auto& playerTf = m_em->transforms[playerIdx];

        playerStats.shootTimer -= dt;
        if (playerStats.riftCooldown > 0.f) playerStats.riftCooldown -= dt;

        // ====================================================================
        // 0. WEAPON HEAT
        //
        // Runs BEFORE the stagger gate: the gun should keep cooling while
        // you're knocked out of control, or a stagger silently extends an
        // overheat lockout for no reason the player can see.
        // ====================================================================
        updateHeat(dt, playerStats, playerTf);

        if (playerStats.staggerTimer > 0.f || playerStats.staggerRecoverTimer > 0.f) {
            playerStats.riftCharging = false;
            updateProjectiles(dt, playerIdx);
            return;
        }

        // A repair kit running: no weapons at all (RepairSystem). A Primary
        // loadout swap in progress (InventorySystem): LMB waits it out.
        bool fireHeld = InputRegistry::isPressed(binds["fire"].get<std::string>()) && !playerStats.repairing
            && playerStats.swapTimer <= 0.f;
        bool detonateKey = InputRegistry::isPressed(
            (*m_lua)["rift_detonate_key"].get_or(std::string("MouseRight"))
        );

        // ---- Refit kit ----
        const ship::KitProfile& kit = playerStats.kit;
        const bool refit = kit.valid && kit.gunCount > 0;
        const bool riftShared = !refit || kit.riftShared;
        const float riftCostScale = refit ? kit.riftCostScale : 1.f;

        const bool riftKeyPressed = detonateKey && !m_riftKeyWasDown;
        m_riftKeyWasDown = detonateKey;
        if (!detonateKey) m_riftRearmLock = false;

        // CRUISE: shooting costs less while nothing is engaged (rock clearing).
        const float cruiseK = CruiseSystem::shotCost(*m_lua, playerStats.cruise);
        const GearMods& gear = playerStats.gear;     // 6.4: fitted gear
        const float shotEnergy = wcfg("shot_energy_cost", 3.f) * (refit ? kit.shotEnergyScale : 1.f) * cruiseK
            * gear.shotEnergyMul;
        const float shotHeat = wcfg("shot_heat", 5.0f) * (refit ? kit.shotHeatScale : 1.f) * cruiseK;
        const float riftEnergy = wcfg("rift_energy_cost", 24.f) * riftCostScale * cruiseK;
        const float riftHeat = wcfg("rift_heat", 52.f) * cruiseK;
        const float riftChargeDrain = wcfg("rift_charge_drain", 4.f) * riftCostScale;

        // ====================================================================
        // 1. RIFT SHOT CHARGING
        // ====================================================================
        // A non-stock Heavy is ArmsSystem's (6.6): sections 1-2 are the Rift only.
        const bool canStartRift =
            playerStats.heavyStock &&
            !playerStats.repairing &&
            !m_riftRearmLock &&
            playerStats.riftCooldown <= 0.f &&
            !playerStats.riftBoltInFlight &&
            !playerStats.riftCharging &&
            !playerStats.weaponOverheated &&
            playerStats.energyDrive >= riftEnergy &&
            // Under overdrive the Rift generates no heat, so gating it on a
            // heat budget it will never spend would lock out the one weapon
            // the buff most exists to enable.
            (playerStats.overdriveTimer > 0.f ||
                playerStats.weaponHeat + riftHeat < playerStats.maxWeaponHeat);

        if (detonateKey && canStartRift) {
            playerStats.riftCharging = true;
            playerStats.riftChargeTimer = 0.f;
        }
        else if (playerStats.heavyStock && detonateKey && !m_riftRearmLock
            && !playerStats.riftCharging && !playerStats.riftBoltInFlight) {
            if (m_denyCooldown <= 0.f) {
                m_denyCooldown = 0.35f;
                spawnDenyPuff(playerTf);
            }
        }
        if (m_denyCooldown > 0.f) m_denyCooldown -= dt;

        if (playerStats.riftCharging) {
            playerStats.riftChargeTimer += dt;
            playerStats.energyDrive = std::max(0.f, playerStats.energyDrive - riftChargeDrain * dt);

            const float chargeTime = std::max(0.1f, (*m_lua)["rift_charge_time"].get_or(0.6f) * gear.riftChargeMul
                / std::max(0.1f, playerStats.heavyScale2));
            const float chargeT = std::clamp(playerStats.riftChargeTimer / chargeTime, 0.f, 1.f);
            playerStats.heavyChargeU = chargeT;   // 7.3 HUD

            // Sparks converge INWARD on the nose � reads as gathering energy.
            const int sparkCount = 1 + static_cast<int>(chargeT * 3.f);
            for (int n = 0; n < sparkCount; ++n) {
                float rotRad = (playerTf.rotation - 90.f) * 3.14159f / 180.f;
                sf::Vector2f fwd(std::cos(rotRad), std::sin(rotRad));
                sf::Vector2f nosePos = refit
                    ? localToWorld(playerTf, spinalMuzzleLocal(kit, 2.f))
                    : playerTf.position + fwd * 40.f;

                float a = (rand() % 360) * 3.14159f / 180.f;
                float dist = 60.f + rand() % 50;
                sf::Vector2f from = nosePos + sf::Vector2f(std::cos(a), std::sin(a)) * dist;
                sf::Vector2f toward = (nosePos - from);
                float tl = std::sqrt(toward.x * toward.x + toward.y * toward.y);
                if (tl > 0.01f) toward /= tl;

                m_em->particles.push_back({
                    from,
                    toward * (dist / 0.16f),
                    sf::Color(static_cast<uint8_t>(180 + rand() % 75), 80, 255,
                              static_cast<uint8_t>(150 + 105 * chargeT)),
                    0.16f, 0.16f,
                    2.5f + chargeT * 3.f
                    });
            }

            m_em->cameraTrauma = std::max(m_em->cameraTrauma,
                wcfg("rift_charge_trauma", 0.12f) * chargeT * chargeT);

            if (!detonateKey) {
                playerStats.riftCharging = false;
                playerStats.riftChargeTimer = 0.f;
            }
            else if (playerStats.riftChargeTimer >= chargeTime) {
                playerStats.riftCharging = false;
                playerStats.riftChargeTimer = 0.f;

                float rotRad = (playerTf.rotation - 90.f) * 3.14159f / 180.f;
                sf::Vector2f fwd(std::cos(rotRad), std::sin(rotRad));
                sf::Vector2f spawnPos = refit
                    ? localToWorld(playerTf, spinalMuzzleLocal(kit, 18.f))
                    : playerTf.position + fwd * 55.f;
                sf::Vector2f vel = fwd * ((*m_lua)["rift_bullet_speed"].get_or(1100.f) * playerStats.heavyScale2
                    + inheritSpeed(playerIdx, fwd));

                playerStats.energyDrive = std::max(0.f, playerStats.energyDrive - riftEnergy);
                addHeat(playerStats, riftHeat, playerTf.position);

                // The heavy attack's real price is TIME. Starts on release, so
                // a detonation never shortens it.
                playerStats.riftCooldownMax = wcfg("rift_cooldown", 2.0f) * gear.cooldownMul
                    / std::max(0.1f, playerStats.heavyScale2);
                playerStats.riftCooldown = playerStats.riftCooldownMax;

                // Recoil: impulse, so it ADDS to your momentum.
                const float recoil = wcfg("rift_recoil_impulse", 26.f);
                b2Body_ApplyLinearImpulseToCenter(m_em->physics[playerIdx].bodyId,
                    { -fwd.x * recoil, -fwd.y * recoil }, true);
                // A Rift from a wing tip yanks the nose. Put it on the centreline
                // and it does not -- the editor says so, the physics agrees.
                if (refit) addRecoilYaw(playerStats, kit.gunPosPx[kit.spinalSlot].x, recoil);

                m_em->addTrauma(wcfg("rift_fire_trauma", 0.40f));
                m_em->cameraZoomKick = -wcfg("rift_fire_zoom_kick", 0.05f);
                m_em->spawnScreenFlash(sf::Color(170, 90, 255), 0.14f,
                    wcfg("rift_fire_flash_alpha", 45.f));
                m_em->spawnShockRing(spawnPos, 15.f, 150.f, 0.30f,
                    sf::Color(190, 100, 255), 5.f, 235.f);

                uint32_t boltId = m_ef->createRiftBolt(*m_em, spawnPos, vel,
                    playerTf.rotation, *m_lua, m_worldId);
                {
                    const size_t bi = m_em->getEntityIndex(boltId);
                    if (bi != (size_t)-1) {
                        const float p = refit ? kit.riftPower : 1.f;
                        // Static Hoard (6.7): the bank pays +1 % per point into this shot.
                        const float hoardK = 1.f + 0.01f * playerStats.hoard;
                        playerStats.hoard = 0.f;
                        m_em->bullets[bi].damage *= p * gear.riftDmgMul * playerStats.heavyScale * hoardK;
                        m_em->bullets[bi].knockback *= p;
                        // Rift Amplifier (6.8b): a bigger bolt, a bigger hitbox.
                        if (playerStats.fx & fx::RIFT_SIPHON) {
                            const float k = wcfg("rift_amp_scale", 1.6f);
                            b2ShapeId sid;
                            if (b2Body_GetShapes(m_em->physics[bi].bodyId, &sid, 1) > 0 && b2Shape_GetType(sid) == b2_circleShape) {
                                b2Circle c = b2Shape_GetCircle(sid);
                                c.radius *= k;
                                b2Shape_SetCircle(sid, &c);
                            }
                            auto& sh = m_em->renders[bi].shape;
                            for (size_t q = 0; q < sh.getPointCount(); ++q) sh.setPoint(q, sh.getPoint(q) * k);
                            m_em->physicsShapes[bi].radius *= k;
                        }
                    }
                }
                playerStats.riftBoltEntityId = boltId;
                playerStats.riftBoltInFlight = true;

                // Muzzle blast: cone backwards, not a ring.
                for (int n = 0; n < 22; ++n) {
                    float spread = ((rand() % 120) - 60) * 3.14159f / 180.f;
                    sf::Vector2f d(
                        -fwd.x * std::cos(spread) + fwd.y * std::sin(spread),
                        -fwd.x * std::sin(spread) - fwd.y * std::cos(spread)
                    );
                    m_em->particles.push_back({
                        spawnPos,
                        d * static_cast<float>(250 + rand() % 250),
                        sf::Color(160, 60, 255, 220),
                        0.22f, 0.22f,
                        4.f + rand() % 3
                        });
                }
            }
        }

        // ====================================================================
        // 2. RIFT BOLT DETONATION
        // ====================================================================
        if (playerStats.riftBoltInFlight) {
            size_t boltIdx = m_em->getEntityIndex(playerStats.riftBoltEntityId);

            if (boltIdx == (size_t)-1) {
                playerStats.riftBoltInFlight = false;
                playerStats.riftBoltEntityId = 0;
            }
            else if (riftKeyPressed) {
                // Fresh RMB press: works on every ship, and is the ONLY way on a
                // dedicated mount, where LMB is busy firing plasma.
                detonate(boltIdx, playerIdx, playerStats);
                m_riftRearmLock = true;   // holding on does not start a new charge
            }
            else if (riftShared && fireHeld && playerStats.shootTimer <= 0 && !playerStats.isParrying) {
                detonate(boltIdx, playerIdx, playerStats);
            }
        }

        // ====================================================================
        // 3. NORMAL SHOOTING
        // ====================================================================
        // A non-stock Primary is ArmsSystem's (6.5): this section is plasma only.
        const bool canFire =
            playerStats.primaryStock &&
            fireHeld &&
            playerStats.shootTimer <= 0 &&
            // The interlock only binds a SHARED mount. A dedicated spinal gun
            // leaves the plasma guns free -- that is what the third gun buys.
            (!riftShared || (!playerStats.riftCharging && !playerStats.riftBoltInFlight)) &&
            !playerStats.parryWhiffRecovery &&
            !playerStats.weaponOverheated &&
            playerStats.energyDrive >= shotEnergy;

        if (canFire) {
            float rotRad = (playerTf.rotation - 90.f) * 3.14159f / 180.f;
            sf::Vector2f direction(std::cos(rotRad), std::sin(rotRad));
            float bulletSpeed = (*m_lua)["bullet_speed"].get_or(800.f) * gear.projSpeedMul * playerStats.primaryScale2;
            sf::Vector2f spawnPos = playerTf.position + direction * 50.f;
            float bulletAngle = playerTf.rotation;
            float gunLocalX = 0.f;
            float perShotFeel = 1.f;

            if (refit) {
                // Minigun rotation through the plasma guns, left to right.
                const int n = std::max(1, kit.primaryCount);
                const int slot = kit.primarySlots[playerStats.plasmaCycle % n];
                playerStats.plasmaCycle = (playerStats.plasmaCycle + 1) % n;

                const sf::Vector2f mount = kit.gunPosPx[slot];
                const sf::Vector2f muzzle = kit.gunMuzzlePx[slot];   // model spike tip, if any
                spawnPos = localToWorld(playerTf, { muzzle.x, muzzle.y - 10.f });
                gunLocalX = mount.x - kit.centreOfMassPx.x;

                // Toe-in: every barrel aims at one point ahead of the ship, so
                // wing guns straddle up close and stack at range.
                const sf::Vector2f conv = playerTf.position
                    + direction * convergence(playerStats, playerTf);
                sf::Vector2f d = conv - spawnPos;
                const float dl = std::sqrt(d.x * d.x + d.y * d.y);
                if (dl > 1.f) direction = d / dl;
                bulletAngle = std::atan2(direction.y, direction.x) * 180.f / 3.14159f + 90.f;

                // More barrels = more shots per second. Keep the shake per
                // SECOND close to one gun's, or four guns is an earthquake.
                perShotFeel = 1.f / std::sqrt(std::sqrt(static_cast<float>(n)));
            }

            const auto fireBolt = [&](sf::Vector2f dir, float ang) {
                // 6.8: the bolt leaves with the ship's forward speed on top of its own.
                const uint32_t id = m_ef->createBullet(*m_em, spawnPos, dir * (bulletSpeed + inheritSpeed(playerIdx, dir)),
                    ang, *m_lua, m_worldId);
                if (gear.rangeMul != 1.f) {
                    const size_t bi = m_em->getEntityIndex(id);
                    if (bi != (size_t)-1 && bi < m_em->bullets.size()) m_em->bullets[bi].lifetime *= gear.rangeMul;
                }
                // Cogitator rigs and the gun's own rarity (a looted Purple Repeater hits harder).
                if (gear.plasmaDmgMul != 1.f || playerStats.primaryScale != 1.f) {
                    const size_t bi = m_em->getEntityIndex(id);
                    if (bi != (size_t)-1 && bi < m_em->bullets.size())
                        m_em->bullets[bi].damage *= gear.plasmaDmgMul * playerStats.primaryScale;
                }
                // Painted plasma. The bolt is the player's colour; the Rift stays violet.
                if (refit) {
                    const size_t bi = m_em->getEntityIndex(id);
                    if (bi != (size_t)-1 && bi < m_em->renders.size()) {
                        const sf::Color pc = playerStats.livery.paint.plasma;
                        m_em->renders[bi].shape.setFillColor(pc);
                        m_em->renders[bi].shape.setOutlineColor(sf::Color(
                            std::min(255, pc.r + 60), std::min(255, pc.g + 60), std::min(255, pc.b + 60)));
                    }
                }
                return id;
            };
            const uint32_t boltId = fireBolt(direction, bulletAngle);
            // Echo Cogitator (6.7): every 6th bolt fires twice, the echo a hair off-line.
            if (playerStats.fx & fx::ECHO) {
                if (++m_echoCount >= 6) {
                    m_echoCount = 0;
                    const float a = (bulletAngle - 90.f + 2.5f) * 3.14159f / 180.f;
                    fireBolt({ std::cos(a), std::sin(a) }, bulletAngle + 2.5f);
                    m_em->spawnShockRing(spawnPos, 3.f, 22.f, 0.14f, playerStats.livery.paint.plasma, 2.f, 220.f);
                }
            }
            playerStats.shootTimer = (*m_lua)["fire_rate"].get_or(0.2f)
                * (refit ? kit.fireIntervalScale : 1.f)
                / std::max(0.1f, gear.fireRateMul * playerStats.fxFireRateMul * playerStats.primaryScale2);

            playerStats.energyDrive = std::max(0.f, playerStats.energyDrive - shotEnergy);
            playerStats.primarySpent += shotEnergy;   // 6.9 energy rule
            addHeat(playerStats, shotHeat, playerTf.position);

            // Recoil scales with heat: a hot gun kicks harder.
            const float heatT = playerStats.weaponHeat / std::max(1.f, playerStats.maxWeaponHeat);
            const float kick = wcfg("shot_recoil_impulse", 3.0f) * (1.f + heatT * 0.8f) * perShotFeel;
            b2Body_ApplyLinearImpulseToCenter(m_em->physics[playerIdx].bodyId,
                { -direction.x * kick, -direction.y * kick }, true);
            if (refit) addRecoilYaw(playerStats, gunLocalX, kick);

            m_em->addTrauma(wcfg("shot_trauma", 0.10f) * (1.f + heatT) * perShotFeel);

            // Muzzle flash shifts cyan -> orange -> white as heat rises.
            const int flashCount = 5 + static_cast<int>(heatT * 5.f);
            for (int n = 0; n < flashCount; ++n) {
                float spread = ((rand() % 80) - 40) * 3.14159f / 180.f;
                sf::Vector2f sparkDir(
                    direction.x * std::cos(spread) - direction.y * std::sin(spread),
                    direction.x * std::sin(spread) + direction.y * std::cos(spread)
                );
                float spd = 150.f + rand() % 200;
                m_em->particles.push_back({
                    spawnPos,
                    sparkDir * spd,
                    heatMix(playerStats.livery.paint.plasma, heatT, 230),
                    0.08f + (rand() % 6) / 100.f,
                    0.12f,
                    2.5f + rand() % 2 + heatT * 2.f
                    });
            }
        }
        else if (playerStats.primaryStock && fireHeld && playerStats.weaponOverheated && m_denyCooldown <= 0.f) {
            m_denyCooldown = 0.25f;
            spawnDenyPuff(playerTf);
        }

        // ====================================================================
        // 4. PROJECTILE UPDATE (homing, trails, lifetime)
        // ====================================================================
        updateProjectiles(dt, playerIdx);
    }

private:
    // ========================================================================
    // PROJECTILES: homing steering, trails, lifetime
    // ========================================================================
    /**
     * @brief A Rakshari MOLTEN IRON BOLT in flight.
     *
     * It COOLS: yellow-white core at the muzzle, the hot orange of the sheet,
     * then down to dull iron with a rusty rim over its nominal range. A dim
     * round is not a spent round.
     *
     * It never VANISHES in sight: it's a lump of metal, not plasma. Past its
     * nominal lifetime it keeps flying while it's on screen; only once it has
     * left the view is it retired (and a hard cap of `kMaxAge` keeps a stray
     * one from circling forever in a big arena).
     */
    void moltenBolt(size_t i, BulletComponent& b) {
        static constexpr float kMaxAge = 12.f, kMargin = 160.f;
        const float u = std::clamp(b.age / std::max(0.1f, b.life0), 0.f, 1.f);
        const auto mix = [](sf::Color a, sf::Color c, float t) {
            return sf::Color(static_cast<uint8_t>(a.r + (c.r - a.r) * t), static_cast<uint8_t>(a.g + (c.g - a.g) * t),
                static_cast<uint8_t>(a.b + (c.b - a.b) * t), static_cast<uint8_t>(a.a + (c.a - a.a) * t));
        };
        static const sf::Color white(255, 214, 150), hot(255, 150, 50), iron(132, 116, 108);
        static const sf::Color rimHot(130, 40, 22, 235), rimCold(96, 52, 38, 235);
        auto& sh = m_em->renders[i].shape;
        sh.setFillColor(u < 0.25f ? mix(white, hot, u / 0.25f) : mix(hot, iron, (u - 0.25f) / 0.75f));
        sh.setOutlineColor(mix(rimHot, rimCold, u));

        if (b.lifetime > 0.f || b.markedForDestroy || !m_em->camValid) return;
        if (b.age > kMaxAge) return;
        const sf::Vector2f d = m_em->transforms[i].position - m_em->camCentre;
        const sf::Vector2f h = m_em->camSize * 0.5f + sf::Vector2f(kMargin, kMargin);
        if (std::fabs(d.x) < h.x && std::fabs(d.y) < h.y) b.lifetime = 0.05f;   // still in sight: keeps flying
    }

    /**
     * @brief A ballistic player round (7.2): no range, it flies on while it's
     * in sight and is retired once it has left the view. `lifetime` stays
     * high in flight, so "time left" still means "it hit something" to the
     * code that watches rounds (ArmsSystem's ricochets).
     */
    void endlessRound(size_t i, BulletComponent& b) {
        static constexpr float kMaxAge = 8.f, kMargin = 140.f;
        if (b.markedForDestroy || !m_em->camValid) return;
        const sf::Vector2f d = m_em->transforms[i].position - m_em->camCentre;
        const sf::Vector2f h = m_em->camSize * 0.5f + sf::Vector2f(kMargin, kMargin);
        const bool inSight = std::fabs(d.x) < h.x && std::fabs(d.y) < h.y;
        b.lifetime = (inSight && b.age < kMaxAge) ? std::max(b.lifetime, 1.f) : 0.f;
    }

    void updateProjectiles(float dt, size_t playerIdx) {
        (void)playerIdx;

        for (size_t i = m_em->bullets.size(); i-- > 0; ) {
            b2BodyId bodyId = m_em->physics[i].bodyId;
            if (!b2Body_IsValid(bodyId)) continue;

            BodyUserData* ud = bodyUD(bodyId);
            BodyType type = ud ? ud->type : BodyType::Asteroid;
            if (type != BodyType::Bullet) continue;

            auto& bullet = m_em->bullets[i];
            // The lifetime it was really fired with: callers re-tune a round
            // after the factory made it, so read it on its first frame.
            if (bullet.age <= 0.f) bullet.life0 = bullet.lifetime;
            bullet.age += dt;
            bullet.lifetime -= dt;
            if (bullet.molten && bullet.isEnemyBullet) moltenBolt(i, bullet);
            if (bullet.endless) endlessRound(i, bullet);

            // ---- Trace (the Barge's heavy slug) ----
            // Short-lived embers dropped along the path: a hot line that
            // shows the lane the slug is cutting, fading in ~0.2s.
            if (bullet.trail) {
                const auto& bt = m_em->transforms[i];
                for (int k = 0; k < 2; ++k) {
                    const float f = k * 0.5f;
                    m_em->particles.push_back({ bt.position - bt.velocity * (dt * f),
                        bt.velocity * -0.04f, sf::Color(255, static_cast<uint8_t>(150 + rand() % 60), 80, 220),
                        0.20f, 0.20f, 3.f });
                }
            }

            // ================================================================
            // MINES: arm, then wait, then count down
            // ================================================================
            // The proximity trigger starts a FUSE rather than detonating, so a
            // mine denies a route instead of punishing a single frame of
            // contact. Once lit it cannot be un-lit -- backing off saves you
            // from the blast, not from the mine.
            if (bullet.isMine) {
                if (bullet.armTimer > 0.f) {
                    bullet.armTimer -= dt;
                    if (bullet.armTimer <= 0.f) {
                        bullet.mineArmed = true;
                        m_em->spawnShockRing(m_em->transforms[i].position,
                            4.f, 26.f, 0.24f, sf::Color(255, 140, 50), 2.f, 200.f);
                    }
                }

                const sf::Vector2f mp = m_em->transforms[i].position;

                if (bullet.mineArmed && bullet.mineFuse <= 0.f) {

                    // ---- ZONE TRIGGER: THE PLAYER ONLY ----
                    // Rakshari crossing a minefield set nothing off. That is
                    // deliberate: if his own squad tripped these by flying
                    // past, a Maniac in a pack would clear his own field
                    // within seconds and the hazard would never reach you.
                    // They can still set one off by DAMAGING it -- a stray
                    // round, a blast, a bash -- which is handled in
                    // DamageSystem, not here.
                    const size_t pIdx = m_em->getEntityIndex(m_playerEntityId);
                    if (pIdx != (size_t)-1) {
                        const sf::Vector2f d = m_em->transforms[pIdx].position - mp;
                        if (d.x * d.x + d.y * d.y <= bullet.mineTrigger * bullet.mineTrigger)
                            m_em->lightMineFuse(bullet, mp);
                    }
                }
                else if (bullet.mineFuse > 0.f) {
                    bullet.mineFuse -= dt;

                    const float urgency = 1.f - std::clamp(
                        bullet.mineFuse / std::max(0.1f, bullet.mineFuseTime), 0.f, 1.f);
                    if ((rand() % 100) < static_cast<int>(20 + 65 * urgency)) {
                        m_em->particles.push_back({ mp,
                            { (float)((rand() % 120) - 60), (float)((rand() % 120) - 60) },
                            sf::Color(255, static_cast<uint8_t>(90 - 50 * urgency), 45, 240),
                            0.14f, 0.14f, 3.f + 2.f * urgency });
                    }

                    if (bullet.mineFuse <= 0.f) bullet.markedForDestroy = true;
                }

                // ---- Decay ----
                // An unlit mine runs out (mine_lifetime) and FIZZLES -- no
                // blast, DamageSystem reads lifetime <= 0 without a mark as
                // "expired" -- which frees its slot under mine_max_active.
                // A lit one always gets to finish its fuse.
                if (bullet.mineFuse > 0.f) bullet.lifetime = std::max(bullet.lifetime, 0.05f);

                m_em->transforms[i].rotation += 26.f * dt;
                continue;   // mines do no rocket steering
            }

            // ================================================================
            // ROCKETS: track, then skid
            // ================================================================
            // The tracking phase is genuinely hard to escape. When it expires
            // the steering collapses to skidTurnRate and the rocket keeps
            // going roughly where it was pointed -- it drifts rather than
            // gives up, so a player who breaks the lock still has to leave the
            // line it committed to. A rocket that misses stays live on its
            // fuse; DamageSystem detonates it when the fuse or a contact ends
            // it, never a silent despawn.
            if (bullet.isRocket) {
                if (bullet.armTimer > 0.f) bullet.armTimer -= dt;

                if (bullet.trackTimer > 0.f) {
                    bullet.trackTimer -= dt;
                    if (bullet.trackTimer <= 0.f) {
                        bullet.homingTurnRate = bullet.skidTurnRate;
                        // Visible hand-off: the motor stops steering and the
                        // rocket lights up as it starts to drift.
                        m_em->spawnImpact(m_em->transforms[i].position,
                            sf::Color(255, 170, 60), { 0.f, 0.f });
                    }
                }

                const b2Vec2 rv = b2Body_GetLinearVelocity(bodyId);
                const sf::Vector2f v(rv.x * SCALE, rv.y * SCALE);

                // ---- WILD: sent, tumbling, and slowing ----
                // It travels the way you hit it. The tumble is the read that
                // it is no longer guided, but the PATH stays honest, because a
                // parried rocket that curved away from everything was a high
                // risk with no payoff. It bleeds speed and goes off on its own
                // once it stalls, so a parry always ends in a detonation
                // somewhere -- the only question is where you put it.
                // ---- SEEKING: a parried rocket that picked a victim ----
                // (DamageSystem::parryRocket.) Constant speed, a drunken
                // weave that tightens as it closes, and no collisions on the
                // way (mask 0), so it ALWAYS arrives: it detonates when it
                // reaches the victim's centre. Victim gone -> pick another;
                // nothing left -> it falls through to the old wild flight
                // below and goes off when it stalls.
                if (bullet.isWild && bullet.seekSpeed > 0.f) {
                    size_t t = bullet.seekTargetId ? m_em->getEntityIndex(bullet.seekTargetId) : (size_t)-1;
                    if (t == (size_t)-1 || m_em->healths[t].currentHp <= 0.f) {
                        bullet.seekTargetId = seek::pickTarget(*m_em, m_em->transforms[i].position,
                            wcfg("parry_rocket_seek_range", 1300.f), m_playerEntityId,
                            m_em->transforms[i].entityId,
                            wcfg("parry_rocket_ship_weight", 3.f), wcfg("parry_rocket_rock_weight", 1.f));
                        t = bullet.seekTargetId ? m_em->getEntityIndex(bullet.seekTargetId) : (size_t)-1;
                    }
                    if (t == (size_t)-1) {
                        bullet.seekSpeed = 0.f;          // nothing left: plain wild flight
                    }
                    else {
                        const sf::Vector2f p = m_em->transforms[i].position;
                        const sf::Vector2f to = m_em->transforms[t].position - p;
                        const float d = std::sqrt(to.x * to.x + to.y * to.y);
                        if (d < wcfg("parry_rocket_hit_radius", 30.f)) {
                            bullet.markedForDestroy = true;   // DamageSystem detonates it
                        }
                        else {
                            bullet.seekWobble += dt;
                            const float ph = bullet.seekWobble;
                            const float amp = bullet.seekWobbleAmp * std::clamp(d / 320.f, 0.08f, 1.f);
                            const float wob = amp * (0.65f * std::sin(ph * 7.3f) + 0.35f * std::sin(ph * 13.1f + 1.7f))
                                * 3.14159265f / 180.f;
                            const sf::Vector2f n = to / d;
                            const sf::Vector2f want(n.x * std::cos(wob) - n.y * std::sin(wob),
                                                    n.x * std::sin(wob) + n.y * std::cos(wob));
                            const b2Vec2 cv = b2Body_GetLinearVelocity(bodyId);
                            float ca = std::atan2(cv.y, cv.x);
                            const float wa = std::atan2(want.y, want.x);
                            float da = wa - ca;
                            while (da > 3.14159265f)  da -= 6.2831853f;
                            while (da < -3.14159265f) da += 6.2831853f;
                            // Close in, the turn rate climbs: it cannot orbit its victim.
                            const float turn = bullet.seekTurn * (1.f + 2.f * std::clamp(1.f - d / 200.f, 0.f, 1.f))
                                * 3.14159265f / 180.f * dt;
                            ca += std::clamp(da, -turn, turn);
                            const float sp = bullet.seekSpeed / SCALE;
                            b2Body_SetLinearVelocity(bodyId, { std::cos(ca) * sp, std::sin(ca) * sp });
                            bullet.lifetime = std::max(bullet.lifetime, 0.3f);   // never expires mid-hunt
                        }
                    }
                }
                else if (bullet.isWild && bullet.wildDrag > 0.f) {
                    const b2Vec2 v0 = b2Body_GetLinearVelocity(bodyId);
                    const float decay = std::exp(-bullet.wildDrag * dt);
                    b2Body_SetLinearVelocity(bodyId, { v0.x * decay, v0.y * decay });

                    const float spd = std::sqrt(v0.x * v0.x + v0.y * v0.y) * SCALE;
                    if (spd < bullet.wildStallSpeed) bullet.markedForDestroy = true;
                }

                // A live rocket points where it flies. A parried one tumbles:
                // the spin IS the "no longer aimed at anything" read.
                if (bullet.spin != 0.f) {
                    m_em->transforms[i].rotation += bullet.spin * dt;

                    // Fake the second axis. The shape is flat, so squashing it
                    // on its own phase reads as end-over-end tumbling rather
                    // than as a sprite spinning on the spot.
                    //
                    // The phase has to ADVANCE. It used to be driven by the
                    // (now retired) wander term, and when wander was removed
                    // the phase froze -- leaving every parried rocket pinned at
                    // whatever squash it happened to start on, usually a thin
                    // sliver. That is why the parried rocket looked small and
                    // washed out.
                    bullet.tumblePhase += dt * 7.4f;
                    const float w = std::fabs(std::cos(bullet.tumblePhase));
                    m_em->renders[i].shape.setScale({ 0.40f + 0.60f * w, 1.f });
                }
                else if (std::fabs(v.x) + std::fabs(v.y) > 1.f) {
                    m_em->transforms[i].rotation =
                        std::atan2(v.y, v.x) * 180.f / 3.14159f + 90.f;
                }

                // Exhaust. Wild rockets burn white-hot and throw more of it --
                // at a glance you can tell which ones are now yours.
                // Trail carries the ownership colour too, so a parried rocket
                // is readable from the streak alone when the body itself is
                // mid-tumble and briefly edge-on.
                const int rate = bullet.isWild ? 3 : 1;
                for (int k = 0; k < rate; ++k) {
                    const float jx = ((rand() % 60) - 30);
                    const float jy = ((rand() % 60) - 30);
                    m_em->particles.push_back({
                        m_em->transforms[i].position,
                        { -v.x * 0.18f + jx, -v.y * 0.18f + jy },
                        bullet.isWild ? sf::Color(255, 220, 60, 235)
                                      : sf::Color(255, 110, 35, 205),
                        0.22f, 0.22f,
                        bullet.isWild ? 5.f : 3.f });
                }

                // Fuse warning: it gets visibly agitated before it goes off,
                // so a rocket about to expire next to you is a warning and not
                // an ambush.
                if (bullet.lifetime < 0.6f && (rand() % 100) < 45) {
                    m_em->particles.push_back({
                        m_em->transforms[i].position,
                        { (float)((rand() % 200) - 100), (float)((rand() % 200) - 100) },
                        sf::Color(255, 90, 40, 230), 0.14f, 0.14f, 3.f });
                }
            }

            // ================================================================
            // HOMING
            //
            // Steering by ROTATING the velocity vector, not by re-pointing it
            // at the target. A hard re-point makes the shot snap to the enemy
            // and look like a scripted hit; a bounded turn rate makes it curve,
            // and lets a fast enemy genuinely outrun a bad angle.
            // ================================================================
            if (bullet.homingTargetEntityId != 0 && bullet.homingTurnRate > 0.f) {
                size_t tIdx = m_em->getEntityIndex(bullet.homingTargetEntityId);

                if (tIdx == (size_t)-1) {
                    bullet.homingTargetEntityId = 0;   // target died; fly straight
                }
                else {
                    const sf::Vector2f myPos = m_em->transforms[i].position;
                    const b2Vec2 bv = b2Body_GetLinearVelocity(bodyId);
                    const sf::Vector2f vel(bv.x * SCALE, bv.y * SCALE);
                    const float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y);

                    if (speed > 1.f) {
                        // Lead the target rather than chasing its current
                        // position � pure pursuit curves in behind a moving
                        // enemy and often never closes.
                        const b2Vec2 tvb = b2Body_GetLinearVelocity(m_em->physics[tIdx].bodyId);
                        const sf::Vector2f tVel(tvb.x * SCALE, tvb.y * SCALE);
                        sf::Vector2f toT = m_em->transforms[tIdx].position - myPos;
                        const float dist = std::sqrt(toT.x * toT.x + toT.y * toT.y);
                        const float lead = std::min(dist / speed, 0.6f);
                        toT += tVel * lead;

                        const float tl = std::sqrt(toT.x * toT.x + toT.y * toT.y);
                        if (tl > 0.01f) {
                            toT /= tl;
                            const sf::Vector2f dir = vel / speed;

                            // Signed angle between current heading and desired.
                            const float cross = dir.x * toT.y - dir.y * toT.x;
                            const float dot = std::clamp(dir.x * toT.x + dir.y * toT.y, -1.f, 1.f);
                            const float angle = std::atan2(cross, dot);   // radians

                            const float maxTurn = bullet.homingTurnRate * 3.14159f / 180.f * dt;
                            const float turn = std::clamp(angle, -maxTurn, maxTurn);

                            const float c = std::cos(turn), s = std::sin(turn);
                            const sf::Vector2f nd(dir.x * c - dir.y * s, dir.x * s + dir.y * c);

                            b2Body_SetLinearVelocity(bodyId,
                                { nd.x * speed / SCALE, nd.y * speed / SCALE });

                            m_em->transforms[i].velocity = nd * speed;
                        }
                    }
                }
            }

            // ---- Trails for the loud projectiles ----
            if (bullet.isRiftBolt && (rand() % 2 == 0)) {
                m_em->particles.push_back({
                    m_em->transforms[i].position,
                    { 0.f, 0.f },
                    sf::Color(180, 60, 255, 180),
                    0.12f, 0.12f,
                    6.f
                    });
            }
            else if (bullet.isReflected) {
                m_em->particles.push_back({
                    m_em->transforms[i].position,
                    { 0.f, 0.f },
                    sf::Color(255, 215, 90, 200),
                    0.16f, 0.16f,
                    5.f
                    });
            }

            // ---- Fade out for plain player bullets ----
            if (!bullet.isEnemyBullet && !bullet.isRiftBolt && !bullet.isReflected) {
                float maxLifetime = (*m_lua)["bullet_lifetime"].get_or(1.5f);
                float ratio = std::max(0.f, bullet.lifetime / maxLifetime);
                if (bullet.armsRound) ratio = std::clamp(bullet.lifetime / std::max(0.01f, bullet.life0 * 0.4f), 0.f, 1.f);
                auto& shape = m_em->renders[i].shape;
                sf::Color outlineCol = shape.getOutlineColor();
                sf::Color fillCol = shape.getFillColor();
                outlineCol.a = static_cast<uint8_t>(ratio * 255);
                fillCol.a = static_cast<uint8_t>(ratio * 255);
                shape.setOutlineColor(outlineCol);
                shape.setFillColor(fillCol);
            }

            if (bullet.lifetime <= 0 || bullet.markedForDestroy) {
                // ORDNANCE IS NOT DESTROYED HERE.
                // This was the bug behind "it just disappears instead of
                // exploding": rockets and mines carry a blast that lives in
                // DamageSystem, and destroying them here removed the entity
                // before that code ever ran. Everything that ends a rocket or
                // a mine -- fuse, stall, contact, gunfire -- has to funnel
                // through the same detonation, so this loop leaves them alone
                // and DamageSystem's destroy pass picks them up next.
                if (bullet.isRocket || bullet.isMine) continue;
                m_em->destroyEntity(i);
            }
        }
    }

    // ========================================================================
    // RIFT DETONATION
    // ========================================================================
    /// How far `p` is from the nearest point of body j's real shapes (0 inside).
    float hullDistance(size_t j, sf::Vector2f p) const {
        const b2BodyId body = m_em->physics[j].bodyId;
        b2ShapeId shapes[16];
        const int n = b2Body_IsValid(body) ? b2Body_GetShapes(body, shapes, 16) : 0;
        float best = FLT_MAX;
        const b2Vec2 t{ p.x / SCALE, p.y / SCALE };
        for (int k = 0; k < n; ++k) {
            if (b2Shape_IsSensor(shapes[k])) continue;
            const b2Vec2 c = b2Shape_GetClosestPoint(shapes[k], t);
            const float dx = (c.x - t.x) * SCALE, dy = (c.y - t.y) * SCALE;
            best = std::min(best, std::sqrt(dx * dx + dy * dy));
        }
        if (best < FLT_MAX) return best;
        const sf::Vector2f d = p - m_em->transforms[j].position;   // no shapes: the old guess
        return std::max(0.f, std::sqrt(d.x * d.x + d.y * d.y) - 20.f);
    }
    void detonate(size_t boltIdx, size_t playerIdx, PlayerComponent& playerStats) {
        const sf::Vector2f boltPos = m_em->transforms[boltIdx].position;

        // Rift Siphon (6.7): every enemy the detonation catches refunds energy,
        // paid on the way out whichever mode it was.
        int siphon = 0;
        struct SiphonPay {
            int& n; PlayerComponent& ps; float per;
            ~SiphonPay() { if (n > 0) ps.energyDrive = std::min(ps.maxEnergyDrive, ps.energyDrive + per * n); }
        } siphonPay{ siphon, playerStats, 0.f };

        float nearestDist = FLT_MAX;
        size_t nearestIdx = (size_t)-1;
        BodyType nearestType = BodyType::Asteroid;

        for (size_t j = 0; j < m_em->physics.size(); ++j) {
            if (j == playerIdx || j == boltIdx) continue;
            BodyUserData* ud2 = bodyUD(m_em->physics[j].bodyId);
            if (!ud2 || ud2->type == BodyType::Bullet) continue;

            // 7.2: distance to the HULL ITSELF, not to a guessed circle round
            // its centre: the bolt beside a wing tip or a Dreadnought's flank
            // is beside the ship.
            const float surfaceDist = hullDistance(j, boltPos);
            if (surfaceDist < nearestDist) {
                nearestDist = surfaceDist;
                nearestIdx = j;
                nearestType = ud2->type;
            }
        }

        // Rift Amplifier (6.8b): a bigger SYSTEMS OVERLOAD hitbox.
        const float impactThreshold = (playerStats.fx & fx::RIFT_SIPHON) ? wcfg("rift_amp_overload_reach", 75.f) : 40.f;

        // ---- MODE 1: AIR BURST ----
        if (nearestIdx == (size_t)-1 || nearestDist > impactThreshold) {
            m_em->sfx("player.rift.burst", boltPos);
            const float power = playerStats.kit.valid ? playerStats.kit.riftPower : 1.f;
            const float burstRadius = (*m_lua)["rift_burst_radius"].get_or(120.f) * std::sqrt(power)
                * playerStats.gear.riftRadiusMul;
            const float burstDamage = (*m_lua)["rift_burst_damage"].get_or(20.f) * power * playerStats.gear.riftDmgMul
                * playerStats.heavyScale;
            const float burstKnock = wcfg("rift_burst_knockback", 420.f);

            m_em->addDebugAoE(boltPos, impactThreshold, sf::Color(0, 255, 200, 255), 0.5f);
            m_em->addDebugAoE(boltPos, burstRadius, sf::Color(180, 60, 255, 180), 0.5f);

            m_em->addTrauma(wcfg("rift_detonate_trauma", 0.32f));
            m_em->requestHitstop(wcfg("rift_detonate_freeze", 0.03f),
                wcfg("rift_detonate_slomo", 0.10f), 0.45f);
            m_em->spawnScreenFlash(sf::Color(190, 120, 255), 0.18f,
                wcfg("rift_detonate_flash_alpha", 55.f));
            m_em->spawnShockRing(boltPos, 20.f, burstRadius * 1.15f, 0.42f,
                sf::Color(170, 70, 255), 8.f, 255.f);
            m_em->spawnShockRing(boltPos, 8.f, burstRadius * 0.5f, 0.22f,
                sf::Color::White, 4.f, 255.f);

            for (int n = 0; n < 36; ++n) {
                float a = n * 10.f * 3.14159f / 180.f;
                sf::Vector2f d(std::cos(a), std::sin(a));
                m_em->particles.push_back({
                    boltPos + d * burstRadius * 0.3f,
                    d * 250.f,
                    sf::Color(120, 60, 255, 200),
                    0.25f, 0.25f,
                    4.f
                    });
            }
            m_em->spawnExplosion(boltPos, sf::Color(160, 80, 255), 28, 3.5f);

            for (size_t j = 0; j < m_em->physics.size(); ++j) {
                if (j == boltIdx) continue;
                BodyUserData* ud2 = bodyUD(m_em->physics[j].bodyId);
                if (!ud2) continue;

                sf::Vector2f diff = boltPos - m_em->transforms[j].position;
                float dist = std::sqrt(diff.x * diff.x + diff.y * diff.y);
                if (dist > burstRadius) continue;

                const float falloff = 1.f - (dist / burstRadius);

                if (dist > 0.01f) {
                    sf::Vector2f away = -diff / dist;
                    float k = burstKnock * falloff * (j == playerIdx ? 0.55f : 1.f);
                    b2Body_ApplyLinearImpulseToCenter(m_em->physics[j].bodyId,
                        { away.x * k / SCALE, away.y * k / SCALE }, true);
                }
                if (j == playerIdx) continue;

                if (ud2->type == BodyType::Bullet) {
                    m_em->bullets[j].markedForDestroy = true;
                }
                else if (ud2->type == BodyType::Asteroid) {
                    int reward = m_em->scoreRewards[j];
                    if (reward < 50) m_em->healths[j].currentHp = -1.f;
                    else             m_em->healths[j].currentHp -= burstDamage * (0.5f + falloff) * playerStats.fxDmgMul;
                }
                else {
                    m_em->healths[j].currentHp -= burstDamage * (0.5f + falloff) * playerStats.fxDmgMul;
                    if (ud2->type == BodyType::Enemy) {
                        m_em->fxDealt += burstDamage * (0.5f + falloff) * playerStats.fxDmgMul;
                        (void)siphon;   // Rift Siphon's refund went with 6.8b (it's the Rift Amplifier now)
                    }

                    // Enemies notice being caught in an explosion. Without
                    // this, AoE damage silently bypassed the damage sense and
                    // a rift burst never alerted anyone.
                    if (ud2->type == BodyType::Enemy) {
                        m_em->enemies[j].hitFlashTimer = 0.22f;
                        m_em->enemies[j].timesHit += 2;   // an AoE is unambiguous
                        m_em->enemies[j].provoke();
                    }
                }
            }
        }

        // ---- MODE 2: KINETIC HIJACK ----
        else if (nearestType == BodyType::Asteroid) {
            m_em->sfx("player.rift.hijack", boltPos);
            const float homingSpeed = (*m_lua)["homing_missile_speed"].get_or(800.f);

            size_t enemyIdx = (size_t)-1;
            float bestDist = FLT_MAX;
            for (size_t j = 0; j < m_em->physics.size(); ++j) {
                BodyUserData* ud2 = bodyUD(m_em->physics[j].bodyId);
                if (!ud2 || ud2->type != BodyType::Enemy) continue;
                // A dormant hull has no signature: the hijacked rock must not
                // swerve toward a "wreck" and give the ambush away.
                if (m_em->enemies[j].dormant) continue;
                sf::Vector2f d = boltPos - m_em->transforms[j].position;
                float dist = d.x * d.x + d.y * d.y;
                if (dist < bestDist) { bestDist = dist; enemyIdx = j; }
            }

            m_em->addTrauma(wcfg("rift_hijack_trauma", 0.28f));
            m_em->spawnShockRing(boltPos, 15.f, 170.f, 0.35f,
                playerStats.livery.paint.homing, 5.f, 240.f);
            m_em->healths[nearestIdx].isKineticWeapon = true;

            if (enemyIdx != (size_t)-1) {
                sf::Vector2f toEnemy = m_em->transforms[enemyIdx].position - boltPos;
                float len = std::sqrt(toEnemy.x * toEnemy.x + toEnemy.y * toEnemy.y);
                if (len > 0.01f) toEnemy /= len;

                b2Body_SetLinearVelocity(m_em->physics[nearestIdx].bodyId,
                    { toEnemy.x * homingSpeed / SCALE, toEnemy.y * homingSpeed / SCALE });
                m_em->healths[nearestIdx].isHoming = true;
                m_em->healths[nearestIdx].homingTargetEntityId =
                    m_em->transforms[enemyIdx].entityId;

                m_em->healths[nearestIdx].isKineticWeapon = true;

                for (int n = 0; n < 24; ++n) {
                    float a = n * 15.f * 3.14159f / 180.f;
                    sf::Vector2f d(std::cos(a), std::sin(a));
                    m_em->spawnImpact(boltPos + d * 30.f,
                        sf::Color(playerStats.livery.paint.homing.r, playerStats.livery.paint.homing.g,
                            playerStats.livery.paint.homing.b, 200), d * 400.f);
                }
            }
        }

        // ---- MODE 3: SYSTEMS OVERLOAD ----
        else if (nearestType == BodyType::Enemy) {
            m_em->sfx("player.rift.overload", boltPos);
            const float riftDamage = (*m_lua)["rift_damage"].get_or(45.f)
                * wcfg("rift_overload_multiplier", 4.f)
                * (playerStats.kit.valid ? playerStats.kit.riftPower : 1.f) * playerStats.gear.riftDmgMul
                * playerStats.heavyScale;
            m_em->healths[nearestIdx].currentHp -= riftDamage * playerStats.fxDmgMul;
            m_em->fxDealt += riftDamage * playerStats.fxDmgMul;
            m_em->healths[nearestIdx].stunTimer = wcfg("rift_overload_stun", 2.5f);
            m_em->enemies[nearestIdx].hitFlashTimer = 0.25f;
            m_em->enemies[nearestIdx].timesHit += 2;
            m_em->enemies[nearestIdx].provoke();

            sf::Vector2f away = m_em->transforms[nearestIdx].position - boltPos;
            float al = std::sqrt(away.x * away.x + away.y * away.y);
            if (al > 0.01f) {
                away /= al;
                float k = wcfg("rift_overload_knockback", 900.f);
                b2Body_ApplyLinearImpulseToCenter(m_em->physics[nearestIdx].bodyId,
                    { away.x * k / SCALE, away.y * k / SCALE }, true);
                b2Body_SetAngularVelocity(m_em->physics[nearestIdx].bodyId,
                    ((rand() % 2) ? 1.f : -1.f) * 12.f);
            }

            const sf::Vector2f tp = m_em->transforms[nearestIdx].position;
            m_em->addTrauma(wcfg("rift_overload_trauma", 0.45f));
            m_em->requestHitstop(wcfg("rift_overload_freeze", 0.05f),
                wcfg("rift_overload_slomo", 0.18f), 0.35f);
            m_em->spawnScreenFlash(sf::Color(225, 190, 255), 0.24f,
                wcfg("rift_overload_flash_alpha", 80.f));
            m_em->spawnShockRing(tp, 20.f, 340.f, 0.50f,
                sf::Color(180, 80, 255), 9.f, 255.f);
            m_em->spawnShockRing(tp, 8.f, 150.f, 0.24f, sf::Color::White, 5.f, 255.f);

            m_em->spawnExplosion(tp, sf::Color(160, 60, 255), 48, 5.f);
            m_em->spawnExplosion(tp, sf::Color::White, 24, 3.f);

            for (int n = 0; n < 24; ++n) {
                float a = (rand() % 360) * 3.14159f / 180.f;
                sf::Vector2f d(std::cos(a), std::sin(a));
                m_em->spawnImpact(tp + d * 40.f, sf::Color(200, 100, 255), d * 300.f);
            }
        }

        m_em->bullets[boltIdx].markedForDestroy = true;
        playerStats.riftBoltInFlight = false;
        playerStats.riftBoltEntityId = 0;
        // The pause only exists so an LMB detonation does not also fire a bolt.
        // A dedicated mount detonates on RMB and should not stall the plasma.
        if (!playerStats.kit.valid || playerStats.kit.riftShared) playerStats.shootTimer = 0.5f;
    }

    // ========================================================================
    // HEAT
    //
    // Cooling has a GRACE DELAY. Without it, tapping at exactly the fire rate
    // cools as fast as it heats and the overheat can never trigger � the delay
    // is what makes sustained fire different from paced fire.
    //
    // Recovery unlocks at a THRESHOLD, not zero. Waiting out a full cooldown
    // from 100 is dead air.
    // ========================================================================
    void updateHeat(float dt, PlayerComponent& ps, const TransformComponent& tf) {
        // Class thermal profile: light runs hot and sheds it fast, heavy soaks
        // it and sheds it slowly. Medium is 1.0 across the board.
        const ship::ClassFeel feel = ship::classFeelFor(*m_lua, ps.kit);
        ps.maxWeaponHeat = wcfg("max_weapon_heat", 100.f) * feel.heatCapacity * ps.gear.heatCapMul;

        const float coolDelay = wcfg("heat_cool_delay", 0.40f);
        const float coolRate = wcfg("heat_cool_rate", 34.f) * feel.heatCool * ps.gear.coolingMul;
        const float ventRate = wcfg("heat_vent_rate", 50.f) * feel.heatVent * ps.gear.coolingMul;
        const float unlockAt = wcfg("heat_unlock_threshold", 30.f) * feel.heatCapacity * ps.gear.heatCapMul;
        (void)coolDelay;

        if (ps.heatCoolDelay > 0.f) ps.heatCoolDelay -= dt;

        if (ps.weaponOverheated) {
            // ---- QTE OPEN -> the gauge stops dead at the overheat line ----
            // This system owns the freeze because it owns cooling. Venting
            // through the minigame would tell the player they can simply wait
            // it out, which is the exact behaviour the QTE replaces. The bar
            // pinned at maximum is what turns a passive lockout into a prompt.
            if (ps.qteActive) {
                ps.weaponHeat = ps.maxWeaponHeat;

                // Keep the strain venting, so a frozen bar still looks like a
                // machine under load rather than a paused game.
                if ((rand() % 100) < 70) {
                    const float rotRad = (tf.rotation - 90.f) * 3.14159f / 180.f;
                    const sf::Vector2f fwd(std::cos(rotRad), std::sin(rotRad));
                    const sf::Vector2f side(-fwd.y, fwd.x);
                    const float s = ((rand() % 2) ? 1.f : -1.f);
                    m_em->particles.push_back({
                        tf.position + fwd * 18.f + side * (s * 12.f),
                        side * (s * (110.f + rand() % 90)) + fwd * float(rand() % 50),
                        sf::Color(255, 190, 150, 205),
                        0.26f, 0.42f, 3.f + rand() % 3 });
                }
                return;
            }

            // ---- Normal venting (when QTE is not active) ----
            ps.weaponHeat = std::max(0.f, ps.weaponHeat - ventRate * dt);

            if ((rand() % 100) < 60) {
                const float rotRad = (tf.rotation - 90.f) * 3.14159f / 180.f;
                const sf::Vector2f fwd(std::cos(rotRad), std::sin(rotRad));
                const sf::Vector2f side(-fwd.y, fwd.x);
                const float s = ((rand() % 2) ? 1.f : -1.f);
                const sf::Vector2f from = tf.position + fwd * 18.f + side * (s * 12.f);
                m_em->particles.push_back({
                    from,
                    side * (s * (90.f + rand() % 70)) + fwd * static_cast<float>(rand() % 40),
                    sf::Color(255, 200, 160, 190),
                    0.30f + (rand() % 20) / 100.f,
                    0.5f,
                    3.f + rand() % 3
                    });
            }

            if (ps.weaponHeat <= unlockAt) {
                ps.weaponOverheated = false;
                ps.heatCoolDelay = 0.f;
                m_em->spawnShockRing(tf.position, 12.f, 70.f, 0.25f,
                    sf::Color(120, 220, 255), 3.f, 200.f);
            }
            return;
        }

        if (ps.heatCoolDelay <= 0.f && ps.weaponHeat > 0.f) {
            const float t = ps.weaponHeat / std::max(1.f, ps.maxWeaponHeat);
            ps.weaponHeat = std::max(0.f, ps.weaponHeat - coolRate * (0.6f + t * 0.8f) * dt);
        }

        // Ambient shimmer once genuinely hot � the telegraph.
        const float heatT = ps.weaponHeat / std::max(1.f, ps.maxWeaponHeat);
        if (heatT > 0.55f && (rand() % 100) < static_cast<int>(heatT * 45.f)) {
            const float rotRad = (tf.rotation - 90.f) * 3.14159f / 180.f;
            const sf::Vector2f fwd(std::cos(rotRad), std::sin(rotRad));
            const sf::Vector2f nose = tf.position + fwd * 28.f;
            const float a = (rand() % 360) * 3.14159f / 180.f;
            m_em->particles.push_back({
                nose + sf::Vector2f(std::cos(a), std::sin(a)) * 6.f,
                sf::Vector2f(std::cos(a), std::sin(a)) * (25.f + rand() % 35),
                heatColor(heatT, 200),
                0.22f, 0.3f,
                2.f + heatT * 2.f
                });
        }
    }

    /**
     * @brief Every heat source in the game goes through here.
     *
     * ONE funnel, deliberately. Plasma (line ~227) and Rift (line ~151) both
     * call this, so a single guard covers every weapon, present and future.
     * Any new weapon that adds heat by touching ps.weaponHeat directly will
     * silently ignore overdrive -- which is precisely how you get "it works
     * for plasma but not the Rift". Do not write to weaponHeat anywhere except
     * this function and the cooling code.
     */
    void addHeat(PlayerComponent& ps, float amount, sf::Vector2f pos) {
        // OVERDRIVE: earned by an amber vent. NOTHING generates heat.
        //
        // Early return rather than scaling the amount down, so the promise
        // stays literal: "no weapon generates heat" should mean the gauge does
        // not move, not that it moves slower.
        if (ps.overdriveTimer > 0.f) {
            ps.weaponHeat = 0.f;
            ps.heatCoolDelay = 0.f;
            return;
        }

        ps.weaponHeat = std::min(ps.maxWeaponHeat, ps.weaponHeat + amount * ps.fxHeatMul * ps.gear.heatCutMul);   // Gland; heat cut (6.8)
        ps.heatCoolDelay = wcfg("heat_cool_delay", 0.40f);

        if (ps.weaponHeat >= ps.maxWeaponHeat && !ps.weaponOverheated) {
            ps.weaponOverheated = true;
            ps.riftCharging = false;
            m_em->addTrauma(wcfg("overheat_trauma", 0.45f));
            m_em->spawnScreenFlash(sf::Color(255, 140, 60), 0.25f, 85.f);
            m_em->spawnShockRing(pos, 14.f, 120.f, 0.35f,
                sf::Color(255, 130, 40), 5.f, 240.f);
        }
    }

    /// Barrel colour ramp: cyan (cold) -> orange -> white-hot.
    static sf::Color heatColor(float t, uint8_t alpha) {
        t = std::clamp(t, 0.f, 1.f);
        float r, g, b;
        if (t < 0.5f) {
            const float u = t / 0.5f;
            r = 255.f * u;
            g = 220.f + (150.f - 220.f) * u;
            b = 200.f + (40.f - 200.f) * u;
        }
        else {
            const float u = (t - 0.5f) / 0.5f;
            r = 255.f;
            g = 150.f + (255.f - 150.f) * u;
            b = 40.f + (235.f - 40.f) * u;
        }
        return sf::Color(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
            static_cast<uint8_t>(b), alpha);
    }

    void spawnDenyPuff(const TransformComponent& tf) {
        const float rotRad = (tf.rotation - 90.f) * 3.14159f / 180.f;
        const sf::Vector2f fwd(std::cos(rotRad), std::sin(rotRad));
        const sf::Vector2f nose = tf.position + fwd * 40.f;
        for (int n = 0; n < 6; ++n) {
            const float a = (rand() % 360) * 3.14159f / 180.f;
            m_em->particles.push_back({
                nose,
                sf::Vector2f(std::cos(a), std::sin(a)) * (40.f + rand() % 40),
                sf::Color(150, 150, 160, 160),
                0.18f, 0.18f,
                2.f + rand() % 2
                });
        }
    }

    // ========================================================================
    // REFIT HELPERS
    // ========================================================================

    /// Ship-local pixels -> world pixels. Local forward is (0,-1); rotation is
    /// clockwise-positive degrees, matching tf.rotation everywhere else.
    /// 6.8: barrels converge on the cursor's distance (refit.gun_convergence_min
    /// .. _max), not a fixed range, so every barrel hits where you point.
    float convergence(const PlayerComponent& ps, const TransformComponent& tf) const {
        if (!ps.aimValid) return rcfg("gun_convergence", 520.f);
        if (ps.aimEdge) return rcfg("gun_convergence_max", 1200.f);   // aiming past the screen
        const sf::Vector2f d = ps.aimWorld - tf.position;
        return std::clamp(std::sqrt(d.x * d.x + d.y * d.y),
            rcfg("gun_convergence_min", 250.f), rcfg("gun_convergence_max", 1200.f));
    }

    /// 6.8: speed a round adds from the ship: the forward part of the ship's
    /// velocity along `dir`, never negative (flying away never slows a shot,
    /// strafing never bends one). weapon.inherit_velocity scales it.
    float inheritSpeed(size_t pi, sf::Vector2f dir) const {
        if (pi == (size_t)-1 || pi >= m_em->physics.size() || !b2Body_IsValid(m_em->physics[pi].bodyId)) return 0.f;
        const b2Vec2 v = b2Body_GetLinearVelocity(m_em->physics[pi].bodyId);
        const float along = (v.x * dir.x + v.y * dir.y) * SCALE;
        return std::max(0.f, along) * wcfg("inherit_velocity", 1.f);
    }

    static sf::Vector2f localToWorld(const TransformComponent& tf, sf::Vector2f local) {
        const float r = tf.rotation * 3.14159f / 180.f;
        const float c = std::cos(r), s = std::sin(r);
        return { tf.position.x + local.x * c - local.y * s,
                 tf.position.y + local.x * s + local.y * c };
    }

    /// The spinal MUZZLE (model spike tip, or just ahead of the mount), pushed
    /// `ahead` pixels further along local forward.
    static sf::Vector2f spinalMuzzleLocal(const ship::KitProfile& kit, float ahead) {
        const sf::Vector2f m = kit.gunMuzzlePx[std::clamp(kit.spinalSlot, 0, ship::MAX_GUN_MOUNTS - 1)];
        return { m.x, m.y - ahead };
    }

    /**
     * @brief Recoil from an off-centre barrel turns the ship.
     *
     * Angular impulse = lever arm x linear impulse. Added to the drift
     * velocity InputSystem integrates, so aim assist fights it the same way
     * it fights off-axis thrust. Alternating wing guns mostly cancel; a lone
     * wing-mounted Rift does not.
     */
    void addRecoilYaw(PlayerComponent& ps, float localXFromCoM, float impulse) {
        const float inertia = std::max(0.01f, ps.kit.inertiaKgM2);
        const float armM = localXFromCoM / SCALE;
        ps.yawDriftVel += (armM * impulse / inertia) * 57.29578f * rcfg("recoil_yaw_scale", 0.35f);
    }

    /// Lua `refit` table, cached per config epoch (see LuaConfig.hpp).
    luacfg::Table m_cfgRefit{ "refit" };
    float rcfg(const char* key, float def) const {
        return m_cfgRefit.get(m_lua, key, def);
    }

    /// Cool end of the muzzle flash is the ship's plasma colour; heat still
    /// pushes it to orange and then white, because heat must stay readable.
    static sf::Color heatMix(sf::Color cool, float t, std::uint8_t alpha) {
        t = std::clamp(t, 0.f, 1.f);
        const sf::Color hot(255, 140, 40), white(255, 245, 225);
        const sf::Color a = (t < 0.6f) ? cool : hot;
        const sf::Color b = (t < 0.6f) ? hot : white;
        const float k = (t < 0.6f) ? (t / 0.6f) : ((t - 0.6f) / 0.4f);
        return sf::Color(
            static_cast<std::uint8_t>(a.r + (b.r - a.r) * k),
            static_cast<std::uint8_t>(a.g + (b.g - a.g) * k),
            static_cast<std::uint8_t>(a.b + (b.b - a.b) * k), alpha);
    }

    /// Lua `weapon` table, cached per config epoch (see LuaConfig.hpp).
    luacfg::Table m_cfgWeapon{ "weapon" };
    float wcfg(const char* key, float def) const {
        return m_cfgWeapon.get(m_lua, key, def);
    }

    EntityManager* m_em = nullptr;
    EntityFactory* m_ef = nullptr;
    b2WorldId m_worldId;
    uint32_t m_playerEntityId = 0;
    sol::state* m_lua = nullptr;

    float m_denyCooldown = 0.f;
    int   m_echoCount = 0;            ///< Echo Cogitator: bolts since the last echo
    bool  m_riftKeyWasDown = false;   ///< Edge detection: RMB detonates on a fresh press
    bool  m_riftRearmLock = false;    ///< Set by an RMB detonation; cleared on release
};