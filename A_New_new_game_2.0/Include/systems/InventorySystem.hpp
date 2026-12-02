/**
 * @file InventorySystem.hpp
 * @brief The inventory: the equip screen (I), the belt (1-8), the Primary swap (Q).
 *
 * ============================================================================
 * THREE JOBS
 * ============================================================================
 *   IN FLIGHT  (update, every logic pass)
 *     1-8      use the consumable in that belt slot. The repair kit starts in
 *              slot 1; a kit is spent only if RepairSystem accepts it.
 *     Q/wheel  swap the Primary loadout A <-> B. LMB holds fire for
 *              inventory.swap_delay seconds, so a swap is a decision.
 *     load     writes PlayerComponent::loadBand from the fitted load against
 *              the hull class's capacity. InputSystem applies it.
 *
 *   THE SCREEN (InventoryScreen.hpp; GameState::Inventory, the run paused)
 *     A window over the frozen game: drag and drop, the RMB action menu
 *     (equip, use, divide stack, info, drop), the Info window and the stat
 *     comparison. This class owns it and gives it USE (useAt below).
 *
 *   HUD        (drawHud) the belt beside the hull and energy bars, the Primary
 *              loadout line, the load warning, refusals.
 *
 * GEAR (6.4) every pass the fitted gear's totals become PlayerComponent::gear
 *            (InputSystem, WeaponSystem, VentQTE, DamageSystem, ScrapSystem
 *            and EntityManager::damagePlayer read it), max hull and energy are
 *            rebuilt from the frame's base, and the deflector shield ticks.
 *
 * @author Oleg Ivakhiv
 * @version 1.1 (Stage 6.1: the screen moved to InventoryScreen.hpp)
 */

#pragma once

#include "ISystem.hpp"
#include "core/EntityManager.hpp"
#include "core/EnemyArchetypes.hpp"
#include "systems/RepairSystem.hpp"
#include "systems/InventoryScreen.hpp"
#include "utils/Inventory.hpp"
#include "utils/InputRegistry.hpp"
#include "utils/TerminalUI.hpp"
#include "utils/TermDraw.hpp"
#include "utils/ClassTuning.hpp"
#include "utils/LevelGen.hpp"
#include "utils/ZoneArchetypes.hpp"
#include <SFML/Graphics.hpp>
#include <sol/sol.hpp>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

class InventorySystem : public ISystem {
public:
    // ========================================================================
    // SETUP
    // ========================================================================

    void init(const SystemContext& ctx) override {
        m_em = ctx.em;
        m_lua = ctx.lua;
        m_window = ctx.window;
        m_playerEntityId = ctx.playerEntityId;
        m_level = ctx.level;
        m_zone = ctx.zone;
        m_screen.init(ctx);
        m_screen.setUse([this](const inv::Loc& l, std::string& why) { return useAt(l, why); });
        // A held 1-8 / Q through a restart must not fire.
        m_beltWas.fill(true);
        m_swapWas = true;
        m_wheel = 0.f;
        m_hudMsgT = 0.f;
    }

    void setFont(sf::Font* f) { m_font = f; m_screen.setFont(f); }
    void setRefs(inv::Inventory* inv, inv::RunLog* log, const ship::ShipDesign* d, const ship::Livery* lv,
        const std::string* name, RepairSystem* repair) {
        m_inv = inv; m_log = log; m_design = d; m_livery = lv; m_shipName = name; m_repair = repair;
        m_screen.setRefs(inv, log, d, lv, name);
    }
    /// Where a dropped item goes (6.2: a pickup in the world).
    void setDrop(InventoryScreen::DropFn f) { m_screen.setDrop(std::move(f)); }
    void setDev(const DevState* d) { m_screen.setDev(d); }
    void showArmory() { m_screen.showArmory(); }

    // ========================================================================
    // THE SCREEN (InventoryScreen.hpp)
    // ========================================================================

    void open() { m_screen.open(inCombat()); }
    /// True once the screen has finished closing.
    bool updateScreen(float realDt, float runTime, int sectorIndex) {
        return m_screen.update(realDt, runTime, sectorIndex, openKey());
    }

    /// ARMORY > TARGET DUMMIES was pressed (SystemManager toggles them).
    bool takeDummyRequest() { return m_screen.takeDummyRequest(); }
    float m_lastHullBase = -1.f;   ///< 6.8b: tells corruption growth from a gear change

