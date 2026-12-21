/**
 * @file HudSystem.hpp
 * @brief Stylized screen-space HUD (health, energy, heat, scrap)
 *
 * Pulled out of game.cpp, which was building SFML shapes inline every frame.
 *
 * DESIGN NOTES � why these bars look the way they do:
 *
 *  1. SKEWED PARALLELOGRAMS, not rectangles. A 12px shear costs nothing and
 *     instantly stops the HUD reading as programmer-art. Everything is drawn
 *     as sf::ConvexShape quads so the skew is free.
 *
 *  2. SEGMENTED FILLS. Ticks cut into the bar every N units. Continuous bars
 *     are hard to read at a glance � segments let you count remaining chunks
 *     in peripheral vision without looking directly at the HUD.
 *
 *  3. DAMAGE GHOST. The health bar keeps a second, slower bar behind the real
 *     one that drains to catch up over ~0.4s. This is the single highest-value
 *     HUD trick there is: it tells you HOW MUCH you just lost, not merely that
 *     you lost something.
 *
 *  4. THRESHOLD PIPS. The heat bar marks the overheat point and the vent
 *     unlock point. A resource with invisible thresholds feels arbitrary.
 *
 *  5. STATE-DRIVEN COLOUR. Heat uses the same cyan->orange->white ramp as the
 *     ship's nose glow, so the bar and the ship tell the same story with the
 *     same vocabulary.
 *
 * Drawn in screen space � SystemManager must set the default view first.
 *
 * @author Oleg Ivakhiv
 * @version 1.0
 */

#pragma once

#include "ISystem.hpp"
#include "utils/LuaConfig.hpp"
#include "core/EntityManager.hpp"
#include "utils/UiPalette.hpp"
#include "utils/LevelGen.hpp"
#include <SFML/Graphics.hpp>
#include <cmath>
#include <algorithm>
#include <cstdio>

class HudSystem : public ISystem {
public:
    void init(const SystemContext& ctx) override {
        m_em = ctx.em;
        m_window = ctx.drawTarget();
        m_lua = ctx.lua;
        m_playerEntityId = ctx.playerEntityId;
        m_level = ctx.level;
        m_time = 0.f;
        m_ghostHp = -1.f;
        m_displayScrap = 0.f;
        m_lastScrap = -1;
        m_gainAccum = 0;
        m_gainTimer = 0.f;
        m_scrapPulse = 0.f;
        m_qteOpen = 0.f;
    }

    /// Fonts are owned by game.cpp; pass one in after init().
    void setFont(const sf::Font* font) { m_font = font; }
    const sf::Font* font() const { return m_font; }

    /// Where each widget was drawn last frame, in screen px. The doctrine
    /// scenes (utils/DoctrineStage) point their callouts at the real bars
    /// with this, so a HUD layout change moves the callouts with it.
    struct Layout {
        sf::FloatRect hull, poise, energy, rift, heat, scrap;
        bool hasPoise = false;
    };
    const Layout& layout() const { return m_layout; }

