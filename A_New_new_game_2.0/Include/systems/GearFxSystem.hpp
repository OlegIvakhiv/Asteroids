/**
 * @file GearFxSystem.hpp
 * @brief Named Rigs and faction gear: the effects that are more than a stat
 *        (stage 6.7).
 *
 * InventorySystem writes which effects are fitted (PlayerComponent::fx, the
 * fx:: bits). This system turns them into live numbers every pass:
 * PlayerComponent::fxDmgMul / fxTakenMul / fxFireRateMul / fxThrustMul /
 * fxHeatMul / fxPoiseMul / fxRegenMul / fxScrapMul. The systems that own each
 * number multiply by them (Damage, Weapon, Arms, Input, Scrap). Events come
 * the other way through EntityManager: fxDealt / fxMelee (damage the player
 * did this frame), fxTrophyKills, grudgeIn, lastBreathFired, runKills.
 *
 * ============================================================================
 * THE EFFECTS (numbers are templates; most live in this file's cfg() keys
 * under `gear_fx` in items.lua)
 * ============================================================================
 *   HUNTER'S TALLY      each kill +4 % scrap gain, max +20 %; a hull hit resets it.
 *   ECHO COGITATOR      energy guns: every 6th plasma bolt / arc wave / chain
 *                       bolt fires twice (Weapon, Arms); the Cutter doubles
 *                       every 6th tick.
 *   VENT CHOIR          a PERFECT vent (Overdrive starting) stuns everything
 *                       within 280 px for 1.5 s.
 *   STATIC HOARD        InputSystem banks regen past full (max 40), shown over
 *                       the energy bar. Rift and Rail spend it (+1 % damage per
 *                       point); turbo and dash draw on it first.
 *   RIFT AMPLIFIER      (key rift_siphon) Rift bolt x1.6 size, hits splash 50 %
 *                       within 140 px, overload catches from 75 px (was 40).
 *   AFTERIMAGE COIL     a perfect dodge leaves a decoy for 1.2 s drifting the
 *                       other way at 260 px/s; most enemies aim at it.
 *   DRIFT GYRO          InputSystem: the dodge keeps its speed and slides out.
 *   GRAVE MAGNET        magnet reach x1.5; 15 % of hits rip 1-2 scrap loose.
 *   LAST BREATH RELAY   the first lethal hit of a sector leaves 1 hull, then 5 s
 *                       untouchable with full energy and no heat.
 *   WHISPER LATTICE     every dodge slows the world to 35 % for 0.5 s (1 s on a
 *                       perfect); SystemManager keeps the ship at full speed.
 *                       Purple lens. Void gear: corrupts.
 *   HOLLOW HEART        +25 % damage at or above 40 % hull (its -15 % hull is a stat).
 *   TROPHY RIG          parry, kinetic and melee kills stack +2 % fire rate and
 *                       thrust (max 5); lost on the next level or after 60 s
 *                       out of HUNT.
 *   BLOODSEEKER GLAND   +10 % damage per awake enemy within 1000 px (max 3),
 *                       +10 % heat; enemies see you from 35 % further.
 *   KENNEL RIG          every 50 scrap picked up looses 2 mini-Wardogs (max 2,
 *                       40 s) in your livery; they bite the ship nearest the
 *                       cursor for 7 every 0.45 s.
 *   BLOODRAGE INHIBITOR rage 0-100 from damage dealt, melee, kills and hits
 *                       taken; drains after 2.5 s quiet. Each of 4 stages:
 *                       +6 % damage, +4 % thrust, +10 % regen, but +6 %
 *                       damage taken and -12 % poise.
 *   GRUDGE ENGINE       damagePlayer holds 60 % of a hit for 4 s; damage dealt
 *                       wins it back 1:1 (melee counts twice); the rest lands.
 *   GANKED RAM-DRIVE    the enemies' cyan bash (LCtrl / Mouse 4), scaled to
 *                       the player: coil, lunge with lock-on, first ship in
 *                       the arc, stop + recoil + 0.4 s i-frames.
 *   BLOOD DIVE DRIVE    the Berserker's 3-link ram combo: brake, amber jets,
 *                       charge through ships, re-aimed windup between links.
 *                       Both read `melee_cores` in items.lua.
 *   FUSION CORE CHOKE   under 20 % energy: thrust x0.7 until back over 50 %.
 *   VOID CORRUPTION     Void gear fitted: max hull -1 % per 10 s, floor 40 %.
 *                       Only the Corruption Disruptor clears it.
 *
 * @author Oleg Ivakhiv
 * @version 1.1 (stage 6.8b)
 */

#pragma once

#include "ISystem.hpp"
#include "core/EntityManager.hpp"
#include "utils/InputRegistry.hpp"
#include "utils/TerminalUI.hpp"
#include "utils/UiPalette.hpp"
#include <sol/sol.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

class GearFxSystem : public ISystem {
public:
    void init(const SystemContext& ctx) override {
        m_em = ctx.em;
        m_lua = ctx.lua;
        m_window = ctx.window;
        m_playerEntityId = ctx.playerEntityId;
        m_lastHp = -1.f;
        m_lastKills = m_em ? m_em->runKills : 0;
        m_tally = 0;
        m_trophy = 0;
        m_trophyT = 0.f;
        m_rageIdle = 0.f;
        m_grudge.clear();
        m_lastOverdrive = 0.f;
        m_lastVerdict = 0.f;
        m_ram = Ram{};
        m_ramKeyWas = true;
        m_msgT = 0.f;
        m_outOfHunt = 0.f;
        m_lastDash = 0.f;
        m_pups.clear();
        m_kennelScrap = m_em ? m_em->runScrap : 0;
        m_kennelBank = 0;
        m_ripCd = 0.f;
        m_corrNote = 0.f;
    }

    void setFont(const sf::Font* f) { m_font = f; }

    void update(float dt) override {
        if (!m_em || !m_lua || dt <= 0.f) return;
        m_time += dt;
        if (m_msgT > 0.f) m_msgT -= dt;
        if (m_em->decoyT > 0.f) m_em->decoyT = std::max(0.f, m_em->decoyT - dt);

        // ---- This frame's events ----
        const float dealt = m_em->fxDealt, melee = m_em->fxMelee;
        const int trophyKills = m_em->fxTrophyKills;
        const float grudgeIn = m_em->grudgeIn;
        m_em->fxDealt = m_em->fxMelee = m_em->grudgeIn = 0.f;
        m_em->fxTrophyKills = 0;
        if (m_em->runKills < m_lastKills) m_lastKills = m_em->runKills;
        const int kills = m_em->runKills - m_lastKills;
        m_lastKills = m_em->runKills;

        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) { m_lastHp = -1.f; m_grudge.clear(); m_ram = Ram{}; return; }
        auto& ps = m_em->players[pi];
        auto& hp = m_em->healths[pi];
        const auto& tf = m_em->transforms[pi];
        const std::uint32_t f = ps.fx;
        const float lost = (m_lastHp >= 0.f && hp.currentHp < m_lastHp - 0.01f) ? m_lastHp - hp.currentHp : 0.f;