    /// Mouse wheel in flight (game.cpp forwards it): a loadout swap.
    void onWheel(float delta) { m_wheel += delta; }

    // ========================================================================
    // IN FLIGHT
    // ========================================================================

    void update(float dt) override {
        if (!m_em || !m_lua || !m_inv || !m_inv->cat) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        auto& ps = m_em->players[pi];
        auto& hp = m_em->healths[pi];

        // ---- Fitted gear -> the ship (6.4) ----
        applyGear(ps, hp, dt);

        // ---- Named Rigs and faction gear (6.7): which effects are on ----
        ps.fx = fxBits();
        m_inv->setCargoExtra(static_cast<int>(m_inv->totals()[inv::S_CARGO]));

        // ---- The weapons flying (6.5: ArmsSystem fires the non-stock ones) ----
        writeWeapon(m_inv->primarySlot(), ps.primaryDef, ps.primaryStock, ps.primaryScale, ps.primaryScale2);
        writeWeapon(inv::FIT_HEAVY, ps.heavyDef, ps.heavyStock, ps.heavyScale, ps.heavyScale2);

        // ---- Load band (Load Frame rigs raise the capacity) ----
        const float cap = capacity(ps) * (1.f + m_inv->totals()[inv::S_LOAD_CAP] / 100.f);
        ps.loadBand = static_cast<std::uint8_t>(inv::Inventory::bandFor(*m_lua, m_inv->load(), cap));

        // ---- Primary swap: Q or the wheel ----
        ps.primaryLoadout = static_cast<std::uint8_t>(m_inv->activePrimary);
        if (ps.swapTimer > 0.f) ps.swapTimer = std::max(0.f, ps.swapTimer - dt);
        const std::string swapKey = keyName("swap", "Q");
        const bool swapDown = InputRegistry::isPressed(swapKey);
        bool wantSwap = swapDown && !m_swapWas;
        m_swapWas = swapDown;
        if (std::fabs(m_wheel) >= 1.f) { wantSwap = true; m_wheel = 0.f; }
        if (wantSwap && ps.swapTimer <= 0.f) {
            m_inv->activePrimary ^= 1;
            ps.primaryLoadout = static_cast<std::uint8_t>(m_inv->activePrimary);
            ps.swapTimer = std::max(0.f, (*m_lua)["inventory"]["swap_delay"].get_or(0.45f));
            m_swapShown = ps.swapTimer;
            m_em->sfxUi("term.refit.mount", 0.7f);
        }

        // ---- Belt: 1..8 ----
        for (int b = 0; b < static_cast<int>(m_inv->belt.size()) && b < 8; ++b) {
            const bool down = InputRegistry::isPressed(std::to_string(b + 1));
            if (down && !m_beltWas[b]) {
                std::string why;
                if (!useAt({ inv::Loc::Belt, b }, why)) refuse(why);
            }
            m_beltWas[b] = down;
        }

        // ---- Consumables running ----
        if (ps.regenBoostTimer > 0.f) {
            ps.regenBoostTimer -= dt;
            if (ps.regenBoostTimer <= 0.f) { ps.regenBoostTimer = 0.f; ps.regenBoost = 1.f; }
        }
        if (ps.droneHealLeft > 0.f) {
            const float give = std::min(ps.droneHealLeft, ps.droneHealRate * dt);
            hp.currentHp = std::min(hp.maxHp, hp.currentHp + give);
            ps.droneHealLeft -= give;
            if (hp.currentHp >= hp.maxHp - 0.01f) ps.droneHealLeft = 0.f;
            m_droneT += dt;
        }
        if (m_hudMsgT > 0.f) m_hudMsgT -= dt;
        if (m_swapShown > 0.f) m_swapShown = std::max(0.f, m_swapShown - dt);
    }