    void update(float dt) override {
        if (!m_em || !m_window) return;

        size_t idx = m_em->getEntityIndex(m_playerEntityId);
        if (idx == (size_t)-1) return;

        m_time += dt;

        const auto& hp = m_em->healths[idx];
        const auto& ps = m_em->players[idx];

        // ---- Damage ghost: snaps up, drains down slowly ----
        if (m_ghostHp < 0.f) m_ghostHp = hp.currentHp;
        if (hp.currentHp > m_ghostHp) m_ghostHp = hp.currentHp;
        else m_ghostHp += (hp.currentHp - m_ghostHp) * (1.f - std::exp(-4.5f * dt));

        // ---- Scrap counts up rather than snapping, and every gain is shown
        //      as a "+N" that keeps adding while cubes keep arriving ----
        const int bal = m_em->scrap;
        if (m_lastScrap < 0 || bal < m_lastScrap) {          // first frame, or spent
            m_lastScrap = bal;
            m_displayScrap = static_cast<float>(bal);
        }
        else if (bal > m_lastScrap) {
            m_gainAccum += bal - m_lastScrap;
            m_gainTimer = 1.4f;
            m_scrapPulse = 1.f;
            m_lastScrap = bal;
        }
        m_displayScrap += (static_cast<float>(bal) - m_displayScrap) * (1.f - std::exp(-9.f * dt));
        m_scrapPulse = std::max(0.f, m_scrapPulse - dt * 4.f);
        if (m_gainTimer > 0.f) { m_gainTimer -= dt; if (m_gainTimer <= 0.f) m_gainAccum = 0; }

        const float x = 26.f;
        float y = 26.f;

        // ================================================================
        // HEALTH
        // ================================================================
        const float hpRatio = clamp01(hp.currentHp / std::max(1.f, hp.maxHp));
        const float ghostRatio = clamp01(m_ghostHp / std::max(1.f, hp.maxHp));

        sf::Color hpCol = (hpRatio < 0.25f)
            ? pulse(sf::Color(255, 60, 60), sf::Color(255, 160, 160), 8.f)
            : sf::Color(235, 55, 70);

        m_layout.hull = { { x, y }, { 272.f, 22.f } };
        // Void corruption (6.8b): the bar keeps its full length; the max hull
        // the Void has eaten is the purple, cracked end on the right.
        const float corrupt = std::clamp(ps.corruption, 0.f, 0.6f);
        const float liveW = 260.f * (1.f - corrupt);
        drawBar(x, y, liveW, 22.f, hpRatio, hpCol,
            /*ghost*/ ghostRatio, sf::Color(150, 40, 45, 190),
            /*segment*/ 25.f / std::max(1.f, hp.maxHp),
            /*iframe*/ hp.invulTimer > 0.f);
        if (corrupt > 0.002f) drawCorruption(x + liveW, y, 260.f - liveW, 22.f);
        // 7.3: the Grudge Engine's held damage sits ON the hull it will take:
        // a pulsing pink-violet stretch, motes rising off it.
        if ((ps.fx & fx::GRUDGE) && ps.grudgeHeld > 0.5f) drawGrudge(x, y, liveW, hpRatio, ps.grudgeHeld / std::max(1.f, hp.maxHp), dt);
        // 7.3: the deflector is a half-height bar over the hull bar's top half.
        if (ps.gear.shieldKind != 0 && ps.gear.shieldCap > 0.f) drawShieldOverlay(x, y, liveW, ps, dt);
        else m_lastShield = -1.f;
        y += 30.f;

        // ---- Poise: thin amber strip under the hull bar, only if the class has any ----
        // White when it just absorbed a hit, red when it just broke. Reading it
        // is the whole skill of a heavy: "can I eat this one?"
        m_layout.hasPoise = ps.poiseMax > 0.f;
        if (ps.poiseMax > 0.f) {
            m_layout.poise = { { x, y - 3.f }, { 265.f, 5.f } };
            const float pr = clamp01(ps.poise / ps.poiseMax);
            sf::Color pc = (ps.poiseBreakFlash > 0.f) ? pulse(sf::Color(255, 60, 40), sf::Color(255, 180, 160), 14.f)
                : (ps.poiseHitFlash > 0.f) ? sf::Color(255, 245, 220)
                : sf::Color(255, 185, 40);
            // 7.3: segmented, a little stud at the front: it reads as armour you wear down
            quad(x, y - 3.f, 260.f, 5.f, sf::Color(30, 24, 14, 220), 5.f);
            quad(x, y - 3.f, 260.f * pr, 5.f, pc, 5.f);
            for (int k = 1; k < 10; ++k) quad(x + 26.f * k, y - 3.f, 2.f, 5.f, sf::Color(30, 24, 14, 230), 5.f);
            quad(x - 9.f, y - 4.f, 6.f, 7.f, pc, 3.f);
            y += 8.f;
        }

        // ================================================================
        // ENERGY DRIVE
        // ================================================================
        const float enRatio = clamp01(ps.energyDrive / std::max(1.f, ps.maxEnergyDrive));

        sf::Color enCol = (ps.overheatTimer > 0.f)
            ? pulse(sf::Color(255, 69, 0), sf::Color(255, 150, 60), 12.f)
            : sf::Color(0, 191, 255);

        // Written every frame by InputSystem, class-scaled for refit ships.
        const float dashCost = ps.dashEnergyCost;
        const float costRatio = clamp01(dashCost / std::max(1.f, ps.maxEnergyDrive));

        m_layout.energy = { { x, y }, { 272.f, 13.f } };
        drawBar(x, y, 260.f, 13.f, enRatio, enCol,
            -1.f, sf::Color::Transparent,
            20.f / std::max(1.f, ps.maxEnergyDrive), false);

        if (enRatio > costRatio) {
            drawCostMarker(x, y, 260.f, 13.f, enRatio - costRatio);
        }
        // Static Hoard (6.8b): the banked charge is an overcharge laid over the
        // bar from its right end, pale and shimmering (hoard 40 = 40 % of a
        // 100-energy bar).
        if ((ps.fx & fx::STATIC_HOARD) && ps.hoard > 0.2f) {
            const float hw = 260.f * clamp01(ps.hoard / std::max(1.f, ps.maxEnergyDrive));
            const float f = 0.5f + 0.5f * std::sin(m_time * 6.f);
            const float hx = x + 260.f - hw;
            quad(hx, y, hw, 13.f, sf::Color(225, 252, 255, static_cast<uint8_t>(120 + 70 * f)));
            for (float t = hx + 6.f; t < hx + hw - 2.f; t += 9.f)          // fine hatching reads as "charge"
                quad(t, y, 2.f, 13.f, sf::Color(90, 220, 255, 150), 8.f);
            quad(hx - 1.f, y - 2.f, 2.f, 17.f, sf::Color(240, 255, 255, 230), 12.f);   // where the bank starts
        }

        // ---- Perfect dodge verdict: beside the bar the refund lands in ----
        // In the player's own dodge paint; a chain shows its count.
        if (ps.dodgeVerdictFlash > 0.f && m_font) {
            const float a = clamp01(ps.dodgeVerdictFlash / 0.9f);
            const float bar = clamp01(a * 1.6f);
            quad(x, y, 260.f * enRatio, 13.f, sf::Color(255, 255, 255, static_cast<uint8_t>(110 * bar)), 12.f);
            char vb[48];
            const char* what = ps.dodgeVerdictBash ? "PERFECT SHOULDER BASH" : "PERFECT DODGE";
            if (ps.dodgeChain > 1) std::snprintf(vb, sizeof(vb), "%s x%d", what, ps.dodgeChain);
            else                   std::snprintf(vb, sizeof(vb), "%s", what);
            const sf::Color pc = ps.livery.paint.dodge;
            // In a run the belt sits right of the bars, so the verdict goes past it.
            const float vx = (m_level && m_level->active) ? 830.f : x + 282.f;
            ui::label(*m_window, m_font, vx, y - 3.f, vb, 15,
                ui::alpha(sf::Color(pc.r, pc.g, pc.b), a));
        }
        y += 20.f;

        y += 2.f;

        // ================================================================
        // WEAPON HEAT / VENT QTE � unified widget
        // ================================================================
        // The gauge stays in the corner at its normal size. The vent QTE
        // itself pops out in the MIDDLE of the screen, under the ship, where
        // the eyes already are mid-fight -- no glance away to the corner.
        const float qteT = ps.qteActive ? 1.f : 0.f;
        m_qteOpen += (qteT - m_qteOpen) * (1.f - std::exp(-11.f * dt));

        const float bw = 260.f, bh = 13.f;
        m_layout.heat = { { x - 3.f, y - 3.f }, { bw + 6.f, bh + 6.f } };
        drawHeatWidget(x, y, bw, bh, ps, false);
        y += bh + 10.f;

        // ---- 7.3: the Heavy meter, under heat: charge while it charges,
        //      the cooldown filling after, a pulse when it's ready ----
        drawHeavyMeter(x, y, ps);
        y += 16.f;
        m_em->players[idx].heavyChargeU = -1.f;   // writers set it again next frame

        // ---- 7.3: Bloodrage, a Rakshari-styled bar of four stages ----
        if (ps.fx & fx::BLOODRAGE) { drawRage(x, y, ps); y += 24.f; }
        y += 2.f;

        {
            const sf::Vector2f vs = m_window->getView().getSize();
            const float qw = 300.f + 40.f * m_qteOpen, qh = 16.f + 12.f * m_qteOpen;
            const float qx = vs.x * 0.5f - qw * 0.5f, qy = vs.y * 0.5f + 110.f;
            if (m_qteOpen > 0.03f && ps.qteActive) drawHeatWidget(qx, qy, qw, qh, ps, true);
            else if (ps.qteResultFlash > 0.f && m_font) drawVentVerdict(vs.x * 0.5f, qy, ps);
        }

        // ================================================================
        // SCRAP
        // ================================================================
        m_layout.scrap = { { x, y }, { 140.f, 34.f } };
        drawScrap(x, y);   // repair kits moved to the belt (InventorySystem::drawHud)
        y += 42.f;

        // ================================================================
        // MODE: CRUISE / HUNT
        // ================================================================
        // Only in a run: the Doctrine's shadow worlds have no CruiseSystem.
        if (m_level && m_level->active) drawMode(x, y, ps);
        tickBits(dt);   // 7.3: HUD sparks, scrap and motes
    }

private:
    // ========================================================================
    // DRAWING HELPERS (legacy skew quads)
    // ========================================================================