        float dmg = 1.f, taken = 1.f, fire = 1.f, thrust = 1.f, heat = 1.f, poise = 1.f, regen = 1.f, scrap = 1.f;

        // ---- Hunter's Tally ----
        if (f & fx::TALLY) {
            if (lost > 0.f) m_tally = 0;
            m_tally = std::min(5, m_tally + kills);
            scrap *= 1.f + 0.04f * m_tally;
        }
        else m_tally = 0;

        // ---- Hollow Heart (6.8b): hold the hull at or above 40 % ----
        if ((f & fx::HOLLOW_HEART) && hp.maxHp > 0.f && hp.currentHp >= 0.4f * hp.maxHp) dmg *= 1.25f;

        // ---- Bloodseeker Gland (6.8b): +10 % per enemy within 1000 px (max +30 %) ----
        m_gland = 0;
        m_em->playerSeenMul = 1.f;
        if (f & fx::GLAND) {
            for (size_t j = 0; j < m_em->physics.size() && j < m_em->enemies.size(); ++j) {
                BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
                if (!ud || ud->type != BodyType::Enemy || m_em->healths[j].currentHp <= 0.f || m_em->enemies[j].dormant || m_em->enemies[j].dummy) continue;
                const sf::Vector2f d = m_em->transforms[j].position - tf.position;
                if (d.x * d.x + d.y * d.y < 1000.f * 1000.f) ++m_gland;
            }
            m_gland = std::min(3, m_gland);
            if (m_gland > 0) { dmg *= 1.f + 0.10f * m_gland; heat *= 1.10f; }
            m_em->playerSeenMul = 1.35f;   // the drawback: they see and hunt you further
        }

        // ---- Trophy Rig (6.8b): parry, kinetic and melee kills stack +2 %;
        // all of it goes on the next level or after a minute out of HUNT ----
        if (f & fx::TROPHY) {
            if (trophyKills > 0) m_trophy = std::min(5, m_trophy + trophyKills);
            m_outOfHunt = ps.cruise > 0.5f ? m_outOfHunt + dt : 0.f;
            if (m_outOfHunt > 60.f && m_trophy > 0) { m_trophy = 0; say("TROPHIES COOLED OFF", sf::Color(150, 110, 90)); }
            fire *= 1.f + 0.02f * m_trophy;
            thrust *= 1.f + 0.02f * m_trophy;
        }
        else m_trophy = 0;

        // ---- Bloodrage Inhibitor ----
        if (f & fx::BLOODRAGE) {
            const float gain = dealt * 0.12f + melee * 0.25f + kills * 10.f + lost * 0.6f;
            if (gain > 0.f) { ps.rage += gain; m_rageIdle = 0.f; }
            else m_rageIdle += dt;
            if (m_rageIdle > 2.5f) ps.rage -= 20.f * dt;
            ps.rage = std::clamp(ps.rage, 0.f, 100.f);
            const float s = std::floor(ps.rage / 25.f);   // 0..4
            dmg *= 1.f + 0.06f * s;
            thrust *= 1.f + 0.04f * s;
            regen *= 1.f + 0.10f * s;
            taken *= 1.f + 0.06f * s;
            poise *= std::max(0.2f, 1.f - 0.12f * s);
        }
        else ps.rage = 0.f;

        // ---- Fusion Core choke ----
        if (f & fx::FUSION_CHOKE) {
            const float e = ps.maxEnergyDrive > 0.f ? ps.energyDrive / ps.maxEnergyDrive : 1.f;
            if (e < 0.2f && !ps.choked) { ps.choked = true; say("CORE CHOKED - THRUST DOWN TILL 50 %", sf::Color(255, 120, 90)); }
            else if (e > 0.5f) ps.choked = false;
            if (ps.choked) thrust *= 0.7f;
        }
        else ps.choked = false;

        // ---- Grudge Engine ----
        if (f & fx::GRUDGE) {
            if (grudgeIn > 0.f) m_grudge.push_back({ grudgeIn, 4.f });
            float win = dealt + melee;   // melee counts twice
            for (auto& g : m_grudge) {
                if (win <= 0.f) break;
                const float take = std::min(win, g.amt);
                g.amt -= take;
                win -= take;
            }
            float held = 0.f;
            for (size_t i = m_grudge.size(); i-- > 0;) {
                Grudge& g = m_grudge[i];
                g.t -= dt;
                if (g.amt <= 0.01f) { m_grudge.erase(m_grudge.begin() + static_cast<long>(i)); continue; }
                if (g.t <= 0.f) {
                    // Not won back: it lands now. Last Breath still guards the last point.
                    float d = g.amt;
                    if ((f & fx::LAST_BREATH) && !ps.lastBreathUsed && hp.currentHp - d <= 0.f && hp.currentHp > 0.f) {
                        ps.lastBreathUsed = true;
                        d = std::max(0.f, hp.currentHp - 1.f);
                        m_em->lastBreathFired = true;
                    }
                    hp.currentHp -= d;
                    hp.hitFlash = 0.2f;
                    m_em->spawnShockRing(tf.position, 6.f, 50.f, 0.2f, sf::Color(150, 60, 220), 3.f, 220.f);
                    m_grudge.erase(m_grudge.begin() + static_cast<long>(i));
                    continue;
                }
                held += g.amt;
            }
            ps.grudgeHeld = held;
        }
        else {
            if (grudgeIn > 0.f) hp.currentHp -= grudgeIn;   // unfitted this very frame: nothing held for free
            m_grudge.clear();
            ps.grudgeHeld = 0.f;
        }

        // ---- Vent Choir: a perfect vent sings ----
        if ((f & fx::VENT_CHOIR) && ps.overdriveTimer > 0.f && m_lastOverdrive <= 0.f) ventChoir(tf.position, ps);
        m_lastOverdrive = ps.overdriveTimer;

        // ---- Afterimage Coil (6.8b): a perfect dodge leaves a decoy that
        // drifts the OTHER way and draws aim for 1.2 s ----
        if ((f & fx::AFTERIMAGE) && ps.dodgeVerdictFlash > m_lastVerdict + 0.05f) {
            m_em->decoyPos = tf.position;
            m_em->decoyT = 1.2f;
            m_decoyRot = tf.rotation;
            m_decoyVel = -ps.dashDir * 260.f;
        }
        m_lastVerdict = ps.dodgeVerdictFlash;
        if (m_em->decoyT > 0.f) m_em->decoyPos += m_decoyVel * dt;
        if (m_em->decoyT > 0.f && std::rand() % 3 == 0) {
            const sf::Vector2f p = m_em->decoyPos + sf::Vector2f(rnd(-16.f, 16.f), rnd(-16.f, 16.f));
            m_em->particles.push_back({ p, sf::Vector2f(rnd(-20.f, 20.f), rnd(-20.f, 20.f)), ui::alpha(ps.livery.paint.dodge, 0.6f), 0.4f, 0.4f, 3.f });
        }