    /// The fx:: bits of what's fitted (GearFxSystem and the hooks read them).
    std::uint32_t fxBits() const {
        std::uint32_t b = 0;
        for (int f = 0; f < inv::FIT_COUNT; ++f) {
            const inv::Item& it = m_inv->fit[f];
            const inv::ItemDef* d = m_inv->def(it);
            if (!d) continue;
            const std::string& k = d->key;
            if (k == "hunters_tally") b |= fx::TALLY;
            else if (k == "echo_cogitator") b |= fx::ECHO;
            else if (k == "vent_choir") b |= fx::VENT_CHOIR;
            else if (k == "static_hoard") b |= fx::STATIC_HOARD;
            else if (k == "rift_siphon") b |= fx::RIFT_SIPHON;
            else if (k == "afterimage_coil") b |= fx::AFTERIMAGE;
            else if (k == "drift_gyro") b |= fx::DRIFT_GYRO;
            else if (k == "grave_magnet") b |= fx::GRAVE_MAGNET;
            else if (k == "last_breath_relay") b |= fx::LAST_BREATH;
            else if (k == "hollow_heart") b |= fx::HOLLOW_HEART;
            else if (k == "trophy_rig") b |= fx::TROPHY;
            else if (k == "bloodseeker_gland") b |= fx::GLAND;
            else if (k == "bloodrage_inhibitor") b |= fx::BLOODRAGE;
            else if (k == "grudge_engine") b |= fx::GRUDGE;
            else if (k == "ganked_ram_drive") b |= fx::RAM_DRIVE;
            else if (k == "blood_dive_drive") b |= fx::BLOOD_DIVE;
            else if (k == "whisper_lattice") b |= fx::WHISPER | fx::CORRUPTS;
            else if (k == "kennel_rig") b |= fx::KENNEL;
            else if (k == "void_needler") b |= fx::CORRUPTS;
            else if (k == "pre_collapse_fusion_core") b |= fx::FUSION_CHOKE;
        }
        return b;
    }

    /// One weapon slot -> its def id, stock or not, and its rarity scales:
    /// main (damage) and secondary (fire rate, speed, range, timings) (6.8).
    /// An empty slot's stock gun is Grey: 1, 1.
    void writeWeapon(int f, std::int16_t& def, bool& stock, float& scale, float& scale2) {
        const int e = m_inv->effectiveDef(f);
        const inv::ItemDef* d = m_inv->cat->get(e);
        def = static_cast<std::int16_t>(e);
        stock = !d || d->stock;
        const inv::Item& it = m_inv->fit[f];
        const inv::TierK k = (d && !it.empty()) ? m_inv->cat->tierK(it.tier, d) : inv::TierK{};
        scale = k.main;
        scale2 = k.sec;
    }

    /// Apply the gear right now (SystemManager: a new sector's fresh ship,
    /// before the carried hull is put back).
    void applyGearNow() {
        if (!m_em || !m_lua || !m_inv || !m_inv->cat) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        applyGear(m_em->players[pi], m_em->healths[pi], 0.f);
    }