    void quad(float px, float py, float w, float h, sf::Color c, float skew = 12.f) const {
        sf::ConvexShape s(4);
        s.setPoint(0, { px + skew,     py });
        s.setPoint(1, { px + skew + w, py });
        s.setPoint(2, { px + w,        py + h });
        s.setPoint(3, { px,            py + h });
        s.setFillColor(c);
        m_window->draw(s);
    }

    // ========================================================================
    // 7.3: SHIELD OVERLAY, BULWARK, GRUDGE, HEAVY METER, RAGE
    // ========================================================================
    struct Bit { sf::Vector2f p, v; sf::Color c; float t, life, s, g; };
    std::vector<Bit> m_bits;          ///< HUD-only sparks, scrap and motes
    float m_lastShield = -1.f;
    float m_weldFlash = 0.f;

    static float frand(float a, float b) { return a + (b - a) * (std::rand() % 1000) / 1000.f; }

    void tickBits(float dt) {
        for (size_t i = m_bits.size(); i-- > 0;) {
            Bit& b = m_bits[i];
            b.t += dt;
            if (b.t >= b.life) { m_bits[i] = m_bits.back(); m_bits.pop_back(); continue; }
            b.v.y += b.g * dt;
            b.p += b.v * dt;
            const float a = 1.f - b.t / b.life;
            sf::Color c = b.c; c.a = static_cast<uint8_t>(c.a * a);
            quad(b.p.x, b.p.y, b.s, b.s, c, 0.f);
        }
    }