        // ---- Grave Magnet (6.8b): a better magnet (InventorySystem), and every
        // hit has a 15 % chance to rip 1-2 scrap out of a ship or a rock ----
        if (m_ripCd > 0.f) m_ripCd -= dt;
        if (f & fx::GRAVE_MAGNET) {
            for (const sf::Vector2f& at : m_em->fxHitPts) {
                if (m_ripCd > 0.f) break;
                if (std::rand() % 100 >= 15) continue;
                const int n = 1 + std::rand() % 2;
                for (int k = 0; k < n; ++k) {
                    ScrapPickup sp;
                    sp.position = at;
                    const float a = rnd(0.f, 6.2832f);
                    sp.velocity = sf::Vector2f(std::cos(a), std::sin(a)) * rnd(60.f, 160.f);
                    sp.spin = rnd(-200.f, 200.f);
                    sp.value = 1;
                    m_em->scrapPickups.push_back(sp);
                }
                m_em->spawnImpact(at, sf::Color(255, 190, 80), sf::Vector2f(0.f, -120.f));
                m_ripCd = 0.25f;   // at most 4 rips a second, however fast the gun
            }
        }
        m_em->fxHitPts.clear();

        // ---- Last Breath (6.8b): 1 hull, then 5 s of i-frames, endless energy, no heat ----
        if (m_em->lastBreathFired) {
            m_em->lastBreathFired = false;
            ps.lastBreathT = 5.f;
            m_em->spawnScreenFlash(sf::Color(255, 255, 255), 0.2f, 90.f);
            m_em->spawnShockRing(tf.position, 10.f, 160.f, 0.4f, sf::Color(255, 240, 200), 6.f, 255.f);
            m_em->requestHitstop(0.08f, 0.3f, 0.3f);
            m_em->sfxUi("player.dodge.perfect", 0.9f, 0.7f);
            say("LAST BREATH - 5 S UNTOUCHABLE", sf::Color(255, 240, 200));
        }
        if (ps.lastBreathT > 0.f) {
            ps.lastBreathT -= dt;
            ps.energyDrive = ps.maxEnergyDrive;
            ps.weaponHeat = 0.f;
            ps.weaponOverheated = false;
            hp.invulTimer = std::max(hp.invulTimer, std::min(0.1f, ps.lastBreathT));
            if (std::rand() % 2) m_em->particles.push_back({ tf.position + sf::Vector2f(rnd(-24.f, 24.f), rnd(-24.f, 24.f)),
                sf::Vector2f(rnd(-30.f, 30.f), rnd(-60.f, -20.f)), sf::Color(255, 240, 200, 200), 0.4f, 0.4f, 2.5f });
        }

        // ---- Whisper Lattice (6.8b): every dodge slows the world (not you) ----
        if ((f & fx::WHISPER) && ps.dashTimer > 0.f && m_lastDash <= 0.f) {
            const float dur = 0.5f + 0.5f * std::clamp(m_whisperChain, 0.f, 1.f);   // 0.5 s, up to 1 s on a perfect
            m_em->whisperT = m_em->whisperMax = dur;
            m_em->requestHitstop(0.f, dur, 0.35f);
            m_em->spawnShockRing(tf.position, 10.f, 240.f, 0.4f, sf::Color(170, 90, 255), 6.f, 250.f);
            m_em->sfxUi("player.dodge.perfect", 0.5f, 0.6f);
        }
        m_whisperChain = (ps.dodgeVerdictFlash > 0.f) ? 1.f : 0.f;
        m_lastDash = ps.dashTimer;
        if (m_em->whisperT > 0.f) m_em->whisperT = std::max(0.f, m_em->whisperT - dt / std::max(0.05f, m_em->timeScale));

        // ---- Void corruption (6.8b): Void gear eats max hull, 1 % per 10 s,
        // down to 40 %. Only a Corruption Disruptor clears it. ----
        if (f & fx::CORRUPTS) {
            const float before = ps.corruption;
            ps.corruption = std::min(0.6f, ps.corruption + 0.001f * dt);
            m_corrNote -= dt;
            if (before < 0.6f && ps.corruption >= 0.6f) say("CORRUPTION AT ITS FLOOR - 40 % HULL", sf::Color(180, 110, 255));
            else if (m_corrNote <= 0.f && ps.corruption > 0.05f) { m_corrNote = 60.f; say("THE VOID IS IN THE HULL - USE A DISRUPTOR", sf::Color(180, 110, 255)); }
        }

        // ---- Kennel Rig (6.8b): every 50 scrap picked up looses 2 mini-Wardogs (max 2) ----
        kennel(dt, pi, ps, f);

        // ---- Ganked Ram-Drive ----
        ramUpdate(dt, pi, ps, f);