    /// Fitted gear -> PlayerComponent::gear, max hull / energy, the shield.
    void applyGear(PlayerComponent& ps, HealthComponent& hp, float dt) {
        // The frame's own numbers, before gear.
        if (ps.baseMaxHp <= 0.f) ps.baseMaxHp = hp.maxHp;
        if (ps.baseMaxEnergy <= 0.f) ps.baseMaxEnergy = ps.maxEnergyDrive;

        const inv::Totals t = m_inv->totals();
        const auto P = [&](int s) { return std::max(0.1f, 1.f + t[s] / 100.f); };
        const auto C = [&](int s) { return std::clamp(1.f - t[s] / 100.f, 0.05f, 2.f); };   // a cut
        GearMods g;
        g.hullMul = P(inv::S_HULL);
        g.resist = std::max(0.f, t[inv::S_RESIST]) / 100.f;
        g.energyFlat = t[inv::S_ENERGY];
        g.energyMul = P(inv::S_ENERGY_PCT);
        g.regenMul = P(inv::S_REGEN);
        g.thrustMul = P(inv::S_THRUST);
        g.turboPowerMul = P(inv::S_TURBO_POWER);
        g.turboDrainMul = C(inv::S_TURBO_DRAIN_CUT);
        g.turnMul = P(inv::S_TURN);
        g.dashCostMul = C(inv::S_DASH_COST_CUT);
        g.dashDistMul = P(inv::S_DASH_DIST);
        g.iframesMul = P(inv::S_IFRAMES);
        g.shotEnergyMul = C(inv::S_WEAPON_ENERGY_CUT);
        g.plasmaDmgMul = P(inv::S_PLASMA_DMG);
        g.fireRateMul = P(inv::S_FIRE_RATE);
        g.projSpeedMul = P(inv::S_PROJ_SPEED);
        g.riftDmgMul = P(inv::S_RIFT_DMG);
        g.riftChargeMul = C(inv::S_RIFT_CHARGE_CUT);
        g.riftRadiusMul = P(inv::S_RIFT_RADIUS);
        g.heatCapMul = P(inv::S_HEAT_CAP);
        g.coolingMul = P(inv::S_COOLING);
        g.ventWindowMul = P(inv::S_VENT_WINDOW);
        g.overdriveAdd = t[inv::S_OVERDRIVE];
        g.poiseMul = P(inv::S_POISE);
        g.staggerMul = C(inv::S_STAGGER_CUT);
        g.parryWindowMul = P(inv::S_PARRY_WINDOW);
        g.parryReflectMul = P(inv::S_PARRY_REFLECT);
        g.kineticMul = P(inv::S_KINETIC);
        g.meleeMul = std::max(0.1f, 1.f + (t[inv::S_MELEE] + t[inv::S_RAM_BASH]) / 100.f);
        g.magnetMul = P(inv::S_MAGNET) * ((ps.fx & fx::GRAVE_MAGNET) ? 1.5f : 1.f);   // 6.8b: Grave Magnet is a better magnet
        g.thorns = std::clamp(t[inv::S_THORNS] / 100.f, 0.f, 1.f);
        g.scrapGainMul = P(inv::S_SCRAP_GAIN);
        g.rangeMul = P(inv::S_RANGE);
        g.heatCutMul = C(inv::S_HEAT_CUT);
        g.cooldownMul = C(inv::S_COOLDOWN_CUT);

        // ---- Deflector: its own rolls are the shield, Ward Tuners scale it ----
        const inv::Item& dItem = m_inv->fit[inv::FIT_DEFLECTOR];
        const inv::ItemDef* dDef = m_inv->def(dItem);
        int shieldOwner = -1;
        if (dDef) {
            float cap = 0.f, regen = 0.f, delay = -1.f, brk = -1.f;
            for (int i = 0; i < dItem.nRolls; ++i) {
                const inv::Roll& r = dItem.rolls[i];
                if (r.stat == inv::S_SHIELD_CAP) cap = r.value;
                else if (r.stat == inv::S_SHIELD_REGEN) regen = r.value;
                else if (r.stat == inv::S_SHIELD_DELAY) delay = r.value;
                else if (r.stat == inv::S_SHIELD_BREAK) brk = r.value;
            }
            if (cap > 0.f) {
                g.shieldKind = dDef->key == "scrap_bulwark" ? 2 : 1;
                g.shieldCap = cap * P(inv::S_SHIELD_CAP_PCT);
                g.shieldRegen = g.shieldKind == 1 ? regen * P(inv::S_SHIELD_REGEN_PCT) : 0.f;
                g.shieldDelay = (delay >= 0.f ? delay : 3.f) * C(inv::S_SHIELD_DELAY_CUT);
                g.shieldBreak = (brk >= 0.f ? brk : 6.f) * C(inv::S_SHIELD_BREAK_CUT);
                shieldOwner = dItem.def;
            }
        }
        sol::optional<sol::table> ic = (*m_lua)["inventory"];
        g.shieldOverflow = std::clamp(ic ? (*ic)["shield_overflow"].get_or(0.5f) : 0.5f, 0.f, 1.f);
        g.bulwarkPerCube = ic ? (*ic)["bulwark_per_cube"].get_or(2.f) : 2.f;
        ps.gear = g;

        // ---- Max hull / energy: the fill keeps its fraction, so taking a
        // plating off and back on can't heal anything ----
        // 6.8b Void corruption eats max hull (floor 40 %: corruption <= 0.6).
        const float hullBase = ps.baseMaxHp * g.hullMul;
        const float maxHp = std::max(1.f, hullBase * (1.f - std::clamp(ps.corruption, 0.f, 0.6f)));
        const bool corrOnly = std::fabs(hullBase - m_lastHullBase) < 0.01f;
        m_lastHullBase = hullBase;
        if (corrOnly && maxHp < hp.maxHp - 0.01f) {
            // Corruption creeping in: the max shrinks under the fill, it only
            // bites once the hull is above the new max.
            hp.maxHp = maxHp;
            hp.currentHp = std::min(hp.currentHp, maxHp);
        }
        else if (std::fabs(maxHp - hp.maxHp) > 0.01f) {
            const float frac = hp.maxHp > 0.f ? std::clamp(hp.currentHp / hp.maxHp, 0.f, 1.f) : 1.f;
            hp.maxHp = maxHp;
            if (hp.currentHp > 0.f) hp.currentHp = std::max(1.f, frac * maxHp);
        }
        const float maxE = std::max(10.f, (ps.baseMaxEnergy + g.energyFlat) * g.energyMul);
        if (std::fabs(maxE - ps.maxEnergyDrive) > 0.01f) {
            const float frac = ps.maxEnergyDrive > 0.f ? std::clamp(ps.energyDrive / ps.maxEnergyDrive, 0.f, 1.f) : 1.f;
            ps.maxEnergyDrive = maxE;
            ps.energyDrive = frac * maxE;
        }

        // ---- The shield ----
        // Full at the start of a sector. A deflector fitted mid-sector starts
        // empty: a regen shield fills on its own, the Scrap Bulwark from scrap.
        if (!ps.gearInit) {
            ps.gearInit = true;
            ps.shieldDefKey = shieldOwner;
            ps.shield = g.shieldCap;
            ps.shieldDelayT = ps.shieldBreakT = 0.f;
        }
        else if (ps.shieldDefKey != shieldOwner) {
            ps.shieldDefKey = shieldOwner;
            ps.shield = 0.f;
            ps.shieldDelayT = ps.shieldBreakT = 0.f;
        }
        if (g.shieldKind == 0) ps.shield = 0.f;
        ps.shield = std::clamp(ps.shield, 0.f, g.shieldCap);
        if (ps.shieldDelayT > 0.f) ps.shieldDelayT = std::max(0.f, ps.shieldDelayT - dt);
        if (ps.shieldBreakT > 0.f) ps.shieldBreakT = std::max(0.f, ps.shieldBreakT - dt);
        if (g.shieldKind == 1 && ps.shieldDelayT <= 0.f && ps.shieldBreakT <= 0.f)
            ps.shield = std::min(g.shieldCap, ps.shield + g.shieldRegen * dt);
        if (ps.shieldHitFlash > 0.f) ps.shieldHitFlash = std::max(0.f, ps.shieldHitFlash - dt);
        if (ps.shieldBreakFlash > 0.f) ps.shieldBreakFlash = std::max(0.f, ps.shieldBreakFlash - dt);
    }