    void drawShieldOverlay(float x, float y, float w, const PlayerComponent& ps, float dt) {
        const float sr = clamp01(ps.shield / ps.gear.shieldCap);
        const bool bulwark = ps.gear.shieldKind == 2;
        const float h = 11.f;                            // the top half of the 22 px hull bar
        const float sw = w * sr;
        // weld sparks when the Bulwark takes scrap; scrap falling off when it breaks
        if (m_lastShield >= 0.f) {
            if (bulwark && ps.shield > m_lastShield + 0.01f) {
                m_weldFlash = 0.25f;
                for (int k = 0; k < 7; ++k)
                    m_bits.push_back({ { x + sw + 10.f, y + frand(0.f, h) }, { frand(-60.f, 90.f), frand(-120.f, -20.f) }, k % 2 ? sf::Color(255, 214, 0) : sf::Color(255, 246, 200), 0.f, 0.3f, 2.f, 260.f });
            }
            if (ps.shield <= 0.f && m_lastShield > 0.f) {
                const float lw = w * clamp01(m_lastShield / ps.gear.shieldCap);
                for (int k = 0; k < (bulwark ? 18 : 12); ++k) {
                    const sf::Color c = bulwark ? (k % 3 ? sf::Color(156, 74, 38) : sf::Color(125, 140, 162)) : sf::Color(140, 240, 255);
                    m_bits.push_back({ { x + 10.f + frand(0.f, lw), y + frand(0.f, h) }, { frand(-50.f, 50.f), frand(-90.f, 10.f) }, c, 0.f, frand(0.5f, 0.9f), bulwark ? frand(3.f, 5.f) : 2.f, 420.f });
                }
            }
        }
        m_lastShield = ps.shield;
        if (m_weldFlash > 0.f) m_weldFlash -= dt;
        if (!bulwark) {
            // faded cyan, half see-through: the hull and the corruption stay readable
            sf::Color c(90, 220, 255, 120);
            if (ps.shieldDelayT > 0.f && sr < 0.999f) c.a = 80;
            if (ps.shieldHitFlash > 0.f) c = sf::Color(235, 252, 255, 190);
            if (sr > 0.001f) {
                quad(x, y, sw, h, c);
                quad(x, y, sw, 2.f, sf::Color(184, 248, 255, 200), 12.f);
            }
        }
        else if (sr > 0.001f) {
            // welded scrap: rust and steel plates, dark seams, rivets
            for (float px = 0.f; px < sw; px += 22.f) {
                const float pw = std::min(22.f, sw - px);
                const int k = static_cast<int>(px / 22.f);
                const sf::Color pc = (k % 3 == 1) ? sf::Color(110, 120, 136, 215) : sf::Color(150, 72, 40, 215);
                quad(x + px, y, pw, h, pc);
                quad(x + px, y, pw, 2.f, sf::Color(200, 120, 80, 180), 12.f);
                quad(x + px + pw - 1.f, y, 2.f, h, sf::Color(40, 20, 14, 230), 12.f);
                quad(x + px + 4.f + 12.f * (1.f - 0.5f), y + 4.f, 2.f, 2.f, sf::Color(230, 221, 200, 220), 0.f);
            }
            if (m_weldFlash > 0.f)
                quad(x + sw - 6.f, y - 1.f, 8.f, h + 2.f, sf::Color(255, 230, 150, static_cast<uint8_t>(230 * m_weldFlash / 0.25f)));
        }
        if (ps.shield <= 0.f && (ps.shieldBreakT > 0.f || ps.shieldBreakFlash > 0.f)) {
            const float f = 0.5f + 0.5f * std::sin(m_time * 14.f);
            quad(x, y, w, 2.f, sf::Color(255, 60, 40, static_cast<uint8_t>(80 + 120 * f)), 12.f);
        }
        if (m_font) {
            char sb[24];
            std::snprintf(sb, sizeof sb, "%.0f", std::ceil(ps.shield));
            const sf::Color lc = ps.shield <= 0.f ? sf::Color(255, 110, 90) : bulwark ? sf::Color(214, 150, 92) : sf::Color(120, 225, 255);
            ui::label(*m_window, m_font, x + 284.f, y - 2.f, sb, 11, lc);
        }
    }

    void drawGrudge(float x, float y, float w, float hpRatio, float heldFrac, float dt) {
        const float x1 = w * hpRatio, x0 = w * std::max(0.f, hpRatio - heldFrac);
        if (x1 - x0 < 1.f) return;
        const float f = 0.5f + 0.5f * std::sin(m_time * 7.f);
        quad(x + x0, y, x1 - x0, 22.f, sf::Color(static_cast<uint8_t>(190 + 50 * f), 70, static_cast<uint8_t>(170 + 60 * f), 235));
        quad(x + x0, y, x1 - x0, 6.f, sf::Color(255, 170, 230, 170));
        if (std::rand() % 3 == 0)
            m_bits.push_back({ { x + frand(x0, x1) + 8.f, y + frand(4.f, 18.f) }, { frand(-10.f, 10.f), frand(-50.f, -20.f) }, std::rand() % 2 ? sf::Color(236, 72, 153) : sf::Color(180, 108, 255), 0.f, 0.7f, 2.f, 0.f });
        (void)dt;
    }