        ps.fxDmgMul = dmg;
        ps.fxTakenMul = taken;
        ps.fxFireRateMul = fire;
        ps.fxThrustMul = thrust;
        ps.fxHeatMul = heat;
        ps.fxPoiseMul = poise;
        ps.fxRegenMul = regen;
        ps.fxScrapMul = scrap;
        m_lastHp = hp.currentHp;
    }

    /// World space: the decoy's ghost hull and the RAM's charge glow.
    void drawWorld() {
        if (!m_window || !m_em) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        const auto& ps = m_em->players[pi];
        if (m_em->decoyT > 0.f && pi < m_em->renders.size()) {
            sf::ConvexShape ghost = m_em->renders[pi].shape;
            const float a = std::min(1.f, m_em->decoyT / 0.5f) * (0.45f + 0.15f * std::sin(m_time * 20.f));
            ghost.setPosition(m_em->decoyPos);
            ghost.setRotation(sf::degrees(m_decoyRot));
            ghost.setFillColor(ui::alpha(ps.livery.paint.dodge, 0.25f * a));
            ghost.setOutlineColor(ui::alpha(ps.livery.paint.dodge, a));
            ghost.setOutlineThickness(2.f);
            m_window->draw(ghost);
        }
        drawMelee(m_em->transforms[pi]);   // the bash crescent / the dive's glow and lane (6.8b)
        drawPups(ps);                      // Kennel Rig
    }

    /// Screen space: small readouts under the belt for what's live.
    void drawHud() {
        if (!m_window || !m_font || !m_em) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        const auto& ps = m_em->players[pi];
        const std::uint32_t f = ps.fx;
        // Whisper Lattice (6.8b): a purple lens while the world is slowed.
        if (m_em->whisperT > 0.f && m_em->whisperMax > 0.f) {
            const float a = std::clamp(m_em->whisperT / m_em->whisperMax, 0.f, 1.f);
            const sf::Vector2f vs = m_window->getView().getSize(), vc = m_window->getView().getCenter();
            const sf::Vector2f o = vc - vs * 0.5f;
            const sf::Color edge(120, 50, 220, static_cast<uint8_t>(150 * a)), mid(120, 50, 220, 0);
            const float bw = vs.x * 0.18f, bh = vs.y * 0.22f;
            sf::VertexArray v(sf::PrimitiveType::Triangles, 24);
            const auto quad = [&](int k, sf::Vector2f p0, sf::Vector2f p1, sf::Vector2f p2, sf::Vector2f p3, sf::Color c0, sf::Color c1) {
                v[k + 0] = sf::Vertex{ p0, c0 }; v[k + 1] = sf::Vertex{ p1, c0 }; v[k + 2] = sf::Vertex{ p2, c1 };
                v[k + 3] = sf::Vertex{ p0, c0 }; v[k + 4] = sf::Vertex{ p2, c1 }; v[k + 5] = sf::Vertex{ p3, c1 };
            };
            quad(0, o, o + sf::Vector2f(vs.x, 0.f), o + sf::Vector2f(vs.x, bh), o + sf::Vector2f(0.f, bh), edge, mid);
            quad(6, o + sf::Vector2f(0.f, vs.y), o + vs, o + sf::Vector2f(vs.x, vs.y - bh), o + sf::Vector2f(0.f, vs.y - bh), edge, mid);
            quad(12, o, o + sf::Vector2f(0.f, vs.y), o + sf::Vector2f(bw, vs.y), o + sf::Vector2f(bw, 0.f), edge, mid);
            quad(18, o + sf::Vector2f(vs.x, 0.f), o + vs, o + sf::Vector2f(vs.x - bw, vs.y), o + sf::Vector2f(vs.x - bw, 0.f), edge, mid);
            m_window->draw(v);
        }
        float x = 340.f;
        const float y = 196.f;
        // 7.3: faction gear wears its faction: Rakshari chips are rust with a
        // bone rim and spikes, Void / Cultist chips violet on black.
        enum Style { NEUTRAL, RAKSHARI, VOID };
        const auto chip = [&](const std::string& s, sf::Color c, Style st = NEUTRAL) {
            const float w = ui::labelWidth(m_font, s, 11, 1.5f) + 14.f;
            if (st == RAKSHARI) {
                for (float sx = x + 4.f; sx < x + w - 6.f; sx += 12.f) {
                    sf::ConvexShape t(3);
                    t.setPoint(0, { sx, y }); t.setPoint(1, { sx + 3.f, y - 5.f }); t.setPoint(2, { sx + 6.f, y });
                    t.setFillColor(sf::Color(230, 221, 200));
                    m_window->draw(t);
                }
                ui::fill(*m_window, x - 1.f, y - 1.f, w + 2.f, 22.f, sf::Color(122, 42, 32, 235));
                ui::fill(*m_window, x, y, w, 20.f, sf::Color(34, 12, 8, 230));
                ui::fill(*m_window, x, y + 18.f, w, 2.f, sf::Color(230, 221, 200));
            }
            else if (st == VOID) {
                ui::fill(*m_window, x - 1.f, y - 1.f, w + 2.f, 22.f, sf::Color(106, 53, 168, 220));
                ui::fill(*m_window, x, y, w, 20.f, sf::Color(14, 6, 22, 235));
                ui::fill(*m_window, x, y + 18.f, w, 2.f, c);
            }
            else {
                ui::fill(*m_window, x, y, w, 20.f, sf::Color(8, 12, 18, 210));
                ui::fill(*m_window, x, y + 18.f, w, 2.f, c);
            }
            ui::label(*m_window, m_font, x + 7.f, y + 3.f, s, 11, c, 1.5f);
            x += w + 6.f;
        };
        char b[64];
        if ((f & fx::TALLY) && m_tally > 0) { std::snprintf(b, sizeof b, "TALLY +%d%%", 4 * m_tally); chip(b, ui::AMBER); }
        if ((f & fx::TROPHY) && m_trophy > 0) { std::snprintf(b, sizeof b, "TROPHIES +%d%%", 2 * m_trophy); chip(b, sf::Color(255, 150, 110), RAKSHARI); }
        if ((f & fx::GLAND) && m_gland > 0) { std::snprintf(b, sizeof b, "GLAND +%d%%", 10 * m_gland); chip(b, sf::Color(255, 110, 90), RAKSHARI); }
        if ((f & fx::HOLLOW_HEART) && m_em->healths[pi].currentHp >= 0.4f * m_em->healths[pi].maxHp) chip("HOLLOW HEART +25%", sf::Color(190, 110, 255), VOID);
        if (ps.corruption > 0.005f) { std::snprintf(b, sizeof b, "CORRUPTION -%.0f%% HULL", ps.corruption * 100.f); chip(b, sf::Color(170, 90, 255), VOID); }
        if ((f & fx::KENNEL)) { std::snprintf(b, sizeof b, "KENNEL %d/2 - %d/50", static_cast<int>(m_pups.size()), m_kennelBank); chip(b, sf::Color(255, 150, 110), RAKSHARI); }
        if (ps.lastBreathT > 0.f) { std::snprintf(b, sizeof b, "LAST BREATH %.1fs", ps.lastBreathT); chip(b, sf::Color(255, 240, 200)); }
        if ((f & fx::STATIC_HOARD) && ps.hoard > 0.5f) { std::snprintf(b, sizeof b, "HOARD %.0f", ps.hoard); chip(b, ui::CYAN); }
        if ((f & fx::LAST_BREATH)) chip(ps.lastBreathUsed ? "LAST BREATH SPENT" : "LAST BREATH READY", ps.lastBreathUsed ? sf::Color(110, 118, 130) : sf::Color(230, 230, 230));
        if (ps.choked) chip("CORE CHOKED", sf::Color(255, 110, 80));
        // 7.3: Bloodrage has its own bar under heat; the Grudge sits on the hull bar.
        if ((f & fx::GRUDGE) && ps.grudgeHeld > 0.5f) { std::snprintf(b, sizeof b, "GRUDGE %.0f - HIT BACK", ps.grudgeHeld); chip(b, sf::Color(236, 110, 190), VOID); }
        if (f & (fx::RAM_DRIVE | fx::BLOOD_DIVE)) {
            const bool dv = (f & fx::BLOOD_DIVE) != 0;
            const sf::Color mc = dv ? sf::Color(255, 170, 60) : sf::Color(90, 255, 230);
            if (m_ram.cd > 0.f) { std::snprintf(b, sizeof b, "%s %.1fs", dv ? "DIVE" : "BASH", m_ram.cd); chip(b, sf::Color(170, 150, 140), RAKSHARI); }
            else chip(m_ram.state == Ram::IDLE ? (dv ? "BLOOD DIVE READY [LCTRL]" : "BASH READY [LCTRL]") : (dv ? "DIVING" : "BASHING"), mc, RAKSHARI);
        }
        if (m_msgT > 0.f) ui::label(*m_window, m_font, 340.f, y + 26.f, m_msg, 12, ui::alpha(m_msgCol, std::min(1.f, m_msgT)), 1.5f);
    }