    /// Out of combat = CRUISE, or a dense field with nothing on you.
    bool inCombat() const {
        if (!m_em) return false;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return false;
        const auto& ps = m_em->players[pi];
        if (ps.cruise > 0.f) return false;
        if (ps.cruiseBlocked && ps.huntedBy == 0) return false;
        return ps.huntedBy > 0 || !ps.cruiseBlocked;
    }

    /// The inventory key, edge-detected by SystemManager while Playing.
    std::string openKey() const { return keyName("inventory", "I"); }

    // ========================================================================
    // HUD (window pixels, after HudSystem)
    // ========================================================================

    void drawHud(float realDt) {
        if (!m_window || !m_font || !m_inv || !m_inv->cat || !m_em) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        const auto& ps = m_em->players[pi];
        sf::RenderTarget& t = *m_window;
        m_time += realDt;

        const float x0 = 340.f, y0 = 22.f, S = 52.f, G = 6.f;
        inv::Icons& icons = inv::Icons::get();
        for (int b = 0; b < static_cast<int>(m_inv->belt.size()) && b < 8; ++b) {
            const float x = x0 + b * (S + G);
            const inv::Item& it = m_inv->belt[b];
            const inv::ItemDef* d = m_inv->def(it);
            const bool busy = d && ((d->key == "repair_kit" && ps.repairing && m_lastRepairSlot == b)
                || (d->key == "drone_worker" && ps.droneHealLeft > 0.f && m_lastDroneSlot == b)
                || (d->key == "fusion_cell" && ps.regenBoostTimer > 0.f && m_lastCellSlot == b));
            const sf::Color edge = busy ? ui::AMBER : (d ? sf::Color(20, 150, 159) : sf::Color(20, 49, 58));
            ui::fill(t, x, y0, S, S, d ? sf::Color(11, 16, 23, 230) : sf::Color(4, 6, 9, 150));
            outline(t, x, y0, S, S, edge, 1.f);
            if (d) icons.draw(t, d->icon, x + 7.f, y0 + 7.f, 38.f);
            ui::label(t, m_font, x + 4.f, y0 + 1.f, std::to_string(b + 1), 11, d ? ui::AMBER : sf::Color(84, 92, 104), 1.f);
            if (d && it.count > 1) {
                const std::string n = "x" + std::to_string(it.count);
                ui::label(t, m_font, x + S - 5.f - ui::labelWidth(m_font, n, 11, 1.f), y0 + S - 15.f, n, 11, ui::AMBER, 1.f);
            }
            if (busy) {
                float f = 0.6f;
                if (d->key == "repair_kit") f = 0.5f + 0.5f * std::sin(m_time * 7.f);
                ui::fill(t, x, y0 + S - 4.f, S * std::clamp(f, 0.1f, 1.f), 4.f, ui::AMBER);
            }
        }

        // ---- Primary loadout line ----
        float y = y0 + S + 10.f;
        const int pf = m_inv->primarySlot();
        const inv::ItemDef* pd = m_inv->cat->get(m_inv->effectiveDef(pf));
        const std::string tag = std::string("PRIMARY ") + (m_inv->activePrimary == 0 ? "A" : "B");
        const float tw = ui::labelWidth(m_font, tag, 12, 1.5f) + 14.f;
        ui::fill(t, x0, y, tw, 18.f, ps.swapTimer > 0.f ? ui::AMBER : ui::CYAN);
        ui::label(t, m_font, x0 + 7.f, y + 1.f, tag, 12, ui::INK, 1.5f);
        ui::label(t, m_font, x0 + tw + 12.f, y + 1.f, pd ? pd->name : "PLASMA REPEATER", 12, ui::TEXT, 1.5f);
        const float nx = x0 + tw + 24.f + ui::labelWidth(m_font, pd ? pd->name : "PLASMA REPEATER", 12, 1.5f);
        if (ps.swapTimer > 0.f) {
            const float sd = std::max(0.01f, (*m_lua)["inventory"]["swap_delay"].get_or(0.45f));
            ui::fill(t, nx, y + 6.f, 80.f, 6.f, sf::Color(40, 34, 10));
            ui::fill(t, nx, y + 6.f, 80.f * (1.f - ps.swapTimer / sd), 6.f, ui::AMBER);
        }
        else {
            const std::string sk = "[" + keyName("swap", "Q") + "] SWAP TO " + (m_inv->activePrimary == 0 ? "B" : "A");
            ui::label(t, m_font, nx, y + 2.f, sk, 11, sf::Color(138, 148, 166), 1.5f);
        }
        y += 26.f;

        // ---- Running consumables / load warning / refusals ----
        if (ps.repairing) { ui::label(t, m_font, x0, y, (m_lastRepairSlot >= 0 ? std::to_string(m_lastRepairSlot + 1) + " - REPAIRING" : std::string("REPAIRING")), 11, ui::AMBER, 1.5f); y += 16.f; }
        if (ps.droneHealLeft > 0.f) { ui::label(t, m_font, x0, y, "DRONE WORKER - HEALING", 11, ui::GREEN, 1.5f); y += 16.f; }
        if (ps.regenBoostTimer > 0.f) {
            char b[48]; std::snprintf(b, sizeof b, "FUSION CELL - REGEN BOOST %.0f S", std::ceil(ps.regenBoostTimer));
            ui::label(t, m_font, x0, y, b, 11, ui::CYAN, 1.5f); y += 16.f;
        }
        if (ps.loadBand == 2) {
            const sf::Color c = (std::fmod(m_time, 0.8f) < 0.4f) ? sf::Color(255, 60, 40) : sf::Color(255, 150, 130);
            ui::label(t, m_font, x0, y, "OVERLOADED - HALF THRUST, NO DODGE", 13, c, 1.5f); y += 18.f;
        }
        else if (ps.loadBand == 1) { ui::label(t, m_font, x0, y, "HEAVY LOAD - DODGE ONE TIER SLOWER", 11, ui::AMBER, 1.5f); y += 16.f; }
        if (m_hudMsgT > 0.f && !m_hudMsg.empty()) {
            const float a = std::clamp(m_hudMsgT / 0.4f, 0.f, 1.f);
            ui::label(t, m_font, x0, y, m_hudMsg, 12, ui::alpha(sf::Color(255, 150, 120), a), 1.5f);
        }
    }