    void drawHeavyMeter(float x, float y, const PlayerComponent& ps) {
        const float w = 260.f, h = 7.f;
        m_layout.rift = { { x, y }, { 264.f, h } };
        quad(x - 2.f, y - 2.f, w + 4.f, h + 4.f, sf::Color(14, 10, 22, 230), 6.f);
        const bool charging = ps.heavyChargeU >= 0.f;
        float fillU;
        sf::Color fc;
        if (charging) {
            fillU = ps.heavyChargeU;
            fc = fillU >= 0.999f ? pulse(sf::Color(235, 220, 255), sf::Color(190, 140, 255), 18.f) : sf::Color(190, 120, 255);
        }
        else {
            const float cdMax = std::max(0.001f, ps.riftCooldownMax);
            fillU = (ps.riftCooldown > 0.f) ? clamp01(1.f - ps.riftCooldown / cdMax) : 1.f;
            fc = fillU >= 1.f ? pulse(sf::Color(150, 85, 235), sf::Color(205, 160, 255), 3.f) : sf::Color(80, 46, 120);
        }
        quad(x, y, w * fillU, h, fc, 6.f);
        quad(x, y, w * fillU, 2.f, sf::Color(232, 216, 255, charging ? 220 : 120), 6.f);
        for (int k = 1; k < 10; ++k) quad(x + 26.f * k, y, 2.f, h, sf::Color(14, 10, 22, 220), 6.f);
        if (charging) quad(x + w * fillU - 2.f, y - 3.f, 4.f, h + 6.f, sf::Color(255, 255, 255, 230), 6.f);
        if (m_font) {
            const char* word = charging ? "CHARGING" : (fillU >= 1.f ? "HEAVY READY" : "HEAVY");
            ui::label(*m_window, m_font, x + 272.f, y - 4.f, word, 10, charging ? sf::Color(232, 216, 255) : fillU >= 1.f ? sf::Color(205, 160, 255) : sf::Color(120, 100, 150));
        }
    }

    /// Rakshari style: a rust frame with bone spikes, four blood-red stages.
    void drawRage(float x, float y, const PlayerComponent& ps) {
        const float w = 260.f, h = 10.f;
        const float r = clamp01(ps.rage / 100.f);
        const int stage = static_cast<int>(ps.rage / 25.f);
        for (int k = 0; k < 9; ++k) {                                        // bone spikes along the top
            sf::ConvexShape t(3);
            const float sx = x + 12.f + k * 31.f;
            t.setPoint(0, { sx, y - 1.f });
            t.setPoint(1, { sx + 9.f, y - 10.f });   // raked back, like a tusk
            t.setPoint(2, { sx + 11.f, y - 1.f });
            t.setFillColor(sf::Color(230, 221, 200));
            m_window->draw(t);
        }
        quad(x - 3.f, y - 2.f, w + 6.f, h + 4.f, sf::Color(122, 42, 32, 240), 8.f);
        quad(x - 1.f, y, w + 2.f, h, sf::Color(30, 10, 8, 240), 8.f);
        const float f = 0.5f + 0.5f * std::sin(m_time * (4.f + 3.f * stage));
        for (int s = 0; s < 4; ++s) {
            const float sx = x + s * (w / 4.f) + 1.f, sw = w / 4.f - 4.f;
            const float u = clamp01(r * 4.f - s);
            if (u <= 0.f) continue;
            const sf::Color c = (s < stage) ? sf::Color(static_cast<uint8_t>(210 + 45 * f), 40, 30) : sf::Color(180, 40, 30);
            quad(sx, y, sw * u, h, c, 8.f);
            quad(sx, y, sw * u, 3.f, sf::Color(255, 140, 120, 180), 8.f);
        }
        if (m_font) {
            static const char* roman[] = { "0", "I", "II", "III", "IV" };
            char b[32];
            std::snprintf(b, sizeof b, "RAGE %s", roman[std::clamp(stage, 0, 4)]);
            ui::label(*m_window, m_font, x + 272.f, y - 3.f, b, 11, stage > 0 ? sf::Color(255, 90, 70) : sf::Color(230, 221, 200));
        }
    }

    void drawBar(float px, float py, float w, float h,
        float ratio, sf::Color fill,
        float ghostRatio, sf::Color ghostCol,
        float segmentStep, bool flashFrame) const
    {
        quad(px - 3.f, py - 3.f, w + 6.f, h + 6.f, sf::Color(15, 18, 26, 220));
        quad(px, py, w, h, sf::Color(38, 44, 58, 235));

        if (ghostRatio > 0.f && ghostRatio > ratio) {
            quad(px, py, w * ghostRatio, h, ghostCol);
        }

        if (ratio > 0.001f) {
            quad(px, py, w * ratio, h, fill);
            sf::Color hi = fill;
            hi.r = static_cast<uint8_t>(std::min(255, hi.r + 60));
            hi.g = static_cast<uint8_t>(std::min(255, hi.g + 60));
            hi.b = static_cast<uint8_t>(std::min(255, hi.b + 60));
            hi.a = 150;
            quad(px, py, w * ratio, h * 0.34f, hi);
        }

        if (segmentStep > 0.001f) {
            for (float t = segmentStep; t < 0.999f; t += segmentStep) {
                quad(px + w * t, py, 2.f, h, sf::Color(12, 14, 20, 200), 12.f);
            }
        }

        if (flashFrame) {
            const float f = 0.5f + 0.5f * std::sin(m_time * 30.f);
            quad(px, py, w, h, sf::Color(255, 255, 255,
                static_cast<uint8_t>(60 * f)));
        }
    }