private:
    // ---- Vent Choir ----
    void ventChoir(sf::Vector2f at, const PlayerComponent& /*ps*/) {
        for (size_t j = 0; j < m_em->physics.size(); ++j) {
            BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
            if (!ud || ud->type != BodyType::Enemy || m_em->healths[j].currentHp <= 0.f) continue;
            const sf::Vector2f d = m_em->transforms[j].position - at;
            if (d.x * d.x + d.y * d.y > 280.f * 280.f) continue;
            m_em->healths[j].stunTimer = std::max(m_em->healths[j].stunTimer, 1.5f);
            m_em->enemies[j].hitFlashTimer = 0.2f;
            m_em->enemies[j].provoke();
        }
        m_em->spawnShockRing(at, 12.f, 280.f, 0.45f, sf::Color(255, 190, 70), 6.f, 255.f);
        m_em->spawnShockRing(at, 6.f, 200.f, 0.35f, sf::Color(255, 255, 255), 3.f, 200.f);
        m_em->sfx("enemy.stun", at, 0.8f, 0.8f);
        m_em->addTrauma(0.15f);
    }

    // ---- Kennel Rig (6.8b): mini-Wardogs in the player's colours ----
    // Light drones, not ships: they fly with you, go for the ship nearest
    // your cursor (or the last one you hit) and snap at it. They can't be
    // shot down; each one lasts 40 s.
    struct Pup { sf::Vector2f pos, vel; float life = 40.f, fireCd = 0.f, phase = 0.f; uint32_t target = 0; };
    std::vector<Pup> m_pups;
    int m_kennelScrap = 0, m_kennelBank = 0;

    void kennel(float dt, size_t pi, const PlayerComponent& ps, std::uint32_t f) {
        if (m_em->runScrap < m_kennelScrap) m_kennelScrap = m_em->runScrap;
        const int gained = m_em->runScrap - m_kennelScrap;
        m_kennelScrap = m_em->runScrap;
        if (!(f & fx::KENNEL)) { m_pups.clear(); m_kennelBank = 0; return; }
        m_kennelBank += gained;
        const auto& tf = m_em->transforms[pi];
        if (m_kennelBank >= 50) {
            m_kennelBank -= 50;
            int added = 0;
            while (m_pups.size() < 2) {
                Pup p;
                p.pos = tf.position + sf::Vector2f(rnd(-30.f, 30.f), rnd(-30.f, 30.f));
                p.phase = rnd(0.f, 6.2832f);
                m_pups.push_back(p);
                ++added;
            }
            if (added) { say("KENNEL: WARDOGS LOOSED", sf::Color(210, 86, 43)); m_em->sfx("barge.summon", tf.position, 0.6f, 1.3f); }
        }
        // The pack's target: the awake ship nearest the cursor within 900 px of you.
        uint32_t target = 0;
        float best = 1e9f;
        const sf::Vector2f aim = ps.aimValid ? ps.aimWorld : tf.position;
        for (size_t j = 0; j < m_em->physics.size() && j < m_em->enemies.size(); ++j) {
            BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
            if (!ud || ud->type != BodyType::Enemy || m_em->enemies[j].dormant || m_em->healths[j].currentHp <= 0.f) continue;
            const sf::Vector2f q = m_em->transforms[j].position;
            const sf::Vector2f dp = q - tf.position;
            if (dp.x * dp.x + dp.y * dp.y > 900.f * 900.f) continue;
            const sf::Vector2f da = q - aim;
            const float s = da.x * da.x + da.y * da.y;
            if (s < best) { best = s; target = m_em->transforms[j].entityId; }
        }
        for (size_t i = m_pups.size(); i-- > 0;) {
            Pup& p = m_pups[i];
            p.life -= dt;
            if (p.life <= 0.f) { m_em->spawnImpact(p.pos, ps.livery.paint.plasma, sf::Vector2f(0.f, 0.f)); m_pups.erase(m_pups.begin() + static_cast<long>(i)); continue; }
            p.phase += dt * 2.4f;
            const size_t tj = target ? m_em->getEntityIndex(target) : (size_t)-1;
            sf::Vector2f goal = tf.position + sf::Vector2f(std::cos(p.phase), std::sin(p.phase)) * 70.f;
            if (tj != (size_t)-1) goal = m_em->transforms[tj].position + sf::Vector2f(std::cos(p.phase), std::sin(p.phase)) * 110.f;
            const sf::Vector2f want = goal - p.pos;
            p.vel += want * (6.f * dt) - p.vel * (2.2f * dt);
            const float sp = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y);
            if (sp > 620.f) p.vel *= 620.f / sp;
            p.pos += p.vel * dt;
            p.fireCd -= dt;
            if (tj != (size_t)-1 && p.fireCd <= 0.f) {
                const sf::Vector2f tp = m_em->transforms[tj].position;
                const sf::Vector2f d = tp - p.pos;
                if (d.x * d.x + d.y * d.y < 260.f * 260.f) {
                    p.fireCd = 0.45f;
                    const float dmg = 7.f * ps.fxDmgMul;
                    auto& h = m_em->healths[tj];
                    h.currentHp -= dmg;
                    h.hitFlash = 0.12f;
                    m_em->enemies[tj].hitFlashTimer = 0.12f;
                    m_em->enemies[tj].provoke();
                    m_em->fxDealt += dmg;
                    m_em->particles.push_back({ p.pos, d * 6.f, ps.livery.paint.plasma, 0.07f, 0.07f, 2.5f });
                    m_em->spawnImpact(tp, ps.livery.paint.plasma, d * 0.5f);
                    m_em->sfx("wardog.fire", p.pos, 0.35f, 1.3f);
                }
            }
        }
    }

    void drawPups(const PlayerComponent& ps) {
        for (const Pup& p : m_pups) {
            const float sp = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y);
            const sf::Vector2f dir = sp > 1.f ? p.vel / sp : sf::Vector2f(0.f, -1.f);
            const sf::Vector2f side(-dir.y, dir.x);
            sf::ConvexShape s(4);
            s.setPoint(0, p.pos + dir * 11.f);
            s.setPoint(1, p.pos - dir * 7.f + side * 7.f);
            s.setPoint(2, p.pos - dir * 3.f);
            s.setPoint(3, p.pos - dir * 7.f - side * 7.f);
            s.setFillColor(ps.livery.paint.hull);
            s.setOutlineColor(ps.livery.paint.plasma);
            s.setOutlineThickness(1.5f);
            m_window->draw(s);
        }
    }

    // ========================================================================
    // THE MELEE CORES (6.8b). One key (key_bindings.ram / ram_alt), two moves:
    //   Ganked Ram-Drive  = the enemies' cyan BASH, the same windup, crescent,
    //                       coil and lunge, scaled to the player.
    //   Blood Dive Drive  = the Berserker / Bloodseeker 3x RAM COMBO: windup
    //                       glow and lane, charge, re-aim, charge, re-aim, charge.
    // Tuning: items.lua -> melee_cores = { bash = {...}, dive = {...} }.
    // ========================================================================
    struct Ram {
        enum Kind { BASH, DIVE } kind = BASH;
        enum S { IDLE, WINDUP, STRIKE, RECOVER } state = IDLE;
        float t = 0.f, dur = 0.f, cd = 0.f;
        int linksLeft = 0;
        bool connected = false;
        sf::Vector2f dir{ 0.f, -1.f };
        std::vector<uint32_t> hit;
    };
    Ram m_ram;
    bool m_ramKeyWas = true;

    float mcfg(const char* move, const char* key, float def) const {
        sol::optional<sol::table> mc = (*m_lua)["melee_cores"];
        if (!mc) return def;
        sol::optional<sol::table> t = (*mc)[move];
        return t ? (*t)[key].get_or(def) : def;
    }

    /// The nose toward the cursor, at most `degPerS`.
    sf::Vector2f aimDir(const PlayerComponent& ps, const TransformComponent& tf) const {
        sf::Vector2f d = ps.aimValid ? ps.aimWorld - tf.position : sf::Vector2f(0.f, -1.f);
        const float l = std::sqrt(d.x * d.x + d.y * d.y);
        if (l < 1.f) { const float r = (tf.rotation - 90.f) * 3.14159f / 180.f; return { std::cos(r), std::sin(r) }; }
        return d / l;
    }

    /// Lock-on (Design 6.8 §5.2): steer toward the nearest awake ship inside
    /// `cone` degrees of the heading, at most `rate` deg/s.
    void lockOn(sf::Vector2f pos, sf::Vector2f& dir, float cone, float rate, float range, float dt) const {
        size_t best = (size_t)-1;
        float bs = 1e9f;
        for (size_t j = 0; j < m_em->physics.size() && j < m_em->enemies.size(); ++j) {
            BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
            if (!ud || ud->type != BodyType::Enemy || m_em->enemies[j].dormant) continue;
            if (m_em->healths[j].currentHp <= 0.f) continue;
            const sf::Vector2f d = m_em->transforms[j].position - pos;
            const float l = std::sqrt(d.x * d.x + d.y * d.y);
            if (l < 1.f || l > range) continue;
            const float ang = std::acos(std::clamp((d.x * dir.x + d.y * dir.y) / l, -1.f, 1.f)) * 57.29578f;
            if (ang > cone) continue;
            const float s = ang * 20.f + l;
            if (s < bs) { bs = s; best = j; }
        }
        if (best == (size_t)-1) return;
        sf::Vector2f to = m_em->transforms[best].position - pos;
        to /= std::max(1.f, std::sqrt(to.x * to.x + to.y * to.y));
        const float want = std::atan2(dir.x * to.y - dir.y * to.x, dir.x * to.x + dir.y * to.y) * 57.29578f;
        const float step = std::clamp(want, -rate * dt, rate * dt) / 57.29578f;
        const float c = std::cos(step), s = std::sin(step);
        dir = { dir.x * c - dir.y * s, dir.x * s + dir.y * c };
    }

    void faceTo(size_t pi, TransformComponent& tf, sf::Vector2f dir) {
        tf.rotation = std::atan2(dir.y, dir.x) * 57.29578f + 90.f;
        b2Body_SetTransform(m_em->physics[pi].bodyId, b2Body_GetPosition(m_em->physics[pi].bodyId), b2MakeRot(tf.rotation * 3.14159f / 180.f));
        b2Body_SetAngularVelocity(m_em->physics[pi].bodyId, 0.f);
    }

    /// One melee hit on ship j (both cores): melee rolls, Bloodrage, barbs.
    void meleeHit(size_t j, const PlayerComponent& ps, float base, float stun, float knock, sf::Vector2f dir) {
        auto& h = m_em->healths[j];
        // 8.1: a spinning Raider Veteran shrugs off melee -- sparks, nothing else
        if (j < m_em->enemies.size() && m_em->enemies[j].bladeState == 2) {
            m_em->spawnExplosion(m_em->transforms[j].position, sf::Color(255, 220, 160), 12, 2.4f);
            return;
        }
        float dmg = base * ps.gear.meleeMul * ps.fxDmgMul;
        if (h.barbs > 0) {   // Barb Thrower: +per barb, then ripped out
            dmg *= 1.f + h.barbBonus * h.barbs;
            h.currentHp -= h.barbRip * h.barbs;
            m_em->spawnShockRing(m_em->transforms[j].position, 6.f, 46.f, 0.2f, sf::Color(214, 110, 60), 3.f, 230.f);
            h.barbs = 0;
        }
        h.currentHp -= dmg;
        h.hitFlash = 0.22f;
        h.stunTimer = std::max(h.stunTimer, stun);
        h.trophyMark = 2.f;   // Trophy Rig: melee kills count
        m_em->enemies[j].hitFlashTimer = 0.22f;
        m_em->enemies[j].timesHit += 2;
        m_em->enemies[j].provoke();
        m_em->fxDealt += dmg;
        m_em->fxMelee += dmg;
        b2Body_ApplyLinearImpulseToCenter(m_em->physics[j].bodyId, { dir.x * knock / SCALE, dir.y * knock / SCALE }, true);
    }

    void ramUpdate(float dt, size_t pi, PlayerComponent& ps, std::uint32_t f) {
        if (m_ram.cd > 0.f) m_ram.cd = std::max(0.f, m_ram.cd - dt);
        sol::table binds = (*m_lua)["key_bindings"];
        const bool key = InputRegistry::isPressed(binds["ram"].get_or(std::string("LControl")))
            || InputRegistry::isPressed(binds["ram_alt"].get_or(std::string("MouseX1")));
        const bool press = key && !m_ramKeyWas;
        m_ramKeyWas = key;
        ps.ramming = false;
        const bool has = (f & (fx::RAM_DRIVE | fx::BLOOD_DIVE)) != 0;
        if (!has) { m_ram.state = Ram::IDLE; return; }

        auto& tf = m_em->transforms[pi];
        auto& hp = m_em->healths[pi];
        const b2BodyId body = m_em->physics[pi].bodyId;
        const bool busy = ps.repairing || ps.staggerTimer > 0.f || ps.staggerRecoverTimer > 0.f;
        const bool dive = (f & fx::BLOOD_DIVE) != 0;
        const char* mv = dive ? "dive" : "bash";

        if (m_ram.state == Ram::IDLE) {
            if (!press) return;
            const float cost = mcfg(mv, "energy", dive ? 40.f : 30.f);
            if (busy || m_ram.cd > 0.f || ps.energyDrive < cost) { m_em->sfxUi("player.energy.dry", 0.6f); return; }
            ps.energyDrive -= cost;
            m_ram = Ram{};
            m_ram.kind = dive ? Ram::DIVE : Ram::BASH;
            m_ram.state = Ram::WINDUP;
            m_ram.dur = mcfg(mv, "windup", dive ? 0.6f : 0.40f);
            m_ram.linksLeft = dive ? std::max(0, static_cast<int>(mcfg(mv, "links", 3.f)) - 1) : 0;
            m_ram.dir = aimDir(ps, tf);
            m_em->sfx(dive ? "tell.ram" : "tell.bash", tf.position, 0.8f, 1.15f);
            return;
        }
        if (busy) { endRam(mv); return; }
        m_ram.t += dt;
        const float u = std::clamp(m_ram.t / std::max(0.01f, m_ram.dur), 0.f, 1.f);

        if (m_ram.state == Ram::WINDUP) {
            // The nose follows the cursor through the windup (it locks at the strike).
            m_ram.dir = aimDir(ps, tf);
            faceTo(pi, tf, m_ram.dir);
            const b2Vec2 v = b2Body_GetLinearVelocity(body);
            if (!dive) {
                // The bash COILS: bleeds speed and eases backwards.
                const float coil = mcfg(mv, "coil_speed", 70.f) * std::sin(u * 1.5708f);
                const float k = 1.f - std::exp(-12.f * dt);
                const b2Vec2 tgt = { -m_ram.dir.x * coil / SCALE, -m_ram.dir.y * coil / SCALE };
                b2Body_SetLinearVelocity(body, { v.x + (tgt.x - v.x) * k, v.y + (tgt.y - v.y) * k });
                if (u > 0.45f && std::rand() % 100 < 40) {
                    const sf::Vector2f rgt(-m_ram.dir.y, m_ram.dir.x);
                    const float side = rnd(-1.f, 1.f);
                    m_em->particles.push_back({ tf.position + m_ram.dir * 28.f + rgt * (side * 14.f),
                        m_ram.dir * rnd(60.f, 140.f) + rgt * (side * 50.f), sf::Color(140, 255, 235, 230), 0.18f, 0.20f, rnd(2.f, 3.f) });
                }
            }
            else {
                // The ram GLOWS: brakes hard, amber jets off the tail.
                b2Body_SetLinearVelocity(body, { v.x * 0.90f, v.y * 0.90f });
                if (std::rand() % 100 < static_cast<int>(20 + 60 * u))
                    m_em->particles.push_back({ tf.position - m_ram.dir * rnd(30.f, 70.f), m_ram.dir * -rnd(60.f, 180.f),
                        sf::Color(255, static_cast<uint8_t>(rnd(120.f, 200.f)), 60, 230), 0.30f, 0.34f, rnd(3.f, 6.f) });
            }
            if (m_ram.t >= m_ram.dur) {
                m_ram.state = Ram::STRIKE;
                m_ram.t = 0.f;
                m_ram.dur = mcfg(mv, dive ? "charge_time" : "lunge_time", dive ? 0.42f : 0.19f);
                m_ram.connected = false;
                m_ram.hit.clear();
                if (dive) {
                    m_em->spawnShockRing(tf.position, 20.f, 200.f, 0.30f, sf::Color(255, 160, 70), 5.f, 320.f);
                    m_em->requestHitstop(0.02f, 0.06f, 0.35f);
                    m_em->sfx("tell.ram.charge", tf.position, 0.9f, 1.15f);
                }
                else {
                    m_em->spawnShockRing(tf.position - m_ram.dir * 14.f, 6.f, 60.f, 0.16f, sf::Color(200, 255, 245), 3.f, 200.f);
                    m_em->sfx("player.dash", tf.position, 0.8f, 1.2f);
                }
            }
            return;
        }

        if (m_ram.state == Ram::STRIKE) {
            ps.ramming = true;
            const float speed = mcfg(mv, dive ? "charge_speed" : "lunge_speed", dive ? 1250.f : 1150.f);
            lockOn(tf.position, m_ram.dir, mcfg(mv, "lock_cone", 25.f), mcfg(mv, "lock_rate", 200.f), dive ? 800.f : 320.f, dt);
            faceTo(pi, tf, m_ram.dir);
            b2Body_SetLinearVelocity(body, { m_ram.dir.x * speed / SCALE, m_ram.dir.y * speed / SCALE });
            for (int n = 0; n < (dive ? 3 : 1); ++n)
                m_em->particles.push_back({ tf.position - m_ram.dir * 20.f + sf::Vector2f(rnd(-12.f, 12.f), rnd(-12.f, 12.f)),
                    -m_ram.dir * rnd(200.f, 420.f), dive ? sf::Color(255, static_cast<uint8_t>(rnd(150.f, 240.f)), 70, 235) : sf::Color(160, 255, 240, 200),
                    0.30f, 0.36f, rnd(3.f, 5.f) });

            bool stop = false;
            for (size_t j = 0; j < m_em->physics.size(); ++j) {
                if (j == pi) continue;
                BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
                if (!ud || (ud->type != BodyType::Enemy && ud->type != BodyType::Asteroid)) continue;
                auto& h = m_em->healths[j];
                if (h.currentHp <= 0.f) continue;
                const uint32_t id = m_em->transforms[j].entityId;
                if (std::find(m_ram.hit.begin(), m_ram.hit.end(), id) != m_ram.hit.end()) continue;
                const sf::Vector2f d = m_em->transforms[j].position - tf.position;
                const float rr = radiusOf(j) + (dive ? 26.f : mcfg(mv, "reach", 44.f));
                if (d.x * d.x + d.y * d.y > rr * rr) continue;
                const float l = std::sqrt(d.x * d.x + d.y * d.y);
                if (!dive && l > 1.f && (d.x * m_ram.dir.x + d.y * m_ram.dir.y) / l < 0.3f) continue;   // the bash's arc
                m_ram.hit.push_back(id);
                if (ud->type == BodyType::Asteroid) {
                    if (h.asteroidTier == 0 && !h.indestructible) h.currentHp = -1.f;   // smashed
                    else { h.currentHp -= 40.f * ps.gear.meleeMul; h.hitFlash = 0.2f; stop = true; }
                    m_em->spawnImpact(tf.position + m_ram.dir * 24.f, sf::Color(255, 200, 120), m_ram.dir * 300.f);
                    m_em->sfx("player.ram.rock", tf.position);
                    continue;
                }
                const sf::Vector2f away = l > 0.1f ? d / l : m_ram.dir;
                const sf::Vector2f push = (away + m_ram.dir) * 0.5f;
                if (dive) {
                    meleeHit(j, ps, mcfg(mv, "damage", 70.f), mcfg(mv, "stun", 0.6f), mcfg(mv, "knockback", 1000.f), push);
                    m_em->spawnShockRing(m_em->transforms[j].position, 8.f, 110.f, 0.24f, sf::Color(255, 160, 70), 5.f, 240.f);
                    m_em->sfx("player.bash", m_em->transforms[j].position, 1.f, 0.8f);
                    hp.invulTimer = std::max(hp.invulTimer, 0.4f);   // impact i-frames; the charge goes on
                    m_em->requestHitstop(0.04f, 0.15f, 0.35f);
                    m_em->addTrauma(0.3f);
                }
                else {
                    meleeHit(j, ps, mcfg(mv, "damage", 120.f), mcfg(mv, "stun", 1.0f), mcfg(mv, "knockback", 950.f), push);
                    m_em->spawnShockRing(tf.position + m_ram.dir * 30.f, 8.f, 120.f, 0.24f, sf::Color(140, 255, 235), 6.f, 255.f);
                    m_em->spawnImpact(m_em->transforms[j].position, sf::Color(210, 255, 245), m_ram.dir * 520.f);
                    m_em->sfx("player.parry.bash", m_em->transforms[j].position, 0.9f, 1.1f);
                    m_em->requestHitstop(0.06f, 0.2f, 0.3f);
                    m_em->addTrauma(0.45f);
                    // The bash STOPS on the hit and bounces back, with impact i-frames.
                    const float rec = mcfg(mv, "recoil", 160.f);
                    b2Body_SetLinearVelocity(body, { -m_ram.dir.x * rec / SCALE, -m_ram.dir.y * rec / SCALE });
                    hp.invulTimer = std::max(hp.invulTimer, 0.4f);
                    m_ram.connected = true;
                    stop = true;
                    break;
                }
            }
            if (stop || m_ram.t >= m_ram.dur) {
                if (dive && m_ram.linksLeft > 0 && !stop) {
                    // Next link: re-aim at the cursor, a shorter windup, still announced.
                    --m_ram.linksLeft;
                    m_ram.state = Ram::WINDUP;
                    m_ram.t = 0.f;
                    m_ram.dur = mcfg(mv, "chain_windup", 0.36f);
                    m_em->sfx("tell.ram", tf.position, 0.6f, 1.25f);
                }
                else {
                    m_ram.state = Ram::RECOVER;
                    m_ram.t = 0.f;
                    m_ram.dur = dive ? mcfg(mv, "recover", 0.6f)
                        : (m_ram.connected ? mcfg(mv, "recover", 0.30f) : mcfg(mv, "whiff_recover", 0.5f));
                }
            }
            return;
        }

        // RECOVER: the ship brakes; the key is dead until it ends.
        const b2Vec2 v = b2Body_GetLinearVelocity(body);
        const float brake = std::exp(-5.f * dt);
        b2Body_SetLinearVelocity(body, { v.x * brake, v.y * brake });
        if (m_ram.t >= m_ram.dur) endRam(mv);
    }

    void endRam(const char* mv) {
        m_ram.state = Ram::IDLE;
        m_ram.cd = mcfg(mv, "cooldown", m_ram.kind == Ram::DIVE ? 5.f : 3.f);
    }

    /// The bash's crescent at the prow (the enemies' drawBashCrescent, scaled
    /// to the player) and the dive's windup glow and lane.
    void drawMelee(const TransformComponent& tf) {
        if (m_ram.state == Ram::IDLE || m_ram.state == Ram::RECOVER) return;
        const sf::Vector2f dir = m_ram.dir;
        const float facing = std::atan2(dir.y, dir.x);
        const float u = m_ram.state == Ram::STRIKE ? 1.f : std::clamp(m_ram.t / std::max(0.01f, m_ram.dur), 0.f, 1.f);
        if (m_ram.kind == Ram::BASH) {
            const sf::Color col(90, 255, 230);
            const bool lunging = m_ram.state == Ram::STRIKE;
            const float half = std::min(std::acos(0.30f), 1.25f);
            const float e = u * u * (3.f - 2.f * u);
            const float r0 = 30.f + 6.f + 16.f * e;
            const float thick = 2.5f + 7.f * e + (lunging ? 3.f : 0.f);
            const float wmix = lunging ? 0.75f : 0.35f * e;
            const sf::Color c(static_cast<uint8_t>(col.r + (255 - col.r) * wmix), static_cast<uint8_t>(col.g + (255 - col.g) * wmix),
                static_cast<uint8_t>(col.b + (255 - col.b) * wmix), static_cast<uint8_t>(lunging ? 250 : 70 + 170 * e));
            const sf::Color edge(c.r, c.g, c.b, 0);
            constexpr int SEG = 16;
            sf::VertexArray arc(sf::PrimitiveType::TriangleStrip, (SEG + 1) * 2);
            for (int k = 0; k <= SEG; ++k) {
                const float t = static_cast<float>(k) / SEG;
                const float a = facing - half + 2.f * half * t;
                const float taper = std::sin(t * 3.14159f);
                const sf::Vector2f d(std::cos(a), std::sin(a));
                arc[k * 2] = sf::Vertex{ tf.position + d * r0, c };
                arc[k * 2 + 1] = sf::Vertex{ tf.position + d * (r0 + thick * taper), (taper > 0.2f) ? c : edge };
            }
            m_window->draw(arc);
            return;
        }
        // DIVE: the Berserker's windup bar at the nose and the committed lane.
        if (m_ram.state != Ram::WINDUP) return;
        const sf::Vector2f rgt(-dir.y, dir.x);
        const sf::Vector2f nose = tf.position + dir * 28.f;
        const float w = 18.f + 30.f * u;
        sf::VertexArray bar(sf::PrimitiveType::TriangleStrip, 4);
        const sf::Color hot(255, static_cast<uint8_t>(220 - 120 * u), 80, static_cast<uint8_t>(120 + 135 * u));
        bar[0] = sf::Vertex{ nose - rgt * w, hot };
        bar[1] = sf::Vertex{ nose + rgt * w, hot };
        bar[2] = sf::Vertex{ nose - rgt * w * 0.5f + dir * 26.f * u, sf::Color(255, 240, 180, 0) };
        bar[3] = sf::Vertex{ nose + rgt * w * 0.5f + dir * 26.f * u, sf::Color(255, 240, 180, 0) };
        m_window->draw(bar);
        sf::VertexArray lane(sf::PrimitiveType::Lines, 2);
        lane[0] = sf::Vertex{ nose, sf::Color(255, 140, 60, static_cast<uint8_t>(40 + 120 * u)) };
        lane[1] = sf::Vertex{ nose + dir * (300.f + 500.f * u), sf::Color(255, 140, 60, 0) };
        m_window->draw(lane);
    }


    float radiusOf(size_t j) const {
        if (j < m_em->physicsShapes.size()) {
            const auto& s = m_em->physicsShapes[j];
            if (s.type == PhysicsShapeData::Type::Circle) return s.radius;
            float r2 = 0.f;
            for (const auto& v : s.vertices) r2 = std::max(r2, v.x * v.x + v.y * v.y);
            if (r2 > 0.f) return std::sqrt(r2) * 0.9f;
        }
        return 16.f;
    }

    void say(const std::string& s, sf::Color c) { m_msg = s; m_msgCol = c; m_msgT = 2.5f; }
    static float rnd(float a, float b) { return a + (b - a) * (std::rand() % 10001) / 10000.f; }

    struct Grudge { float amt, t; };
    std::vector<Grudge> m_grudge;

    EntityManager* m_em = nullptr;
    sol::state* m_lua = nullptr;
    sf::RenderWindow* m_window = nullptr;
    const sf::Font* m_font = nullptr;
    uint32_t m_playerEntityId = 0;
    float m_time = 0.f;
    float m_lastHp = -1.f;
    int   m_lastKills = 0;
    int   m_tally = 0;
    int   m_trophy = 0;
    float m_trophyT = 0.f;
    float m_rageIdle = 0.f;
    int   m_gland = 0;            ///< enemies counted by the Bloodseeker Gland (6.8b)
    float m_outOfHunt = 0.f;      ///< Trophy Rig: time out of HUNT
    float m_lastDash = 0.f, m_whisperChain = 0.f;
    sf::Vector2f m_decoyVel{ 0.f, 0.f };
    float m_ripCd = 0.f, m_corrNote = 0.f;
    float m_lastOverdrive = 0.f;
    float m_lastVerdict = 0.f;
    float m_decoyRot = 0.f;
    std::string m_msg;
    sf::Color m_msgCol;
    float m_msgT = 0.f;
};