    /// The drone worker, in world space: a small hull circling the ship with
    /// a green line to it while it heals.
    void drawWorld() {
        if (!m_em || !m_window) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        const auto& ps = m_em->players[pi];
        if (ps.droneHealLeft <= 0.f) return;
        const sf::Vector2f c = m_em->transforms[pi].position;
        const float r = std::max(34.f, m_em->healths[pi].visualRadius * 1.6f);
        const float a = m_droneT * 2.2f;
        const sf::Vector2f p = c + sf::Vector2f(std::cos(a), std::sin(a)) * r;
        tdraw::Batch b;
        b.line(p, c + (p - c) * 0.35f, 2.f, sf::Color(80, 240, 130, 170));
        const float h = 9.f;
        b.tri({ p.x, p.y - h }, { p.x + h, p.y }, { p.x, p.y + h }, sf::Color(60, 70, 84));
        b.tri({ p.x, p.y - h }, { p.x, p.y + h }, { p.x - h, p.y }, sf::Color(60, 70, 84));
        b.rect(p.x - 2.f, p.y - 2.f, 4.f, 4.f, sf::Color(40, 245, 255));
        b.line({ p.x - h - 5.f, p.y }, { p.x + h + 5.f, p.y }, 1.5f, sf::Color(214, 222, 232));
        b.draw(*m_window);
    }