    /// The corrupted end of the hull bar (6.8b): purple, a blackish rim, black cracks.
    void drawCorruption(float px, float py, float w, float h) const {
        quad(px - 1.f, py - 3.f, w + 4.f, h + 6.f, sf::Color(8, 4, 12, 240));          // blackish outline
        const float f = 0.5f + 0.5f * std::sin(m_time * 2.2f);
        quad(px + 1.f, py, w, h, sf::Color(static_cast<uint8_t>(96 + 22 * f), 34, static_cast<uint8_t>(150 + 30 * f), 240));
        quad(px + 1.f, py, w, h * 0.3f, sf::Color(170, 110, 230, 90));
        // Cracks: fixed jagged lines (seeded by position along the bar, so they don't crawl).
        sf::VertexArray cr(sf::PrimitiveType::Lines);
        const sf::Color k(6, 2, 10, 235);
        for (float cx = 6.f; cx < w - 2.f; cx += 17.f) {
            const float seed = std::sin((px + cx) * 12.9898f) * 43758.5453f;
            const float r = seed - std::floor(seed);
            float lx = px + cx + 12.f;   // follows the bar's skew at the top
            float ly = py;
            const int steps = 3;
            for (int s = 1; s <= steps; ++s) {
                const float ny = py + h * s / steps;
                const float nx = px + cx + 12.f * (1.f - static_cast<float>(s) / steps) + ((s & 1) ? 4.f : -3.f) * (0.5f + r);
                cr.append({ { lx, ly }, k });
                cr.append({ { nx, ny }, k });
                if (s == 2 && r > 0.45f) {   // a branch
                    cr.append({ { nx, ny }, k });
                    cr.append({ { nx + 6.f, ny - h * 0.2f }, k });
                }
                lx = nx; ly = ny;
            }
        }
        m_window->draw(cr);
    }

    void drawPip(float px, float py, float w, float h, float t, sf::Color c) const {
        quad(px + w * clamp01(t) - 1.f, py - 3.f, 2.5f, h + 6.f, c, 12.f);
    }

    void drawCostMarker(float px, float py, float w, float h, float t) const {
        quad(px + w * clamp01(t) - 1.f, py - 2.f, 2.f, h + 4.f,
            sf::Color(255, 255, 255, 130), 12.f);
    }

    // ========================================================================
    // HEAT GAUGE / VENT QTE (unified)
    // ========================================================================
    /// "PERFECT VENT" / "VENT OK" / "VENT MISSED", centred where the QTE was.
    void drawVentVerdict(float cx, float y, const PlayerComponent& ps) {
        const float a = clamp01(ps.qteResultFlash / 0.55f);
        const char* txt = (ps.qteResult == 1) ? "PERFECT VENT"
            : (ps.qteResult == 2) ? "VENT OK"
            : "VENT MISSED";
        const sf::Color col = (ps.qteResult == 1) ? ui::AMBER_HOT
            : (ps.qteResult == 2) ? ui::BLUE_COOL
            : ui::TEXT_DIM;
        ui::label(*m_window, m_font, cx - ui::labelWidth(m_font, txt, 16) * 0.5f, y, txt, 16,
            ui::alpha(col, a * 255.f));
    }

    /// `popout` = the centre-screen QTE; false = the corner gauge, which
    /// stays a plain (frozen) heat bar while the QTE runs.
    void drawHeatWidget(float x, float y, float w, float h,
        const PlayerComponent& ps, bool popout) {
        const float heatRatio = clamp01(ps.weaponHeat /
            std::max(1.f, ps.maxWeaponHeat));

        // ---- Chassis ----
        ui::panel(*m_window, x - 3.f, y - 3.f, w + 6.f, h + 6.f, ui::PANEL_BG);
        ui::brackets(*m_window, x - 3.f, y - 3.f, w + 6.f, h + 6.f,
            ps.qteActive ? ui::CYAN_MID : ui::CYAN_LOW);

        if (!ps.qteActive || !popout) {
            // ---- Normal gauge ----
            const sf::Color hot = ps.weaponOverheated
                ? pulse(ui::HAZARD, sf::Color(255, 200, 170), 16.f)
                : ui::mix(ui::CYAN, ui::HAZARD, heatRatio);

            ui::segBar(*m_window, x, y, w, h, heatRatio, 20,
                hot, ui::alpha(ui::CYAN_LOW, 0.35f));

            // Vent-unlock threshold
            // Threshold scales with class capacity exactly as WeaponSystem's
            // does, so the ratio is capacity-independent: raw Lua / raw Lua.
            const float unlockAt = wcfg("heat_unlock_threshold", 30.f)
                / std::max(1.f, wcfg("max_weapon_heat", 100.f));
            ui::vline(*m_window, x + unlockAt * w, y - 2.f, h + 4.f, ui::CYAN_MID);

            // ---- Overdrive readout ----
            if (ps.overdriveTimer > 0.f) {
                const float od = clamp01(ps.overdriveTimer /
                    std::max(0.01f, wcfgLua("overdrive_duration", 4.f)));
                ui::fill(*m_window, x, y + h + 3.f, w * od, 2.f,
                    pulse(ui::AMBER_HOT, ui::AMBER, 13.f));
                ui::label(*m_window, m_font, x, y + h + 7.f,
                    "COOLANT LOCK", 12, ui::alpha(ui::AMBER_HOT, 0.92f));
            }

            // While the QTE runs mid-screen, the corner gauge says so.
            if (ps.qteActive && m_font)
                ui::label(*m_window, m_font, x + w + 12.f, y - 2.f, "VENTING", 12,
                    pulse(ui::CYAN, ui::CYAN_MID, 7.f));
            return;
        }

        // ================================================================
        // QTE MODE
        // ================================================================

        // Track
        ui::fill(*m_window, x, y, w, h, ui::alpha(ui::CYAN_LOW, 0.30f));

        // Frozen heat (still visible at full)
        ui::fill(*m_window, x, y, w, h, ui::alpha(ui::HAZARD, 0.18f));

        // ---- Zones (nested: amber inside blue) ----
        auto zone = [&](float half, sf::Color c, float inset) {
            const float zx = x + (ps.qteGoodCenter - half) * w;
            ui::fill(*m_window, zx, y + inset, half * 2.f * w, h - inset * 2.f, c);
            };
        zone(ps.qteGoodHalf, ui::alpha(ui::BLUE_COOL, 0.55f), 1.f);
        zone(ps.qtePerfectHalf, ui::alpha(ui::AMBER_HOT, 0.95f), 1.f);

        // Tick marks above/below the amber zone
        const float ax = x + ps.qteGoodCenter * w;
        ui::vline(*m_window, ax, y - 5.f, 4.f, ui::AMBER_HOT);
        ui::vline(*m_window, ax, y + h + 1.f, 4.f, ui::AMBER_HOT);

        // ---- Marker ----
        const float mx = x + ps.qtePos * w;
        ui::fill(*m_window, mx - 1.f, y - 4.f, 2.f, h + 8.f, sf::Color(245, 250, 255));
        ui::fill(*m_window, mx - ps.qteDir * 13.f, y + h * 0.35f, 13.f, h * 0.3f,
            ui::alpha(sf::Color(200, 235, 255), 0.28f));

        // ---- Timeout (converging from both ends) ----
        const float tR = clamp01(ps.qteTimeout /
            std::max(0.01f, wcfgLua("qte_timeout", 2.4f)));
        const float gone = (1.f - tR) * w * 0.5f;
        ui::fill(*m_window, x, y + h + 3.f, gone, 2.f, ui::alpha(ui::HAZARD, 0.85f));
        ui::fill(*m_window, x + w - gone, y + h + 3.f, gone, 2.f,
            ui::alpha(ui::HAZARD, 0.85f));

        // ---- Prompt ----
        ui::label(*m_window, m_font, x, y - 19.f, "COOLANT VENT", 13,
            pulse(ui::CYAN, ui::CYAN_MID, 7.f));
        ui::label(*m_window, m_font, x + w - 34.f, y - 19.f, "[E]", 13, ui::AMBER);

        if (ps.qteStreak > 0) {
            ui::label(*m_window, m_font, x + w - 96.f, y - 19.f,
                "SYNC X" + std::to_string(ps.qteStreak), 12,
                ui::alpha(ui::AMBER_HOT, 0.9f));
        }

        // ---- Scanlines for QTE state ----
        ui::scanlines(*m_window, x, y, w, h, 26, 3.f);
    }

    // ========================================================================
    // HELPERS
    // ========================================================================

    static float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

    sf::Color pulse(sf::Color a, sf::Color b, float speed) const {
        const float f = 0.5f + 0.5f * std::sin(m_time * speed);
        return sf::Color(
            static_cast<uint8_t>(a.r + (b.r - a.r) * f),
            static_cast<uint8_t>(a.g + (b.g - a.g) * f),
            static_cast<uint8_t>(a.b + (b.b - a.b) * f));
    }