    /// For the dev menu / harness: show a line on the HUD.
    void hudMessage(const std::string& s, float t = 1.8f) { m_hudMsg = s; m_hudMsgT = t; }

private:
    static constexpr float DW = 1920.f, DH = 1080.f;

    // ---- palette (the mockup's) ----
    inline static const sf::Color BG{ 2, 3, 5 }, PANEL{ 6, 8, 12 }, CELL{ 11, 16, 23 };
    inline static const sf::Color LINE_MID{ 20, 96, 110 }, LINE_LOW{ 12, 70, 84 }, GRID{ 10, 18, 24 };
    inline static const sf::Color LABEL{ 170, 180, 196 }, DIM{ 138, 148, 166 }, DEAD{ 84, 92, 104 };
    inline static const sf::Color STOCK{ 59, 71, 89 }, CONS{ 20, 150, 159 }, CONS_T{ 95, 214, 224 };
    inline static const sf::Color AMB_HOT{ 255, 165, 40 }, VIOL{ 180, 108, 255 }, BONE{ 230, 221, 200 };
    inline static const sf::Color GOOD{ 80, 240, 130 }, BAD{ 255, 90, 74 };

    // ========================================================================
    // FLIGHT HELPERS
    // ========================================================================

    std::string keyName(const char* action, const char* fb) const {
        if (!m_lua) return fb;
        sol::optional<sol::table> b = (*m_lua)["key_bindings"];
        return b ? (*b)[action].get_or(std::string(fb)) : std::string(fb);
    }

    static sf::Keyboard::Key keyFromName(const std::string& n) {
        if (n.size() == 1 && n[0] >= 'A' && n[0] <= 'Z')
            return static_cast<sf::Keyboard::Key>(static_cast<int>(sf::Keyboard::Key::A) + (n[0] - 'A'));
        if (n == "Tab") return sf::Keyboard::Key::Tab;
        return sf::Keyboard::Key::I;
    }

    float capacity(const PlayerComponent& ps) const {
        const ship::HullClass c = ps.kit.valid ? ps.kit.hullClass
            : (m_design ? m_design->hullClass() : ship::HullClass::Medium);
        return inv::Inventory::capacityFor(*m_lua, c);
    }
    ship::HullClass hullClass() const {
        if (m_em) {
            const size_t pi = m_em->getEntityIndex(m_playerEntityId);
            if (pi != (size_t)-1 && pi < m_em->players.size() && m_em->players[pi].kit.valid) return m_em->players[pi].kit.hullClass;
        }
        return m_design ? m_design->hullClass() : ship::HullClass::Medium;
    }

    void refuse(const std::string& why) { m_hudMsg = why; m_hudMsgT = 1.6f; if (m_em) m_em->sfxUi("player.energy.dry"); }

    void outline(sf::RenderTarget& t, float x, float y, float w, float h, sf::Color c, float th) {
        ui::fill(t, x, y, w, th, c); ui::fill(t, x, y + h - th, w, th, c);
        ui::fill(t, x, y, th, h, c); ui::fill(t, x + w - th, y, th, h, c);
    }

    /// Use the consumable at `l` (a belt key, or USE in the screen's menu, from
    /// the belt or the hold). One is spent only if it worked.
    bool useAt(const inv::Loc& l, std::string& why) {
        if (!m_em || !m_inv) return false;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) { why = "SHIP DESTROYED"; return false; }
        auto& ps = m_em->players[pi];
        auto& hp = m_em->healths[pi];
        inv::Item* it = m_inv->at(l);
        const inv::ItemDef* d = it ? m_inv->def(*it) : nullptr;
        const int beltSlot = l.kind == inv::Loc::Belt ? l.idx : -1;
        auto spend = [&]() { if (--it->count <= 0) *it = inv::Item{}; };
        if (!d) { why = l.kind == inv::Loc::Belt ? "BELT SLOT " + std::to_string(l.idx + 1) + " IS EMPTY" : "NOTHING THERE"; return false; }
        if (d->key == "repair_kit") {
            const char* no = nullptr;
            if (m_repair && m_repair->tryStart(&no)) { spend(); m_lastRepairSlot = beltSlot; return true; }
            why = no ? no : "CAN'T REPAIR NOW";
            return false;
        }
        if (d->key == "fusion_cell") {
            if (ps.energyDrive >= ps.maxEnergyDrive - 0.5f && ps.regenBoostTimer > 0.f) { why = "ENERGY IS FULL"; return false; }
            ps.energyDrive = std::min(ps.maxEnergyDrive, ps.energyDrive + ps.maxEnergyDrive * d->restore);
            ps.regenBoostTimer = d->boostTime;
            ps.regenBoost = d->regenBoost;
            spend();
            m_lastCellSlot = beltSlot;
            m_em->sfxUi("player.repair.start", 0.8f, 1.25f);
            return true;
        }
        if (d->key == "drone_worker") {
            if (ps.droneHealLeft > 0.f) { why = "DRONE ALREADY OUT"; return false; }
            if (hp.currentHp >= hp.maxHp - 0.5f) { why = "HULL IS FULL"; return false; }
            ps.droneHealLeft = hp.maxHp * d->heal;
            ps.droneHealRate = ps.droneHealLeft / std::max(0.5f, d->healTime);
            m_droneT = 0.f;
            spend();
            m_lastDroneSlot = beltSlot;
            m_em->sfxUi("player.repair.start", 0.8f, 0.85f);
            return true;
        }
        // 6.8b consumables
        if (d->key == "coolant_flask") {
            if (ps.weaponHeat <= 0.5f && !ps.weaponOverheated) { why = "NO HEAT TO DUMP"; return false; }
            ps.weaponHeat = 0.f;
            ps.weaponOverheated = false;
            ps.heatCoolDelay = 0.f;
            spend();
            m_em->spawnShockRing(m_em->transforms[pi].position, 8.f, 70.f, 0.25f, sf::Color(120, 220, 255), 4.f, 230.f);
            m_em->sfxUi("player.vent.good", 0.9f, 1.1f);
            return true;
        }
        if (d->key == "corruption_disruptor") {
            if (ps.corruption <= 0.001f) { why = "NO CORRUPTION"; return false; }
            ps.corruption = 0.f;   // max hull comes back; the hull fill keeps its fraction
            spend();
            m_em->spawnShockRing(m_em->transforms[pi].position, 10.f, 110.f, 0.35f, sf::Color(200, 160, 255), 5.f, 240.f);
            m_em->sfxUi("player.repair.done", 0.9f, 1.2f);
            return true;
        }
        why = d->name + ": CAN'T BE USED";
        return false;
    }

    // ========================================================================
    // STATE
    // ========================================================================

    EntityManager* m_em = nullptr;
    sol::state* m_lua = nullptr;
    sf::RenderWindow* m_window = nullptr;
    sf::Font* m_font = nullptr;
    uint32_t m_playerEntityId = 0;
    levelgen::LevelState* m_level = nullptr;
    zonearch::ZoneState* m_zone = nullptr;
    inv::Inventory* m_inv = nullptr;
    inv::RunLog* m_log = nullptr;
    const ship::ShipDesign* m_design = nullptr;
    const ship::Livery* m_livery = nullptr;
    const std::string* m_shipName = nullptr;
    RepairSystem* m_repair = nullptr;

    InventoryScreen m_screen;

    // flight
    std::array<bool, 8> m_beltWas{};
    bool  m_swapWas = true;
    float m_wheel = 0.f;
    int   m_lastRepairSlot = 0, m_lastDroneSlot = -1, m_lastCellSlot = -1;
    float m_droneT = 0.f;
    std::string m_hudMsg;
    float m_hudMsgT = 0.f;
    float m_swapShown = 0.f;
    float m_time = 0.f;

};