    static sf::Color heatRamp(float t) {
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
            static_cast<uint8_t>(b));
    }

    /// Lua `weapon` table, cached per config epoch (see LuaConfig.hpp).
    luacfg::Table m_cfgWeapon{ "weapon" };
    float wcfg(const char* key, float def) const {
        return m_cfgWeapon.get(m_lua, key, def);
    }

    float wcfgLua(const char* key, float fallback) const {
        if (!m_lua) return fallback;
        return (*m_lua)[key].get_or(fallback);
    }

    // ========================================================================
    // MEMBERS
    // ========================================================================
    EntityManager* m_em = nullptr;
    sf::RenderTarget* m_window = nullptr;   ///< ctx.drawTarget(): the window, or a hidden world's texture
    Layout m_layout;
    sol::state* m_lua = nullptr;
    const sf::Font* m_font = nullptr;
    uint32_t m_playerEntityId = 0;

    float m_time = 0.f;
    float m_ghostHp = -1.f;
    float m_displayScrap = 0.f;   ///< Counts up toward the real balance
    int   m_lastScrap = -1;       ///< Balance last frame; -1 = not seen yet
    int   m_gainAccum = 0;        ///< "+N" being shown
    float m_gainTimer = 0.f;      ///< How long the "+N" stays up
    float m_scrapPulse = 0.f;     ///< 1 on a pickup, decays: the icon kicks

    /**
     * @brief Scrap balance: the same amber cube the field drops, then the
     *        number, then a "+N" while pickups are landing.
     *
     * The icon IS the pickup, drawn the same way, so the player connects the
     * cubes they are flying through with the number going up without being
     * told. It kicks on every pickup; the "+N" sums a whole burst into one
     * figure instead of flickering through +3 +2 +4.
     */
    void drawScrap(float x, float y) {
        const float k = m_scrapPulse;
        const float cx = x + 14.f, cy = y + 17.f;
        const float half = 8.f + 3.f * k;
        const float rot = (18.f + 25.f * k) * 3.14159f / 180.f;
        const float cs = std::cos(rot), sn = std::sin(rot);
        const auto square = [&](float h, sf::Color c) {
            sf::ConvexShape q(4);
            q.setPoint(0, { cx + (-cs + sn) * h, cy + (-sn - cs) * h });
            q.setPoint(1, { cx + (cs + sn) * h,  cy + (sn - cs) * h });
            q.setPoint(2, { cx + (cs - sn) * h,  cy + (sn + cs) * h });
            q.setPoint(3, { cx + (-cs - sn) * h, cy + (-sn + cs) * h });
            q.setFillColor(c);
            m_window->draw(q);
            };
        square(half + 1.6f, sf::Color(255, 244, 214));
        square(half, sf::Color(255, static_cast<uint8_t>(170 + 60 * k), static_cast<uint8_t>(110 * k)));

        if (!m_font) return;
        sf::Text num(*m_font);
        num.setCharacterSize(28);
        num.setString(std::to_string(static_cast<int>(m_displayScrap + 0.5f)));
        num.setPosition({ x + 34.f, y });
        sf::Text shadow = num;
        shadow.setFillColor(sf::Color(0, 0, 0, 170));
        shadow.setPosition({ x + 36.f, y + 2.f });
        m_window->draw(shadow);
        num.setFillColor(sf::Color(255, 225, 120));
        m_window->draw(num);

        if (m_gainAccum > 0 && m_gainTimer > 0.f) {
            const float a = std::clamp(m_gainTimer / 0.5f, 0.f, 1.f);
            sf::Text plus(*m_font);
            plus.setCharacterSize(18);
            plus.setString("+" + std::to_string(m_gainAccum));
            plus.setPosition({ x + 42.f + num.getLocalBounds().size.x, y + 7.f });
            plus.setFillColor(sf::Color(255, 190, 70, static_cast<uint8_t>(255 * a)));
            m_window->draw(plus);
        }
    }
    float m_qteOpen = 0.f;          // 0..1 smooth expansion of QTE widget
    levelgen::LevelState* m_level = nullptr;

    /**
     * @brief The exploration tag under the scrap counter.
     *
     * CRUISE (cyan, fills while it fades back in) when nothing is on you;
     * HUNT (red, pulsing) when something is; HUNT in grey with the reason
     * when the sub-zone itself forbids cruising.
     */
    void drawMode(float x, float y, const PlayerComponent& ps) {
        if (!m_font) return;
        const bool cruise = ps.cruise > 0.f;
        const float w = 112.f, h = 18.f;
        sf::Color edge, fill, text;
        const char* word;
        if (cruise) {
            word = "CRUISE";
            edge = sf::Color(70, 230, 210);
            fill = sf::Color(10, 46, 44, 210);
            text = sf::Color(170, 255, 240);
        }
        else if (ps.cruiseBlocked && ps.huntedBy == 0) {
            word = "HUNT";
            edge = sf::Color(120, 120, 128);
            fill = sf::Color(24, 24, 28, 200);
            text = sf::Color(170, 170, 178);
        }
        else {
            word = "HUNT";
            edge = pulse(sf::Color(255, 60, 60), sf::Color(255, 150, 140), 5.f);
            fill = sf::Color(52, 10, 12, 220);
            text = sf::Color(255, 205, 200);
        }
        quad(x - 2.f, y - 2.f, w + 4.f, h + 4.f, edge, 8.f);
        quad(x, y, w, h, fill, 8.f);
        if (cruise && ps.cruise < 1.f)   // fading back in: the tag fills
            quad(x, y + h - 4.f, w * ps.cruise, 4.f, sf::Color(edge.r, edge.g, edge.b, 200), 4.f);
        ui::label(*m_window, m_font, x + 16.f, y - 1.f, word, 15, text);
        if (!cruise && ps.cruiseBlocked && ps.huntedBy == 0)
            ui::label(*m_window, m_font, x + w + 16.f, y + 1.f, "DENSE FIELD", 11, sf::Color(150, 150, 158));
    }
};