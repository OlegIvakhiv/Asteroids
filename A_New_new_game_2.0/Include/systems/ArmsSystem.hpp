/**
 * @file ArmsSystem.hpp
 * @brief The Primary weapons loot puts on LMB (stage 6.5).
 *
 * WeaponSystem still owns the stock Plasma Repeater, the Rift Bolt, heat and
 * the vent. When the active Primary loadout holds anything else
 * (PlayerComponent::primaryStock == false, written by InventorySystem), its
 * plasma section stands down and this system fires instead. It shares
 * WeaponSystem's heat funnel (addHeat: overdrive still means no heat),
 * recoil yaw and muzzles (friend access), so every gun obeys the same rules:
 *
 *   - It fires from every Primary barrel, cycling, with today's plasma
 *     formulas: interval x kit.fireIntervalScale, energy x shotEnergyScale,
 *     heat x shotHeatScale. Continuous weapons (flame, beam) fire ONE stream
 *     from the middle of the guns with damage x sqrt(barrels).
 *   - Gear: Cogitator rigs (PRIMARY DAMAGE, fire rate, projectile speed),
 *     weapon energy cuts, CRUISE's cheap shots. Rarity scales the damage.
 *   - The same gates as plasma: repair kit, swap, stagger, parry whiff,
 *     overheat, a shared spinal mount busy with the Rift.
 *
 * ============================================================================
 * THE KINDS (`weapon = { kind = ... }` in items.lua)
 * ============================================================================
 *   bullet   one round per shot (Twin Autocannon, Breacher Slug, Scrapcannon).
 *            Real Box2D bullets: DamageSystem settles the hit, the stun and
 *            the knockback exactly as for plasma. Scrapcannon: +10 % per 100
 *            scrap carried (cap +60 %).
 *   pellets  a fan (Flak Scatter, Gutter Flak). Gutter Flak charges while LMB
 *            is held and fires on release; charged pellets hit harder, fly
 *            further and RICOCHET once (to the nearest other target).
 *   seeker   a rocket that locks the awake enemy nearest the aim line at
 *            launch, accelerates and steers; it always goes off, on contact
 *            or fuse: contact damage + a blast.
 *   arc      a crescent wave (no body): passes through everything, hits each
 *            ship or rock once.
 *   chain    instant lightning to the target nearest the aim line, jumping
 *            to more targets at jump_falloff each. Never jumps to a dormant
 *            hull: a wreck that draws lightning would give an ambush away.
 *   flame    a held stream: damage ticks in a cone, burn stacks with
 *            exposure, magma rocks go off like under any damage.
 *   beam     a held beam to the first thing on the line; its damage ramps
 *            from dps to dps_max over `ramp` seconds on ONE target and resets
 *            when it slips off.
 *   needle   sticky needles: each bursts after burst_delay; tear_count of
 *            them in one hull at once open a Void tear (area damage). The
 *            Void's drawback waits for the Void system.
 *
 * Hits that don't go through a Box2D bullet (arc, chain, flame, beam, blasts,
 * bursts, burn) use strike(): the same rules as a bullet -- a charging ram
 * shrugs it off with sparks, everyone else takes it, flashes and is provoked.
 * HP only; DamageSystem's death pass does the rest (scrap, loot, codex).
 *
 * @author Oleg Ivakhiv
 * @version 1.0 (stage 6.5)
 */

#pragma once

#include "ISystem.hpp"
#include "core/EntityManager.hpp"
#include "core/EntityFactory.hpp"
#include "systems/WeaponSystem.hpp"
#include "systems/CruiseSystem.hpp"
#include "utils/Inventory.hpp"
#include "utils/InputRegistry.hpp"
#include <sol/sol.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

class ArmsSystem : public ISystem {
public:
    void init(const SystemContext& ctx) override {
        m_em = ctx.em;
        m_ef = ctx.ef;
        m_worldId = ctx.worldId;
        m_playerEntityId = ctx.playerEntityId;
        m_lua = ctx.lua;
        m_window = ctx.window;
        clear();
    }

    void setRefs(inv::Inventory* inv, WeaponSystem* ws) { m_inv = inv; m_ws = ws; }

    /// A restart or a rift jump: nothing in flight survives it.
    void clear() {
        m_tracked.clear();
        m_waves.clear();
        m_bolts.clear();
        m_needles.clear();
        m_beam = BeamDraw{};
        m_beamTarget = 0;
        m_beamRamp = 0.f;
        m_flameTick = 0.f;
        m_charge = 0.f;
        m_charging = false;
        m_specDef = -2;
        m_specAge = 0.f;
        m_deny = 0.f;
        m_rails.clear();
        m_limpets.clear();
        m_barbs.clear();
        m_hook = Hook{};
        m_grab = Grab{};
        m_pulseCharging = false;
        m_railCharging = false;
        m_hDef = -2;
        m_rmbWas = true;
        m_rmbHeld = 0.f;
    }

    void update(float dt) override {
        if (!m_em || !m_lua || !m_ef || !m_ws) return;
        if (dt <= 0.f) return;
        m_time += dt;
        m_beam.on = false;
        m_flameDraw.on = false;
        if (m_deny > 0.f) m_deny -= dt;

        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        updateTracked(dt);
        updateWaves(dt);
        updateNeedles(dt);
        tickBurn(dt);
        updateBolts(dt, pi);

        updateRails(dt);
        updateLimpets(dt);
        updateBarbs();
        tickHurled(dt);
        updateHook(dt, pi);
        updateGrab(dt, pi);

        if (pi == (size_t)-1 || pi >= m_em->players.size()) {
            m_charging = false; m_charge = 0.f; m_railCharging = false;
            releaseGrapple(false); dropGrab();
            return;
        }
        auto& ps = m_em->players[pi];
        m_fxDmg = ps.fxDmgMul;
        heavyUpdate(dt, pi, ps);
        if (ps.primaryStock) { m_charging = false; m_charge = 0.f; m_beamRamp = 0.f; m_beamTarget = 0; return; }
        m_specAge += dt;
        if (ps.primaryDef != m_specDef || m_specAge > 0.5f) loadSpec(ps.primaryDef);   // F5 tuning shows within half a second
        if (m_spec.kind == K_NONE) return;
        m_rangeK = ps.primaryScale2 * ps.gear.rangeMul;   // 6.8: fixed ranges (chain, flame, beam)
        firePrimary(dt, pi, ps);
    }

    /// World space, after the ships: waves, lightning, the beam, stuck needles.
    void draw() {
        if (!m_window || !m_em) return;
        sf::VertexArray va(sf::PrimitiveType::Triangles);
        sf::VertexArray glow(sf::PrimitiveType::Triangles);
        const TransformComponent* dtf = playerTf();   // 7.2: where the guns are NOW

        // ---- Arc waves (7.2): an orb leaves the gun and opens into a
        // crescent of shimmering electricity: a soft rim, a bright core and
        // two crackling strands that re-jitter every frame. ----
        for (const Wave& w : m_waves) {
            const float u = std::clamp(w.age / std::max(0.01f, w.life), 0.f, 1.f);
            const float fade = u < 0.75f ? 1.f : 1.f - (u - 0.75f) / 0.25f;
            const float open = std::clamp(w.age / std::max(0.01f, w.orbT), 0.f, 1.f);
            const sf::Vector2f side(-w.dir.y, w.dir.x);
            const float half = w.width * 0.5f;
            // The orb: strongest at the muzzle, gone once the arc is open.
            if (open < 1.f) {
                const float o = 1.f - open;
                const float flick = 0.8f + 0.2f * std::sin(m_time * 90.f + w.seed);
                disc(glow, w.pos, (w.orbW * 1.3f + 6.f) * flick, ui(w.col, 150.f * o));
                disc(va, w.pos, w.orbW * 0.45f * flick + 1.f, ui(sf::Color(245, 252, 255), 255.f * o));
                for (int c = 0; c < 3; ++c) {   // crackles round it
                    const float a = rnd(0.f, 6.2832f);
                    const sf::Vector2f e = w.pos + sf::Vector2f(std::cos(a), std::sin(a)) * (w.orbW * rnd(0.6f, 1.1f));
                    line(va, w.pos, e, 1.2f, ui(sf::Color(225, 245, 255), 220.f * o));
                }
            }
            const int N = 18;
            const float shimmer = 0.75f + 0.25f * std::sin(m_time * 47.f + w.seed);
            const float jit = 2.5f + 3.5f * open;
            sf::Vector2f prev, prevA, prevB;
            for (int k = 0; k <= N; ++k) {
                const float s = -1.f + 2.f * k / N;
                const sf::Vector2f p = w.pos + side * (s * half) - w.dir * (s * s * half * 0.45f);
                const float edge = 1.f - std::fabs(s);
                // Strands: jagged, fresh every frame, pinned at the tips.
                const float pin = std::sqrt(std::max(0.f, edge));
                const sf::Vector2f pa = p + w.dir * (rnd(-jit, jit) * pin) + side * (rnd(-1.f, 1.f) * pin);
                const sf::Vector2f pb = p - w.dir * (rnd(0.5f, 1.f) * jit * 1.6f * pin) + w.dir * (rnd(-jit, jit) * 0.6f * pin);
                if (k > 0) {
                    const float thick = (2.f + 5.f * pin) * (0.35f + 0.65f * open);
                    line(glow, prev, p, thick * 3.f, ui(w.col, 75.f * fade * shimmer));
                    line(va, prev, p, thick * 0.75f, ui(sf::Color(235, 250, 255), 225.f * fade * shimmer));
                    line(glow, prevA, pa, 1.6f, ui(sf::Color(200, 235, 255), 200.f * fade * open));
                    line(va, prevB, pb, 1.1f, ui(w.col, 190.f * fade * open));
                }
                prev = p; prevA = pa; prevB = pb;
            }
        }

        // ---- Lightning (7.2): jagged, re-shaped every frame; a miss tapers ----
        for (Bolt& b : m_bolts) {
            if (b.anchored && dtf) {   // 7.2: the gun end follows the ship to this very frame
                const sf::Vector2f shift = toWorld(*dtf, b.aLocal) - b.a;
                const size_t n = b.pts.size();
                for (size_t k = 0; k < n; ++k)
                    b.pts[k] += shift * (b.miss ? 1.f : 1.f - static_cast<float>(k) / std::max<size_t>(1, n - 1));
                for (auto& fk : b.forks) for (auto& q : fk) q += shift * (b.miss ? 1.f : 0.5f);
                b.a += shift;
                if (b.miss) b.b += shift;
            }
            const float a = std::clamp(b.t / b.t0, 0.f, 1.f);
            const float flick = (std::rand() % 5 == 0) ? 0.55f : 1.f;
            const size_t n = b.pts.size();
            for (size_t k = 1; k < n; ++k) {
                const float u = static_cast<float>(k) / static_cast<float>(n - 1);
                const float taper = b.miss ? std::pow(1.f - u, 0.8f) : 1.f;
                const float fa = b.miss ? (1.f - 0.6f * u) : 1.f;
                line(glow, b.pts[k - 1], b.pts[k], 10.f * taper + 1.f, ui(sf::Color(110, 170, 255), 95.f * a * fa * flick));
                line(va, b.pts[k - 1], b.pts[k], 2.6f * taper + 0.3f, ui(sf::Color(235, 245, 255), 255.f * a * fa * flick));
            }
            for (const auto& fk : b.forks)
                for (size_t k = 1; k < fk.size(); ++k) {
                    const float tp = 1.f - static_cast<float>(k) / fk.size();
                    line(glow, fk[k - 1], fk[k], 5.f * tp + 1.f, ui(sf::Color(110, 170, 255), 70.f * a));
                    line(va, fk[k - 1], fk[k], 1.4f * tp + 0.3f, ui(sf::Color(220, 235, 255), 220.f * a * tp));
                }
            if (b.anchored) disc(glow, b.a, 9.f * a * flick + 3.f, ui(sf::Color(150, 200, 255), 170.f * a));
        }

        // ---- The beam: rim, then a core that thickens as it ramps ----
        if (m_beam.on && dtf) {   // 7.2: re-pinned to the guns
            m_beam.a = toWorld(*dtf, m_beam.aL);
            m_beam.focal = toWorld(*dtf, m_beam.focalL);
            if (m_beam.tipL) m_beam.b = toWorld(*dtf, m_beam.bL);
            for (size_t g = 0; g < m_beam.barrels.size() && g < m_beam.barrelsL.size(); ++g)
                m_beam.barrels[g] = toWorld(*dtf, m_beam.barrelsL[g]);
        }
        if (m_beam.on) {
            const float r = m_beam.ramp;
            const float flick = 0.85f + 0.15f * std::sin(m_time * 60.f);
            if (m_beam.barrels.empty()) {
                line(glow, m_beam.a, m_beam.b, (m_beam.w * 3.f + 10.f * r) * flick, ui(m_beam.col, 80.f + 60.f * r));
                line(va, m_beam.a, m_beam.b, m_beam.w * (0.7f + 0.8f * r), ui(sf::Color(250, 252, 255), 245.f));
            }
            else {
                // The lens (7.2): thin beams in, a hot focal point, one beam out.
                const float thin = 0.45f + 0.25f / std::sqrt(static_cast<float>(m_beam.barrels.size()));
                for (const sf::Vector2f& g : m_beam.barrels) {
                    line(glow, g, m_beam.focal, (m_beam.w * 1.8f + 4.f * r) * flick, ui(m_beam.col, 60.f + 40.f * r));
                    line(va, g, m_beam.focal, m_beam.w * thin * (0.7f + 0.5f * r), ui(sf::Color(245, 250, 255), 230.f));
                }
                const float pulse = 0.8f + 0.2f * std::sin(m_time * 75.f);
                disc(glow, m_beam.focal, (m_beam.w * 1.6f + 6.f + 6.f * r) * pulse, ui(m_beam.col, 170.f));
                disc(va, m_beam.focal, (m_beam.w * 0.6f + 1.5f) * pulse, sf::Color(255, 255, 255, 250));
                line(glow, m_beam.focal, m_beam.b, (m_beam.w * 3.f + 10.f * r) * flick, ui(m_beam.col, 80.f + 60.f * r));
                line(va, m_beam.focal, m_beam.b, m_beam.w * (0.7f + 0.8f * r), ui(sf::Color(250, 252, 255), 245.f));
            }
        }

        // ---- The flame: a flickering cone of additive heat under the embers ----
        for (size_t fs = 0; m_flameDraw.on && fs < std::max<size_t>(1, m_flameDraw.from.size()); ++fs) {
            const bool per = !m_flameDraw.from.empty() && dtf;
            const sf::Vector2f o = per ? toWorld(*dtf, m_flameDraw.from[fs]) : m_flameDraw.a;
            const sf::Vector2f d = per ? rot(m_flameDraw.dirs[fs], dtf->rotation) : m_flameDraw.dir;
            const sf::Vector2f side(-d.y, d.x);
            const float reach = m_flameDraw.reach;
            const int layers = 3;
            for (int L = 0; L < layers; ++L) {
                const float k = 1.f - 0.28f * L;
                const float len = reach * k * (0.92f + 0.08f * std::sin(m_time * 37.f + L));
                const float half = std::tan(m_flameDraw.cone * 0.5f * 3.14159f / 180.f) * len * (0.9f + 0.1f * L)
                    * (m_flameDraw.from.size() > 1 ? 0.7f : 1.f);
                const sf::Color c = L == 0 ? sf::Color(255, 90, 30, 70) : L == 1 ? sf::Color(255, 160, 60, 90) : sf::Color(255, 236, 170, 120);
                const int segs = 6;
                for (int s = 0; s < segs; ++s) {
                    const float u0 = -1.f + 2.f * s / segs, u1 = -1.f + 2.f * (s + 1) / segs;
                    const float w0 = 1.f - 0.25f * u0 * u0, w1 = 1.f - 0.25f * u1 * u1;
                    const sf::Vector2f p0 = o + d * (len * w0) + side * (half * u0);
                    const sf::Vector2f p1 = o + d * (len * w1) + side * (half * u1);
                    sf::Color tip = c; tip.a = static_cast<std::uint8_t>(c.a * 0.25f);
                    glow.append(sf::Vertex{ o, c }); glow.append(sf::Vertex{ p0, tip }); glow.append(sf::Vertex{ p1, tip });
                }
            }
        }

        // ---- Needles stuck in hulls: violet spikes that pulse before they go ----
        for (const Needle& n : m_needles) {
            const size_t j = m_em->getEntityIndex(n.target);
            if (j == (size_t)-1 || j >= m_em->transforms.size()) continue;
            const auto& t = m_em->transforms[j];
            const float rr = t.rotation * 3.14159f / 180.f;
            const float c = std::cos(rr), s = std::sin(rr);
            const sf::Vector2f p = t.position + sf::Vector2f(n.off.x * c - n.off.y * s, n.off.x * s + n.off.y * c);
            const sf::Vector2f d(n.dir.x * c - n.dir.y * s, n.dir.x * s + n.dir.y * c);
            const float pulse = 0.5f + 0.5f * std::sin(m_time * (10.f + 30.f * n.t / std::max(0.1f, m_spec.burstDelay)));
            line(glow, p - d * 4.f, p + d * 9.f, 6.f, ui(sf::Color(170, 80, 255), 90.f + 90.f * pulse));
            line(va, p - d * 4.f, p + d * 9.f, 1.6f, ui(sf::Color(240, 215, 255), 240.f));
        }

        drawHeavies(va, glow);

        sf::RenderStates add;
        add.blendMode = sf::BlendAdd;
        m_window->draw(glow, add);
        m_window->draw(va);
    }

private:
    // ========================================================================
    // THE WEAPON SPEC (items.lua -> weapon)
    // ========================================================================
    enum Kind { K_NONE, K_BULLET, K_PELLETS, K_SEEKER, K_ARC, K_CHAIN, K_FLAME, K_BEAM, K_NEEDLE };
    struct Spec {
        Kind kind = K_NONE;
        std::string look;
        float damage = 10.f, interval = 0.2f, energy = 3.f, heat = 3.f, speed = 800.f, life = 1.f;
        float spread = 0.f, knockback = 20.f, stun = 0.f, recoil = -1.f;
        int   pellets = 1;
        float cone = 0.f;
        float blastR = 0.f, blastD = 0.f, topSpeed = 0.f, turn = 0.f, lockRange = 900.f, lockCone = 60.f;
        float width = 100.f;
        float range = 400.f, aimCone = 35.f;
        int   jumps = 0;
        float jumpFalloff = 0.7f, jumpRange = 160.f;
        float dps = 0.f, dpsMax = 0.f, ramp = 3.f, heatPerS = 0.f, energyPerS = 0.f, tick = 0.1f;
        float burnDps = 0.f, burnTime = 0.f;
        int   burnStacks = 1;
        float burst = 0.f, burstDelay = 1.f, tearDamage = 0.f, tearRadius = 0.f;
        int   tearCount = 5;
        float scrapBonus = 0.f, scrapCap = 0.f;
        float charge = 0.f, chargeDamage = 0.f, chargeRange = 0.f;
        int   ricochet = 0;
        float ricochetDamage = 0.3f;    ///< 7.2: a ricochet's share of the pellet's damage
        // 6.8
        bool  noYaw = false;            ///< the kick never turns the nose (Breacher)
        bool  autoCharge = false;       ///< Gutter Flak: hold = charged shots on repeat, tap = plain
        float chargedHeat = -1.f;       ///< heat of a charged shot (-1 = heat)
        float widthEnd = -1.f;          ///< Arc: the crescent widens to this as it flies
        float orbTime = 0.12f, orbWidth = 14.f;   ///< 7.2 Arc: it leaves the gun as an orb this wide, this long
        float rampGrace = 0.f, rampDecay = 0.f, rampDecayStep = 0.25f, magnet = 0.f;   ///< Cutter
        float focus = 70.f;             ///< 7.2 Cutter: the lens's focal point, px ahead of the guns
    };

    void loadSpec(int def) {
        m_specDef = def;
        m_specAge = 0.f;
        m_spec = Spec{};
        const inv::ItemDef* d = (m_inv && m_inv->cat) ? m_inv->cat->get(def) : nullptr;
        if (!d) return;
        sol::optional<sol::table> items = (*m_lua)["items"];
        if (!items) return;
        sol::optional<sol::table> it = (*items)[d->key];
        if (!it) return;
        sol::optional<sol::table> wo = (*it)["weapon"];
        if (!wo) return;
        const sol::table& w = *wo;
        const auto f = [&](const char* k, float v) { return w[k].get_or(v); };
        const auto n = [&](const char* k, int v) { return w[k].get_or(v); };
        const std::string k = w["kind"].get_or(std::string());
        Spec s;
        s.kind = k == "bullet" ? K_BULLET : k == "pellets" ? K_PELLETS : k == "seeker" ? K_SEEKER
            : k == "arc" ? K_ARC : k == "chain" ? K_CHAIN : k == "flame" ? K_FLAME
            : k == "beam" ? K_BEAM : k == "needle" ? K_NEEDLE : K_NONE;
        s.look = w["look"].get_or(std::string());
        s.damage = f("damage", 10.f);       s.interval = std::max(0.03f, f("interval", 0.2f));
        s.energy = f("energy", 3.f);        s.heat = f("heat", 3.f);
        s.speed = f("speed", 800.f);        s.life = f("life", 1.f);
        s.spread = f("spread", 0.f);        s.knockback = f("knockback", 20.f);
        s.stun = f("stun", 0.f);            s.recoil = f("recoil", -1.f);
        s.pellets = std::clamp(n("pellets", 1), 1, 24);
        s.cone = f("cone", 0.f);
        s.blastR = f("blast_radius", 0.f);  s.blastD = f("blast_damage", 0.f);
        s.topSpeed = f("top_speed", s.speed); s.turn = f("turn", 200.f);
        s.lockRange = f("lock_range", 900.f); s.lockCone = f("lock_cone", 60.f);
        s.width = f("width", 100.f);
        s.range = f("range", 400.f);        s.aimCone = f("aim_cone", 35.f);
        s.jumps = std::clamp(n("jumps", 0), 0, 8);
        s.jumpFalloff = f("jump_falloff", 0.7f); s.jumpRange = f("jump_range", 160.f);
        s.dps = f("dps", 0.f);              s.dpsMax = f("dps_max", s.dps);
        s.ramp = std::max(0.1f, f("ramp", 3.f));
        s.heatPerS = f("heat_per_s", 0.f);  s.energyPerS = f("energy_per_s", 0.f);
        s.tick = std::max(0.03f, f("tick", 0.1f));
        s.burnDps = f("burn_dps", 0.f);     s.burnTime = f("burn_time", 0.f);
        s.burnStacks = std::clamp(n("burn_stacks", 1), 1, 10);
        s.burst = f("burst", 0.f);          s.burstDelay = std::max(0.05f, f("burst_delay", 1.f));
        s.tearCount = std::clamp(n("tear_count", 5), 2, 20);
        s.tearDamage = f("tear_damage", 0.f); s.tearRadius = f("tear_radius", 0.f);
        s.scrapBonus = f("scrap_bonus", 0.f); s.scrapCap = f("scrap_cap", 0.f);
        s.charge = f("charge", 0.f);        s.chargeDamage = f("charge_damage", 0.f);
        s.chargeRange = f("charge_range", 0.f);
        s.ricochet = std::clamp(n("ricochet", 0), 0, 3);
        s.ricochetDamage = f("ricochet_damage", 0.3f);
        s.noYaw = w["no_yaw"].get_or(false);
        s.autoCharge = w["auto_charge"].get_or(false);
        s.chargedHeat = f("charged_heat", -1.f);
        s.widthEnd = f("width_end", -1.f);
        s.orbTime = std::max(0.01f, f("orb_time", 0.12f)); s.orbWidth = f("orb_width", 14.f);
        s.rampGrace = f("ramp_grace", 0.f);  s.rampDecay = f("ramp_decay", 0.f);
        s.rampDecayStep = std::max(0.05f, f("ramp_decay_step", 0.25f)); s.magnet = f("magnet", 0.f);
        s.focus = f("focus", 70.f);
        m_spec = s;
    }

    // ========================================================================
    // FIRING
    // ========================================================================
    void firePrimary(float dt, size_t pi, PlayerComponent& ps) {
        const auto& tf = m_em->transforms[pi];
        sol::table binds = (*m_lua)["key_bindings"];
        const bool held = InputRegistry::isPressed(binds["fire"].get_or(std::string("MouseLeft")))
            && !ps.repairing && ps.swapTimer <= 0.f
            && ps.staggerTimer <= 0.f && ps.staggerRecoverTimer <= 0.f;

        const ship::KitProfile& kit = ps.kit;
        const bool refit = kit.valid && kit.gunCount > 0;
        const bool riftShared = !refit || kit.riftShared;
        const bool blocked = ps.parryWhiffRecovery || ps.weaponOverheated
            || (ps.heavyStock && riftShared && (ps.riftCharging || ps.riftBoltInFlight));
        const float cruiseK = CruiseSystem::shotCost(*m_lua, ps.cruise);
        const GearMods& g = ps.gear;
        const int barrels = refit ? std::max(1, kit.primaryCount) : 1;

        // ---- Held streams ----
        if (m_spec.kind == K_FLAME || m_spec.kind == K_BEAM) {
            const float eCost = m_spec.energyPerS * cruiseK * g.shotEnergyMul * dt;
            const bool on = held && !blocked && ps.energyDrive >= eCost;
            if (!on) {
                beamDecay(dt);   // 6.8: the ramp decays, it doesn't reset
                m_flameTick = 0.f;
                if (held && ps.weaponOverheated) deny(tf);
                return;
            }
            ps.energyDrive = std::max(0.f, ps.energyDrive - eCost);
            ps.primarySpent += eCost;   // 6.9 energy rule
            m_ws->addHeat(ps, m_spec.heatPerS * cruiseK * dt, tf.position);
            const float k = std::sqrt(static_cast<float>(barrels)) * ps.primaryScale * g.plasmaDmgMul;
            sf::Vector2f origin, dir;
            centreMuzzle(ps, tf, origin, dir);
            {   // 6.8: the flame inherits the ship's velocity (the stream doesn't trail behind)
                const b2Vec2 v = b2Body_GetLinearVelocity(m_em->physics[pi].bodyId);
                m_shipVel = { v.x * SCALE, v.y * SCALE };
            }
            barrelMuzzles(ps, tf, m_barrels);   // 7.2: a stream from every gun
            if (m_spec.kind == K_FLAME) flame(dt, origin, dir, k);
            else beam(dt, origin, dir, k, ps);
            return;
        }

        const float energy = m_spec.energy * (refit ? kit.shotEnergyScale : 1.f) * cruiseK * g.shotEnergyMul;
        const bool ready = !blocked && ps.shootTimer <= 0.f && ps.energyDrive >= energy;

        // ---- Gutter Flak (6.8): a TAP fires a plain blast on release; HOLDING
        // charges and fires itself the moment the charge is full, again and
        // again. ----
        if (m_spec.charge > 0.f && m_spec.autoCharge) {
            if (held && ready) {
                m_charging = true;
                m_charge = std::min(m_spec.charge, m_charge + dt);
                chargeFx(ps, tf, m_charge / m_spec.charge);
                if (m_charge >= m_spec.charge - 0.001f) {
                    shoot(pi, ps, energy, cruiseK, true);
                    m_charge = 0.f;
                    m_autoChained = true;   // a release now fires nothing extra
                }
                return;
            }
            if (m_charging && !held && ready && !m_autoChained && m_charge > 0.f) shoot(pi, ps, energy, cruiseK, false);
            if (!held || blocked) { m_charging = false; m_charge = 0.f; m_autoChained = false; }
            if (held && ps.weaponOverheated) deny(tf);
            return;
        }
        // ---- Charged: hold to charge, fire on release ----
        if (m_spec.charge > 0.f) {
            if (held && ready) {
                m_charging = true;
                m_charge = std::min(m_spec.charge, m_charge + dt);
                chargeFx(ps, tf, m_charge / m_spec.charge);
                return;
            }
            if (m_charging && !held && ready) shoot(pi, ps, energy, cruiseK, m_charge >= m_spec.charge - 0.001f);
            if (!held || blocked) { m_charging = false; m_charge = 0.f; }
            if (held && ps.weaponOverheated) deny(tf);
            return;
        }

        if (held && ready) shoot(pi, ps, energy, cruiseK, false);
        else if (held && ps.weaponOverheated) deny(tf);
    }

    void shoot(size_t pi, PlayerComponent& ps, float energy, float cruiseK, bool charged) {
        const auto& tf = m_em->transforms[pi];
        const ship::KitProfile& kit = ps.kit;
        const bool refit = kit.valid && kit.gunCount > 0;
        const GearMods& g = ps.gear;

        sf::Vector2f pos, dir;
        float gunLocalX = 0.f, feel = 1.f;
        muzzle(ps, tf, pos, dir, gunLocalX, feel);

        ps.shootTimer = m_spec.interval * (refit ? kit.fireIntervalScale : 1.f)
            / std::max(0.1f, g.fireRateMul * ps.fxFireRateMul * ps.primaryScale2);
        ps.energyDrive = std::max(0.f, ps.energyDrive - energy);
        ps.primarySpent += energy;   // 6.9 energy rule
        const float heat = (charged && m_spec.chargedHeat >= 0.f) ? m_spec.chargedHeat : m_spec.heat;
        m_ws->addHeat(ps, heat * (refit ? kit.shotHeatScale : 1.f) * cruiseK, tf.position);

        const float dmg = m_spec.damage * ps.primaryScale * g.plasmaDmgMul;
        // Echo Cogitator (6.8b): every 6th shot of an Energy Primary (arc, chain) fires twice.
        bool echoNow = false;
        if ((ps.fx & fx::ECHO) && (m_spec.kind == K_ARC || m_spec.kind == K_CHAIN) && ++m_echoN >= 6) { m_echoN = 0; echoNow = true; }
        // 6.8: the tier's secondary scale and the Cogitator speed it up; the
        // round also leaves with the ship's forward speed. Range rigs stretch
        // its life.
        const float speed = m_spec.speed * g.projSpeedMul * ps.primaryScale2 + m_ws->inheritSpeed(pi, dir);
        // 7.2: ballistic rounds have no range (spawnBullet makes them endless).
        const float life = m_spec.life * g.rangeMul;
        float recoil = 1.f, trauma = 0.08f;
        sf::Color flash = sf::Color(255, 210, 120);
        const char* snd = nullptr;
        float sndGain = 0.6f, sndPitch = 1.f;

        switch (m_spec.kind) {
        case K_BULLET: {
            float d = dmg;
            if (m_spec.scrapBonus > 0.f)
                d *= 1.f + std::min(m_spec.scrapCap, m_spec.scrapBonus * static_cast<float>(m_em->scrap) / 100.f);
            const sf::Vector2f v = rot(dir, rnd(-m_spec.spread, m_spec.spread));
            spawnBullet(pos, v, speed, life, d, m_spec.knockback, m_spec.stun, m_spec.look, false);
            if (m_spec.look == "slug") { recoil = 4.f; trauma = 0.22f; snd = "barge.slug"; sndPitch = 1.2f; sndGain = 0.75f; }
            else if (m_spec.look == "molten") { recoil = 1.1f; trauma = 0.09f; snd = "raider.shot"; sndPitch = 1.1f; flash = sf::Color(255, 150, 60); }
            else { recoil = 0.45f; trauma = 0.05f; snd = "wardog.fire"; sndPitch = 1.15f; sndGain = 0.5f; }
            break;
        }
        case K_PELLETS: {
            const float dk = charged ? 1.f + m_spec.chargeDamage : 1.f;
            for (int i = 0; i < m_spec.pellets; ++i) {
                const float a = -m_spec.cone * 0.5f + m_spec.cone * (i + 0.5f) / m_spec.pellets + rnd(-2.f, 2.f);
                const uint32_t id = spawnBullet(pos, rot(dir, a), speed * rnd(0.85f, 1.12f), life,
                    dmg * dk, m_spec.knockback, 0.f, m_spec.look, charged);
                // 7.2: EVERY charged pellet that lands bounces off, at random.
                if (charged && m_spec.ricochet > 0 && id) track(id, T_PELLET, dmg * dk * m_spec.ricochetDamage, m_spec.ricochet);
            }
            recoil = charged ? 3.6f : 2.2f;
            trauma = charged ? 0.26f : 0.16f;
            snd = "barge.shotgun.blast";
            sndPitch = charged ? 0.95f : 1.2f;
            sndGain = charged ? 0.9f : 0.7f;
            flash = charged ? sf::Color(255, 160, 70) : sf::Color(255, 220, 150);
            if (charged) m_em->spawnShockRing(pos, 6.f, 60.f, 0.18f, sf::Color(255, 150, 60), 3.f, 220.f);
            break;
        }
        case K_SEEKER: {
            const uint32_t id = spawnBullet(pos, dir, speed, life, dmg, m_spec.knockback, 0.f, "rocket", false);
            if (id) {
                Tracked& t = track(id, T_SEEKER, m_spec.blastD * ps.primaryScale * g.plasmaDmgMul, 0);
                t.target = lockTarget(tf.position, dir, m_spec.lockRange, m_spec.lockCone);
                t.speed = speed;
                t.radius = m_spec.blastR > 0.f ? m_spec.blastR : 70.f;
            }
            recoil = 1.2f;
            trauma = 0.08f;
            snd = "maniac.rocket.launch";
            sndPitch = 1.25f;
            sndGain = 0.55f;
            break;
        }
        case K_ARC: {
            Wave w;
            w.pos = pos + dir * 10.f;
            w.dir = dir;
            w.speed = speed;
            w.life = life;
            w.width = m_spec.width;
            w.width0 = m_spec.width;
            w.width1 = m_spec.widthEnd > 0.f ? m_spec.widthEnd : m_spec.width;
            w.dmg = dmg;
            w.knock = m_spec.knockback;
            w.col = ps.livery.paint.plasma;
            w.orbT = m_spec.orbTime;
            w.orbW = m_spec.orbWidth;
            w.seed = rnd(0.f, 100.f);
            w.pos = pos + dir * 4.f;   // 7.2: from the gun's mouth
            m_waves.push_back(w);
            // 7.2: every shot spits electric sparks off the muzzle.
            for (int n = 0; n < 12; ++n) {
                const sf::Vector2f d = rot(dir, rnd(-70.f, 70.f));
                m_em->particles.push_back({ pos, d * rnd(160.f, 480.f) + m_ws->inheritSpeed(pi, dir) * dir,
                    (std::rand() % 3) ? sf::Color(220, 240, 255, 240) : ui(w.col, 240.f), rnd(0.08f, 0.18f), 0.18f, rnd(1.5f, 3.f) });
            }
            if (echoNow) { Wave e = w; e.dir = rot(dir, 3.f); e.pos = pos + e.dir * 10.f; m_waves.push_back(e); }   // Echo Cogitator
            recoil = 1.4f;
            trauma = 0.10f;
            snd = "player.rift.fire";
            sndPitch = 1.7f;
            sndGain = 0.45f;
            flash = ps.livery.paint.plasma;
            break;
        }
        case K_CHAIN:
            chain(pos, dir, dmg);
            if (echoNow) chain(pos, rot(dir, 4.f), dmg);   // Echo Cogitator: a second bolt
            recoil = 0.6f;
            trauma = 0.07f;
            snd = "enemy.stun";
            sndPitch = 1.35f;
            sndGain = 0.7f;
            flash = sf::Color(180, 210, 255);
            break;
        case K_NEEDLE: {
            const uint32_t id = spawnBullet(pos, rot(dir, rnd(-1.5f, 1.5f)), speed, life, dmg, 4.f, 0.f, "needle", false);
            if (id) track(id, T_NEEDLE, m_spec.burst * ps.primaryScale * g.plasmaDmgMul, 0);
            recoil = 0.35f;
            trauma = 0.04f;
            snd = "player.plasma.fire";
            sndPitch = 1.7f;
            sndGain = 0.35f;
            flash = sf::Color(200, 120, 255);
            break;
        }
        default: break;
        }

        // ---- Kick and flash ----
        const float kick = m_ws->wcfg("shot_recoil_impulse", 3.0f) * (m_spec.recoil >= 0.f ? m_spec.recoil : recoil) * feel;
        b2Body_ApplyLinearImpulseToCenter(m_em->physics[pi].bodyId, { -dir.x * kick, -dir.y * kick }, true);
        if (refit && !m_spec.noYaw) m_ws->addRecoilYaw(ps, gunLocalX, kick);
        m_em->addTrauma(trauma * feel);
        for (int n = 0; n < 6; ++n) {
            const sf::Vector2f d = rot(dir, rnd(-35.f, 35.f));
            m_em->particles.push_back({ pos, d * rnd(150.f, 340.f), flash, rnd(0.06f, 0.12f), 0.12f, rnd(2.f, 3.5f) });
        }
        if (snd) m_em->sfx(snd, pos, sndGain, sndPitch * rnd(0.96f, 1.04f));
    }

    /// One round through EntityFactory: a real bullet, so DamageSystem, enemy
    /// dodges and the shoot-down of ordnance all treat it like plasma.
    uint32_t spawnBullet(sf::Vector2f pos, sf::Vector2f dir, float speed, float life, float dmg,
                         float knock, float stun, const std::string& look, bool hot) {
        const float ang = std::atan2(dir.y, dir.x) * 57.29578f + 90.f;
        const uint32_t id = m_ef->createBullet(*m_em, pos, dir * speed, ang, *m_lua, m_worldId);
        const size_t bi = m_em->getEntityIndex(id);
        if (bi == (size_t)-1 || bi >= m_em->bullets.size()) return 0;
        auto& b = m_em->bullets[bi];
        b.damage = dmg;
        b.knockback = knock;
        b.lifetime = life;
        b.stunOnHit = stun;
        b.armsRound = true;
        // 7.2: ballistic rounds (every look a gun fires; not needles, barbs or
        // rockets) have no range: they fly till they've left the screen.
        if (look == "tracer" || look == "slug" || look == "molten" || look == "pellet" || look == "scrap") {
            b.endless = 1;
            b.lifetime = std::max(life, 8.f);
        }
        auto& sh = m_em->renders[bi].shape;
        const auto pts = [&](std::initializer_list<sf::Vector2f> p) {
            sh.setPointCount(p.size());
            size_t i = 0;
            for (const auto& v : p) sh.setPoint(i++, v);
        };
        if (look == "tracer") {
            pts({ {0.f, -13.f}, {1.8f, -4.f}, {1.8f, 8.f}, {0.f, 11.f}, {-1.8f, 8.f}, {-1.8f, -4.f} });
            sh.setFillColor(sf::Color(255, 250, 220)); sh.setOutlineColor(sf::Color(255, 196, 90, 230)); sh.setOutlineThickness(1.3f);
        }
        else if (look == "slug") {
            pts({ {0.f, -11.f}, {3.6f, -5.f}, {3.6f, 9.f}, {-3.6f, 9.f}, {-3.6f, -5.f} });
            sh.setFillColor(sf::Color(250, 248, 236)); sh.setOutlineColor(sf::Color(255, 160, 70)); sh.setOutlineThickness(2.f);
            b.trail = 1;
        }
        else if (look == "molten") {
            pts({ {0.f, -8.f}, {4.6f, -4.6f}, {6.f, 0.f}, {4.2f, 5.f}, {0.f, 6.5f}, {-4.8f, 4.2f}, {-6.f, -0.5f}, {-4.f, -5.f} });
            sh.setFillColor(sf::Color(255, 190, 90)); sh.setOutlineColor(sf::Color(170, 56, 26)); sh.setOutlineThickness(1.8f);
            b.trail = 1;
        }
        else if (look == "pellet") {
            pts({ {0.f, -6.f}, {2.6f, -1.f}, {1.6f, 4.f}, {-1.6f, 4.f}, {-2.6f, -1.f} });
            sh.setFillColor(sf::Color(255, 246, 214)); sh.setOutlineColor(sf::Color(255, 178, 86, 230)); sh.setOutlineThickness(0.9f);
        }
        else if (look == "scrap") {
            pts({ {0.f, -5.f}, {4.f, -1.f}, {2.6f, 4.2f}, {-3.f, 3.6f}, {-4.f, -1.8f} });
            sh.setFillColor(hot ? sf::Color(255, 196, 96) : sf::Color(226, 186, 150));
            sh.setOutlineColor(hot ? sf::Color(220, 80, 30) : sf::Color(130, 80, 56)); sh.setOutlineThickness(1.f);
        }
        else if (look == "needle") {
            pts({ {0.f, -10.f}, {1.f, 0.f}, {0.f, 6.f}, {-1.f, 0.f} });
            sh.setFillColor(sf::Color(240, 214, 255)); sh.setOutlineColor(sf::Color(150, 70, 230, 220)); sh.setOutlineThickness(1.2f);
        }
        else if (look == "barb") {
            pts({ {0.f, -9.f}, {2.6f, -3.f}, {1.f, -3.f}, {1.4f, 7.f}, {-1.4f, 7.f}, {-1.f, -3.f}, {-2.6f, -3.f} });
            sh.setFillColor(sf::Color(214, 140, 96)); sh.setOutlineColor(sf::Color(110, 52, 30)); sh.setOutlineThickness(1.f);
        }
        else if (look == "rocket") {
            pts({ {0.f, -9.f}, {3.f, -3.f}, {3.f, 7.f}, {-3.f, 7.f}, {-3.f, -3.f} });
            sh.setFillColor(sf::Color(214, 220, 230)); sh.setOutlineColor(sf::Color(255, 150, 60)); sh.setOutlineThickness(1.5f);
        }
        sh.setOrigin({ 0.f, 0.f });
        return id;
    }

    // ========================================================================
    // TRACKED ROUNDS: seekers steer, charged pellets ricochet, needles stick
    // ========================================================================
    enum TrackType { T_SEEKER, T_PELLET, T_NEEDLE, T_BARB };
    struct Tracked {
        uint32_t id = 0;
        TrackType type = T_PELLET;
        sf::Vector2f pos, vel;
        float life = 0.f;
        float value = 0.f;      ///< seeker: blast damage; pellet: ricochet damage; needle: burst
        int   left = 0;         ///< ricochets left
        uint32_t target = 0;
        float speed = 0.f;
        float radius = 70.f;    ///< seeker blast radius
    };
    std::vector<Tracked> m_tracked;

    Tracked& track(uint32_t id, TrackType type, float value, int left) {
        Tracked t;
        t.id = id;
        t.type = type;
        t.value = value;
        t.left = left;
        const size_t bi = m_em->getEntityIndex(id);
        if (bi != (size_t)-1) {
            t.pos = m_em->transforms[bi].position;
            t.vel = m_em->transforms[bi].velocity;
            t.life = m_em->bullets[bi].lifetime;
        }
        m_tracked.push_back(t);
        return m_tracked.back();
    }

    void updateTracked(float dt) {
        for (size_t i = m_tracked.size(); i-- > 0;) {
            Tracked& t = m_tracked[i];
            const size_t bi = m_em->getEntityIndex(t.id);
            const bool alive = bi != (size_t)-1 && bi < m_em->bullets.size() && !m_em->bullets[bi].markedForDestroy
                && b2Body_IsValid(m_em->physics[bi].bodyId);
            if (alive) {
                const b2Vec2 v = b2Body_GetLinearVelocity(m_em->physics[bi].bodyId);
                t.vel = { v.x * SCALE, v.y * SCALE };
                t.pos = m_em->transforms[bi].position;
                t.life = m_em->bullets[bi].lifetime;
                if (t.type == T_SEEKER) steerSeeker(t, bi, dt);
                continue;
            }
            // Gone. WeaponSystem retires a round the frame it hits or expires,
            // so the life it still had says which: time left = it hit something.
            const bool hit = t.life > 0.06f;
            const sf::Vector2f at = t.pos + t.vel * dt;
            const Tracked done = t;
            m_tracked[i] = m_tracked.back();
            m_tracked.pop_back();
            if (done.type == T_SEEKER) blast(at, done.radius, done.value, sf::Color(255, 150, 60), 260.f, "maniac.rocket.blast");
            // 7.2: a pellet's round is endless, so its "time left" no longer
            // tells a hit from leaving the screen: something must be there.
            else if (done.type == T_PELLET && done.left > 0 && nearestTo(at, 24.f, 0) != (size_t)-1) ricochet(at, done);
            else if (done.type == T_NEEDLE && hit) stick(at, done);
            else if (done.type == T_BARB && hit) stickBarb(at, done);
        }
    }

    void steerSeeker(Tracked& t, size_t bi, float dt) {
        const b2BodyId body = m_em->physics[bi].bodyId;
        float sp = std::sqrt(t.vel.x * t.vel.x + t.vel.y * t.vel.y);
        sf::Vector2f dir = sp > 0.01f ? t.vel / sp : sf::Vector2f(0.f, -1.f);
        const float top = std::max(m_spec.topSpeed, m_spec.speed);
        sp = std::min(top, sp + (top - m_spec.speed) * 2.f * dt);

        // Lost the lock? Take the nearest awake enemy within 600 px of the rocket.
        size_t tj = t.target ? m_em->getEntityIndex(t.target) : (size_t)-1;
        if (tj == (size_t)-1 || tj >= m_em->healths.size() || m_em->healths[tj].currentHp <= 0.f) {
            t.target = lockTarget(t.pos, dir, 600.f, 180.f);
            tj = t.target ? m_em->getEntityIndex(t.target) : (size_t)-1;
        }
        if (tj != (size_t)-1) {
            sf::Vector2f to = m_em->transforms[tj].position - t.pos;
            const float tl = std::sqrt(to.x * to.x + to.y * to.y);
            if (tl > 1.f) {
                to /= tl;
                const float cross = dir.x * to.y - dir.y * to.x;
                const float dot = dir.x * to.x + dir.y * to.y;
                const float want = std::atan2(cross, dot) * 57.29578f;
                const float step = std::clamp(want, -m_spec.turn * dt, m_spec.turn * dt);
                dir = rot(dir, step);
            }
        }
        b2Body_SetLinearVelocity(body, { dir.x * sp / SCALE, dir.y * sp / SCALE });
        const float ang = std::atan2(dir.y, dir.x) + 1.5707963f;
        b2Body_SetTransform(body, b2Body_GetPosition(body), b2MakeRot(ang));
        m_em->transforms[bi].rotation = ang * 57.29578f;
        // Exhaust
        m_em->particles.push_back({ t.pos - dir * 8.f, -dir * rnd(60.f, 140.f) + sf::Vector2f(rnd(-30.f, 30.f), rnd(-30.f, 30.f)),
            sf::Color(255, static_cast<uint8_t>(rnd(130.f, 200.f)), 70, 220), 0.18f, 0.18f, rnd(2.f, 3.5f) });
    }

    /// Contact damage was the bullet's; this is the blast round it.
    void blast(sf::Vector2f at, float radius, float dmg, sf::Color col, float knock, const char* snd = nullptr) {
        forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
            const sf::Vector2f d = p - at;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > radius + r) return;
            const float fall = 1.f - std::clamp((dist - r) / std::max(1.f, radius), 0.f, 1.f);
            strike(j, dmg * (0.5f + 0.5f * fall), dist > 0.1f ? d / dist : sf::Vector2f(0.f, -1.f), knock * fall);
        });
        m_em->spawnExplosion(at, col, 16, 3.f);
        m_em->spawnShockRing(at, 6.f, radius, 0.26f, col, 4.f, 230.f);
        if (snd) m_em->sfx(snd, at, 0.55f, 1.25f);
        m_em->addTrauma(0.07f);
    }

    /// A charged Gutter Flak pellet hit something: it bounces off AT RANDOM
    /// (7.2, it used to aim at the next target), anywhere in the half turn
    /// facing away from what it hit, at a share of the pellet's damage.
    void ricochet(sf::Vector2f at, const Tracked& t) {
        const size_t hitJ = nearestTo(at, 30.f, 0);
        sf::Vector2f away;
        if (hitJ != (size_t)-1) away = at - m_em->transforms[hitJ].position;
        else {
            const float sp = std::sqrt(t.vel.x * t.vel.x + t.vel.y * t.vel.y);
            away = sp > 0.1f ? -t.vel / sp : sf::Vector2f(0.f, -1.f);
        }
        const float al = std::sqrt(away.x * away.x + away.y * away.y);
        away = al > 0.1f ? away / al : sf::Vector2f(0.f, -1.f);
        const sf::Vector2f dir = rot(away, rnd(-85.f, 85.f));
        const float sp = std::max(700.f, std::sqrt(t.vel.x * t.vel.x + t.vel.y * t.vel.y) * 0.85f);
        const uint32_t id = spawnBullet(at + dir * 8.f, dir, sp, 0.42f, t.value, m_spec.knockback * 0.6f, 0.f, "scrap", true);
        if (id && t.left > 1) track(id, T_PELLET, t.value * 0.8f, t.left - 1);
        // 6.8: the bounce has to read in a fight: a hot spark, a trail, a ring.
        if (id) {
            const size_t bi = m_em->getEntityIndex(id);
            if (bi != (size_t)-1 && bi < m_em->bullets.size()) m_em->bullets[bi].trail = 1;
        }
        m_em->spawnImpact(at, sf::Color(255, 190, 90), dir * 300.f);
        m_em->spawnShockRing(at, 3.f, 26.f, 0.16f, sf::Color(255, 170, 70), 2.5f, 240.f);
        for (int n = 0; n < 5; ++n)
            m_em->particles.push_back({ at, rot(dir, rnd(-25.f, 25.f)) * rnd(260.f, 520.f), sf::Color(255, 220, 140, 240), 0.14f, 0.14f, rnd(2.f, 3.f) });
    }

    // ========================================================================
    // VOID NEEDLER
    // ========================================================================
    struct Needle {
        uint32_t target = 0;
        sf::Vector2f off, dir;   ///< in the target's own frame
        float t = 0.f;
        float burst = 0.f;
    };
    std::vector<Needle> m_needles;

    void stick(sf::Vector2f at, const Tracked& t) {
        const size_t j = nearestTo(at, 26.f, 0);
        if (j == (size_t)-1) return;
        auto& hp = m_em->healths[j];
        if (hp.currentHp <= 0.f) return;
        const auto& tt = m_em->transforms[j];
        const float rr = -tt.rotation * 3.14159f / 180.f;
        const float c = std::cos(rr), s = std::sin(rr);
        const sf::Vector2f rel = at - tt.position;
        const float sp = std::sqrt(t.vel.x * t.vel.x + t.vel.y * t.vel.y);
        const sf::Vector2f vd = sp > 0.1f ? -t.vel / sp : sf::Vector2f(0.f, -1.f);
        Needle n;
        n.target = tt.entityId;
        n.off = { rel.x * c - rel.y * s, rel.x * s + rel.y * c };
        n.dir = { vd.x * c - vd.y * s, vd.x * s + vd.y * c };
        n.burst = t.value;
        m_needles.push_back(n);
        hp.needles = static_cast<std::uint8_t>(std::min(255, hp.needles + 1));
        if (hp.needles >= m_spec.tearCount) tear(j);
    }

    void updateNeedles(float dt) {
        for (size_t i = m_needles.size(); i-- > 0;) {
            Needle& n = m_needles[i];
            n.t += dt;
            const size_t j = m_em->getEntityIndex(n.target);
            const bool gone = j == (size_t)-1 || j >= m_em->healths.size() || m_em->healths[j].currentHp <= 0.f;
            if (!gone && n.t < m_spec.burstDelay) continue;
            if (!gone) {
                const sf::Vector2f p = m_em->transforms[j].position;
                strike(j, n.burst, sf::Vector2f(0.f, 0.f), 0.f, 0.f, true);
                m_em->spawnShockRing(p, 3.f, 26.f, 0.18f, sf::Color(190, 110, 255), 2.f, 220.f);
                m_em->spawnExplosion(p, sf::Color(180, 90, 255), 5, 1.6f);
                auto& hp = m_em->healths[j];
                if (hp.needles > 0) --hp.needles;
            }
            m_needles[i] = m_needles.back();
            m_needles.pop_back();
        }
    }

    /// Enough needles in one hull at once: the Void tears it open.
    void tear(size_t j) {
        const uint32_t id = m_em->transforms[j].entityId;
        const sf::Vector2f p = m_em->transforms[j].position;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        const float k = (pi != (size_t)-1 && pi < m_em->players.size())
            ? m_em->players[pi].primaryScale * m_em->players[pi].gear.plasmaDmgMul : 1.f;
        const float dmg = m_spec.tearDamage * k;
        for (size_t i = m_needles.size(); i-- > 0;)
            if (m_needles[i].target == id) { m_needles[i] = m_needles.back(); m_needles.pop_back(); }
        m_em->healths[j].needles = 0;
        strike(j, dmg, sf::Vector2f(0.f, 0.f), 0.f, 0.25f);
        forTargets([&](size_t o, BodyType, float r, const sf::Vector2f& q) {
            if (o == j) return;
            const sf::Vector2f d = q - p;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > m_spec.tearRadius + r) return;
            strike(o, dmg * 0.6f, dist > 0.1f ? d / dist : sf::Vector2f(0.f, -1.f), 200.f);
        });
        m_em->spawnShockRing(p, 10.f, m_spec.tearRadius, 0.36f, sf::Color(160, 60, 255), 6.f, 255.f);
        m_em->spawnShockRing(p, 4.f, m_spec.tearRadius * 0.45f, 0.22f, sf::Color(20, 6, 30), 9.f, 255.f);
        m_em->spawnExplosion(p, sf::Color(150, 60, 255), 26, 3.2f);
        m_em->spawnExplosion(p, sf::Color(30, 10, 40), 12, 4.f);
        m_em->sfx("player.rift.burst", p, 0.6f, 1.35f);
        m_em->addTrauma(0.18f);
        m_em->requestHitstop(0.02f, 0.06f, 0.5f);
    }

    // ========================================================================
    // ARC CASTER
    // ========================================================================
    struct Wave {
        sf::Vector2f pos, dir;
        float speed = 700.f, life = 0.8f, age = 0.f, width = 120.f, dmg = 16.f, knock = 150.f;
        float width0 = 120.f, width1 = 120.f;   ///< 6.8: it widens as it flies
        float orbT = 0.12f, orbW = 14.f;        ///< 7.2: an orb at the muzzle first, then the arc opens
        float seed = 0.f;                       ///< 7.2: its own shimmer
        sf::Color col;
        std::vector<uint32_t> hit;
    };
    std::vector<Wave> m_waves;

    void updateWaves(float dt) {
        for (size_t i = m_waves.size(); i-- > 0;) {
            Wave& w = m_waves[i];
            w.age += dt;
            w.width = w.width0 + (w.width1 - w.width0) * std::clamp(w.age / std::max(0.01f, w.life), 0.f, 1.f);
            if (w.age < w.orbT) {   // 7.2: the orb opens out (smoothstep) into the arc
                const float u = w.age / w.orbT;
                w.width = w.orbW + (w.width - w.orbW) * u * u * (3.f - 2.f * u);
            }
            // Sparks shed off the tips as it flies.
            if (std::rand() % 3 == 0) {
                const sf::Vector2f side(-w.dir.y, w.dir.x);
                const float sgn = (std::rand() % 2) ? 1.f : -1.f;
                const sf::Vector2f tip = w.pos + side * (sgn * w.width * 0.5f) - w.dir * (w.width * 0.5f * 0.45f);
                m_em->particles.push_back({ tip, side * (sgn * rnd(40.f, 140.f)) + w.dir * (w.speed * 0.5f),
                    ui(sf::Color(225, 245, 255), 230.f), 0.12f, 0.12f, rnd(1.5f, 2.5f) });
            }
            const float step = w.speed * dt;
            w.pos += w.dir * step;
            if (w.age >= w.life) { m_waves[i] = m_waves.back(); m_waves.pop_back(); continue; }
            const sf::Vector2f side(-w.dir.y, w.dir.x);
            const float half = w.width * 0.5f;
            forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
                const uint32_t id = m_em->transforms[j].entityId;
                if (std::find(w.hit.begin(), w.hit.end(), id) != w.hit.end()) return;
                const sf::Vector2f rel = p - w.pos;
                const float s = rel.x * side.x + rel.y * side.y;
                if (std::fabs(s) > half + r) return;
                const float sn = std::clamp(s / half, -1.f, 1.f);
                const float along = rel.x * w.dir.x + rel.y * w.dir.y + sn * sn * half * 0.45f;
                if (along > r + 6.f || along < -(r + step + 6.f)) return;
                w.hit.push_back(id);
                if (strike(j, w.dmg, w.dir, w.knock)) {
                    m_em->spawnImpact(p - w.dir * r, w.col, w.dir * 260.f);
                    m_em->sfx("player.plasma.hit_metal", p, 0.35f, 1.3f);
                }
            });
        }
    }

    // ========================================================================
    // CHAIN COIL
    // ========================================================================
    /// 7.2: a bolt is its two ends plus a shape re-drawn every frame. The
    /// first leg is pinned to the gun (anchored: an offset in the ship's own
    /// frame), so it rides with the ship; a miss tapers to nothing.
    struct Bolt {
        sf::Vector2f a, b;
        sf::Vector2f aLocal;            ///< anchored: the muzzle in the ship's frame
        bool anchored = false, miss = false;
        float strength = 1.f, t = 0.12f, t0 = 0.12f, re = 0.f;
        std::vector<sf::Vector2f> pts;
        std::vector<std::vector<sf::Vector2f>> forks;
    };
    std::vector<Bolt> m_bolts;

    void updateBolts(float dt, size_t pi) {
        const bool ship = pi != (size_t)-1 && pi < m_em->transforms.size();
        for (size_t i = m_bolts.size(); i-- > 0;) {
            Bolt& b = m_bolts[i];
            b.t -= dt;
            if (b.t <= 0.f) { m_bolts[i] = m_bolts.back(); m_bolts.pop_back(); continue; }
            if (b.anchored && ship) {
                const auto& tf = m_em->transforms[pi];
                const sf::Vector2f na = tf.position + rot(b.aLocal, tf.rotation);
                if (b.miss) b.b += na - b.a;   // a miss is all ours: it moves with the gun
                b.a = na;
            }
            b.re -= dt;
            if (b.re <= 0.f) { b.re = 0.022f; shapeBolt(b); }   // ~45 fresh shapes a second
        }
    }

    /// A sharp, chaotic zig-zag: a random walk that snaps back hard, pinned
    /// at both ends (a miss only at the gun), plus a fork or two.
    void shapeBolt(Bolt& b) {
        b.pts.clear();
        b.forks.clear();
        const sf::Vector2f d = b.b - b.a;
        const float len = std::sqrt(d.x * d.x + d.y * d.y);
        if (len < 1.f) return;
        const sf::Vector2f dir = d / len, n(-dir.y, dir.x);
        const int segs = std::clamp(static_cast<int>(len / 13.f), 4, 48);
        const float amp = 15.f * b.strength;
        float off = 0.f;
        for (int k = 0; k <= segs; ++k) {
            const float u = static_cast<float>(k) / segs;
            const float pin = b.miss ? std::min(1.f, u * 4.f) : std::min(1.f, std::min(u, 1.f - u) * 5.f);
            off = std::clamp(-off * 0.45f + rnd(-1.f, 1.f) * amp, -amp * 1.3f, amp * 1.3f);   // flips side: sharp
            b.pts.push_back(b.a + d * u + n * (off * pin) + dir * rnd(-3.f, 3.f) * pin);
        }
        const int nf = (len > 90.f) ? 1 + std::rand() % 2 : 0;
        for (int f = 0; f < nf; ++f) {
            const size_t at = 1 + std::rand() % std::max<size_t>(1, b.pts.size() - 2);
            std::vector<sf::Vector2f> fk{ b.pts[at] };
            sf::Vector2f fd = rot(dir, rnd(25.f, 50.f) * ((std::rand() % 2) ? 1.f : -1.f));
            const int fs = 3 + std::rand() % 3;
            for (int s = 0; s < fs; ++s) {
                fd = rot(fd, rnd(-35.f, 35.f));
                fk.push_back(fk.back() + fd * rnd(9.f, 16.f));
            }
            b.forks.push_back(std::move(fk));
        }
    }

    void chain(sf::Vector2f origin, sf::Vector2f dir, float dmg) {
        // First target: nearest to the aim line inside range and the aim cone.
        size_t first = (size_t)-1;
        float bestScore = 1e9f;
        const float cosCone = std::cos(m_spec.aimCone * 3.14159f / 180.f);
        forTargets([&](size_t j, BodyType type, float r, const sf::Vector2f& p) {
            if (type == BodyType::Enemy && m_em->enemies[j].dormant) return;
            const sf::Vector2f d = p - origin;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > range() + r || dist < 1.f) return;
            const float c = (d.x * dir.x + d.y * dir.y) / dist;
            if (c < cosCone) return;
            const float score = dist * (2.f - c) * (type == BodyType::Enemy ? 0.6f : 1.f);
            if (score < bestScore) { bestScore = score; first = j; }
        });
        // 7.2: a spark off the gun on every shot.
        for (int n = 0; n < 9; ++n) {
            const sf::Vector2f d = rot(dir, rnd(-60.f, 60.f));
            m_em->particles.push_back({ origin, d * rnd(140.f, 420.f) + shipVel(),
                (std::rand() % 3) ? sf::Color(225, 240, 255, 245) : sf::Color(140, 180, 255, 235), rnd(0.07f, 0.16f), 0.16f, rnd(1.5f, 3.f) });
        }
        m_em->spawnImpact(origin, sf::Color(190, 215, 255), dir * 120.f);
        if (first == (size_t)-1) {
            // 7.2: nothing caught: it reaches a little further and fades out to a point.
            addBolt(origin, origin + rot(dir, rnd(-8.f, 8.f)) * (range() * 0.85f), 1.f, true, true);
            return;
        }
        std::vector<uint32_t> hit;
        size_t cur = first;
        sf::Vector2f from = origin;
        float d = dmg;
        for (int k = 0; k <= m_spec.jumps && cur != (size_t)-1; ++k) {
            const sf::Vector2f p = m_em->transforms[cur].position;
            addBolt(from, p, 1.f, k == 0, false);   // 7.2: every jump as wild as the first
            hit.push_back(m_em->transforms[cur].entityId);
            if (strike(cur, d, sf::Vector2f(0.f, 0.f), 0.f, m_spec.stun))
                m_em->spawnImpact(p, sf::Color(170, 200, 255), sf::Vector2f(0.f, 0.f));
            from = p;
            d *= m_spec.jumpFalloff;
            // Next: nearest unhit target within jump range of this one.
            size_t next = (size_t)-1;
            float bd = 1e9f;
            forTargets([&](size_t j, BodyType type, float r, const sf::Vector2f& q) {
                if (type == BodyType::Enemy && m_em->enemies[j].dormant) return;
                if (std::find(hit.begin(), hit.end(), m_em->transforms[j].entityId) != hit.end()) return;
                const sf::Vector2f dd = q - p;
                const float dist = std::sqrt(dd.x * dd.x + dd.y * dd.y) - r;
                if (dist > m_spec.jumpRange) return;
                const float score = dist * (type == BodyType::Enemy ? 0.6f : 1.f);
                if (score < bd) { bd = score; next = j; }
            });
            cur = next;
        }
    }

    void addBolt(sf::Vector2f a, sf::Vector2f b, float strength, bool anchored = false, bool miss = false) {
        Bolt bolt;
        bolt.a = a;
        bolt.b = b;
        bolt.strength = strength;
        bolt.miss = miss;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (anchored && pi != (size_t)-1 && pi < m_em->transforms.size()) {
            const auto& tf = m_em->transforms[pi];
            bolt.anchored = true;
            bolt.aLocal = rot(a - tf.position, -tf.rotation);
        }
        bolt.t = bolt.t0 = miss ? 0.2f : 0.16f;
        shapeBolt(bolt);
        const sf::Vector2f d = b - a;
        m_bolts.push_back(bolt);
        // A few sparks along it
        for (int k = 0; k < 4; ++k) {
            const sf::Vector2f p = a + d * rnd(0.f, 1.f);
            m_em->particles.push_back({ p, sf::Vector2f(rnd(-90.f, 90.f), rnd(-90.f, 90.f)),
                sf::Color(190, 215, 255, 230), 0.14f, 0.14f, 2.f });
        }
    }

    // ========================================================================
    // EMBER THROWER
    // ========================================================================
    void flame(float dt, sf::Vector2f origin, sf::Vector2f dir, float k) {
        // The stream: a glow cone (draw), hot core particles, embers, smoke.
        const float reach = range();
        m_flameDraw.on = true;
        m_flameDraw.a = origin;
        m_flameDraw.dir = dir;
        m_flameDraw.reach = reach;
        m_flameDraw.cone = m_spec.cone;
        // 7.2: a stream out of every barrel, each aimed to merge with the
        // others toward the end of the reach (the damage cone is unchanged).
        m_flameDraw.from.clear();
        m_flameDraw.dirs.clear();
        if (m_barrels.empty()) m_barrels.push_back(origin);
        const sf::Vector2f merge = origin + dir * (reach * 0.8f);
        for (const sf::Vector2f& b : m_barrels) {
            sf::Vector2f bd = merge - b;
            const float bl = std::sqrt(bd.x * bd.x + bd.y * bd.y);
            bd = bl > 1.f ? bd / bl : dir;
            m_flameDraw.from.push_back(b);
            m_flameDraw.dirs.push_back(bd);
        }
        if (const TransformComponent* tf = playerTf()) {   // 7.2: pinned to the guns at draw time
            for (size_t s = 0; s < m_flameDraw.from.size(); ++s) {
                m_flameDraw.from[s] = toLocal(*tf, m_flameDraw.from[s]);
                m_flameDraw.dirs[s] = rot(m_flameDraw.dirs[s], -tf->rotation);
            }
        }
        const int per = std::max(5, 12 / static_cast<int>(m_barrels.size()) + 2);
        const float cone = m_barrels.size() > 1 ? m_spec.cone * 0.75f : m_spec.cone;
        for (size_t s = 0; s < m_flameDraw.from.size(); ++s) {
            const TransformComponent* ptf = playerTf();
            const sf::Vector2f o = ptf ? toWorld(*ptf, m_flameDraw.from[s]) : m_flameDraw.from[s];
            const sf::Vector2f od = ptf ? rot(m_flameDraw.dirs[s], ptf->rotation) : m_flameDraw.dirs[s];
            for (int n = 0; n < per; ++n) {
                const sf::Vector2f d = rot(od, rnd(-cone * 0.5f, cone * 0.5f));
                const float life = rnd(0.22f, 0.32f);
                const float sp = reach / 0.28f * rnd(0.7f, 1.05f);
                const int pick = std::rand() % 10;
                const sf::Color c = pick < 3 ? sf::Color(255, 244, 196, 240) : pick < 7 ? sf::Color(255, 160, 54, 235) : sf::Color(232, 80, 34, 220);
                m_em->particles.push_back({ o + d * rnd(0.f, 10.f), d * sp + m_shipVel, c, life, life, rnd(4.f, 8.f) });
            }
        }
        if (std::rand() % 3 == 0) {
            const sf::Vector2f d = rot(dir, rnd(-m_spec.cone * 0.6f, m_spec.cone * 0.6f));
            m_em->particles.push_back({ origin + d * reach * 0.7f, d * rnd(60.f, 120.f), sf::Color(70, 62, 60, 140), 0.5f, 0.5f, rnd(6.f, 9.f) });
        }
        loop("maniac.charge.loop", origin, 0.9f, 1.15f, 1);

        m_flameTick += dt;
        while (m_flameTick >= m_spec.tick) {
            m_flameTick -= m_spec.tick;
            const float cosHalf = std::cos(m_spec.cone * 0.5f * 3.14159f / 180.f);
            forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
                const sf::Vector2f d = p - origin;
                const float dist = std::sqrt(d.x * d.x + d.y * d.y);
                if (dist > reach + r || dist < 1.f) return;
                // the cone widened by the target's own size
                const float c = (d.x * dir.x + d.y * dir.y) / dist;
                const float slack = std::sin(std::min(1.2f, r / std::max(1.f, dist)));
                if (c < cosHalf - slack) return;
                if (!strike(j, m_spec.dps * k * m_spec.tick, dir, 4.f, 0.f, true)) return;
                auto& hp = m_em->healths[j];
                hp.burnT = m_spec.burnTime;
                hp.burnDps = m_spec.burnDps * k;
                hp.burnBuild += m_spec.tick;
                if (hp.burnBuild >= 0.5f || hp.burnStacks == 0) {
                    hp.burnBuild = 0.f;
                    hp.burnStacks = static_cast<std::uint8_t>(std::min(m_spec.burnStacks, hp.burnStacks + 1));
                }
            });
        }
    }

    /// Burning hulls and rocks: damage over time, embers coming off them.
    void tickBurn(float dt) {
        for (size_t j = 0; j < m_em->healths.size(); ++j) {
            auto& hp = m_em->healths[j];
            if (hp.burnT <= 0.f) continue;
            hp.burnT -= dt;
            if (hp.currentHp > 0.f) {
                hp.currentHp -= hp.burnDps * hp.burnStacks * dt;
                if (j < m_em->enemies.size() && j < m_em->physics.size()) {
                    BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
                    if (ud && ud->type == BodyType::Enemy) m_em->enemies[j].provoke();
                }
                if (std::rand() % 100 < 18 + 10 * hp.burnStacks && j < m_em->transforms.size()) {
                    const sf::Vector2f p = m_em->transforms[j].position + sf::Vector2f(rnd(-14.f, 14.f), rnd(-14.f, 14.f));
                    m_em->particles.push_back({ p, sf::Vector2f(rnd(-30.f, 30.f), rnd(-80.f, -20.f)),
                        (std::rand() % 2) ? sf::Color(255, 150, 50, 220) : sf::Color(255, 220, 120, 220), 0.3f, 0.3f, rnd(2.f, 4.f) });
                }
            }
            if (hp.burnT <= 0.f) { hp.burnStacks = 0; hp.burnBuild = 0.f; hp.burnT = 0.f; }
        }
    }

    // ========================================================================
    // CUTTER BEAM
    // ========================================================================
    struct BeamDraw {
        sf::Vector2f a, b; float w = 6.f, ramp = 0.f; sf::Color col; bool on = false;
        std::vector<sf::Vector2f> barrels;   ///< 7.2: the lens: every gun's beam meets at `focal`
        sf::Vector2f focal;
        // 7.2: everything at the gun end, in the ship's own frame: drawn from
        // where the ship IS at draw time, so the beam never trails the guns.
        sf::Vector2f aL, focalL, bL;
        std::vector<sf::Vector2f> barrelsL;
        bool tipL = false;                   ///< nothing hit: the tip rides with the ship too
    };
    struct FlameDraw {
        sf::Vector2f a, dir; float reach = 260.f, cone = 16.f; bool on = false;
        std::vector<sf::Vector2f> from, dirs;   ///< 7.2: one stream per barrel, in the SHIP'S frame (see shipFrame)
    };

    /// 7.2: the player's transform, for pinning streams and bolts to the guns.
    const TransformComponent* playerTf() const {
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        return (pi != (size_t)-1 && pi < m_em->transforms.size()) ? &m_em->transforms[pi] : nullptr;
    }
    sf::Vector2f toLocal(const TransformComponent& tf, sf::Vector2f w) const { return rot(w - tf.position, -tf.rotation); }
    sf::Vector2f toWorld(const TransformComponent& tf, sf::Vector2f l) const { return tf.position + rot(l, tf.rotation); }
    std::vector<sf::Vector2f> m_barrels;      ///< 7.2: the Primary muzzles this frame

    /// 7.2: every Primary gun's muzzle in the world (one, mid-nose, on a
    /// ship without a refit kit).
    void barrelMuzzles(const PlayerComponent& ps, const TransformComponent& tf, std::vector<sf::Vector2f>& out) {
        out.clear();
        const ship::KitProfile& kit = ps.kit;
        if (!(kit.valid && kit.gunCount > 0)) {
            sf::Vector2f p, d;
            centreMuzzle(ps, tf, p, d);
            out.push_back(p);
            return;
        }
        const int n = std::max(1, kit.primaryCount);
        for (int i = 0; i < n; ++i) {
            const sf::Vector2f mz = kit.gunMuzzlePx[kit.primarySlots[i]];
            out.push_back(WeaponSystem::localToWorld(tf, { mz.x, mz.y - 10.f }));
        }
    }

    sf::Vector2f shipVel() const {
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->physics.size() || !b2Body_IsValid(m_em->physics[pi].bodyId)) return { 0.f, 0.f };
        const b2Vec2 v = b2Body_GetLinearVelocity(m_em->physics[pi].bodyId);
        return { v.x * SCALE, v.y * SCALE };
    }
    FlameDraw m_flameDraw;
    BeamDraw m_beam;
    uint32_t m_beamTarget = 0;
    float m_beamRamp = 0.f;
    float m_beamOff = 0.f;     ///< s off the target (6.8 decay)
    float m_beamTick = 0.f;    ///< damage-tick accumulator (6.8)
    int   m_beamEcho = 0;      ///< Echo Cogitator tick count
    sf::Vector2f m_shipVel{ 0.f, 0.f };   ///< the flame inherits it (6.8)

    /// 6.8: off the target (or off the trigger), the ramp holds for
    /// ramp_grace, then loses ramp_decay of the full ramp every
    /// ramp_decay_step seconds instead of resetting.
    void beamDecay(float dt) {
        m_beamOff += dt;
        if (m_beamOff <= m_spec.rampGrace) return;
        if (m_spec.rampDecay <= 0.f) { m_beamRamp = 0.f; m_beamTarget = 0; return; }
        m_beamRamp = std::max(0.f, m_beamRamp - m_spec.ramp * m_spec.rampDecay * dt / m_spec.rampDecayStep);
        if (m_beamRamp <= 0.f) m_beamTarget = 0;
    }

    void beam(float dt, sf::Vector2f origin, sf::Vector2f dir, float k, const PlayerComponent& ps) {
        // 6.8 magnetism: the beam bends up to `magnet` degrees toward the
        // target it's ramping on.
        if (m_spec.magnet > 0.f && m_beamTarget) {
            const size_t tj = m_em->getEntityIndex(m_beamTarget);
            if (tj != (size_t)-1 && tj < m_em->transforms.size()) {
                sf::Vector2f to = m_em->transforms[tj].position - origin;
                const float tl = std::sqrt(to.x * to.x + to.y * to.y);
                if (tl > 1.f && tl < range() + 60.f) {
                    to /= tl;
                    const float ang = std::atan2(dir.x * to.y - dir.y * to.x, dir.x * to.x + dir.y * to.y) * 57.29578f;
                    if (std::fabs(ang) <= m_spec.magnet) dir = to;
                }
            }
        }
        // First thing on the line.
        size_t hitJ = (size_t)-1;
        float end = range();
        forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
            const sf::Vector2f rel = p - origin;
            const float t = rel.x * dir.x + rel.y * dir.y;
            if (t < -r || t > end + r) return;
            const float perp = std::fabs(rel.x * dir.y - rel.y * dir.x);
            const float R = r + m_spec.width * 0.5f;
            if (perp > R) return;
            const float entry = std::max(0.f, t - std::sqrt(std::max(0.f, R * R - perp * perp)));
            if (entry < end) { end = entry; hitJ = j; }
        });
        const sf::Vector2f tip = origin + dir * end;
        if (hitJ != (size_t)-1) {
            const uint32_t id = m_em->transforms[hitJ].entityId;
            // A new target takes the ramp over as it stands (it decays, never resets).
            if (id != m_beamTarget) m_beamTarget = id;
            m_beamOff = 0.f;
            m_beamRamp = std::min(m_spec.ramp, m_beamRamp + dt);
            const float u = std::min(1.f, m_beamRamp / m_spec.ramp);
            const float dps = m_spec.dps + (m_spec.dpsMax - m_spec.dps) * u;
            // Damage in ticks (6.8): Echo Cogitator doubles every 6th tick.
            m_beamTick += dt;
            while (m_beamTick >= m_spec.tick) {
                m_beamTick -= m_spec.tick;
                float hit = dps * k * m_spec.tick;
                if ((ps.fx & fx::ECHO) && ++m_beamEcho >= 6) { m_beamEcho = 0; hit *= 2.f; }
                strike(hitJ, hit, dir, 0.f, 0.f, true);
            }
            for (int n = 0; n < 2 + static_cast<int>(u * 3.f); ++n) {
                const sf::Vector2f d = rot(-dir, rnd(-70.f, 70.f));
                m_em->particles.push_back({ tip, d * rnd(120.f, 320.f), u > 0.7f ? sf::Color(255, 250, 230, 240) : sf::Color(255, 200, 120, 230),
                    rnd(0.08f, 0.16f), 0.16f, rnd(2.f, 3.f) });
            }
        }
        else beamDecay(dt);
        m_beam.on = true;
        m_beam.a = origin;
        m_beam.b = tip;
        // 7.2 LENS: with two or more guns, each fires a thin beam that
        // converges on a focal point just ahead; from there it's one beam.
        m_beam.barrels = m_barrels.size() > 1 ? m_barrels : std::vector<sf::Vector2f>{};
        m_beam.focal = origin + dir * std::min(end, m_spec.focus);
        if (const TransformComponent* tf = playerTf()) {
            m_beam.aL = toLocal(*tf, m_beam.a);
            m_beam.focalL = toLocal(*tf, m_beam.focal);
            m_beam.bL = toLocal(*tf, m_beam.b);
            m_beam.tipL = hitJ == (size_t)-1;
            m_beam.barrelsL.clear();
            for (const sf::Vector2f& g : m_beam.barrels) m_beam.barrelsL.push_back(toLocal(*tf, g));
        }
        if (!m_beam.barrels.empty() && std::rand() % 3 == 0)
            m_em->particles.push_back({ m_beam.focal, rot(dir, rnd(-50.f, 50.f)) * rnd(60.f, 160.f) + shipVel(),
                sf::Color(255, 250, 235, 220), 0.1f, 0.1f, rnd(1.5f, 2.5f) });
        m_beam.w = m_spec.width;
        m_beam.ramp = std::min(1.f, m_beamRamp / m_spec.ramp);
        m_beam.col = ps.livery.paint.plasma;
        loop("player.rift.full", origin, 0.8f, 1.3f + 0.5f * m_beam.ramp, 2);
    }

    // ========================================================================
    // HEAVIES (6.6) -- RMB, the Rift's key. The cooldown shows on the Rift's
    // HUD strip (riftCooldown / riftCooldownMax).
    // ========================================================================
    enum HKind { H_NONE, H_RAIL, H_LIMPET, H_GRAPPLE, H_GRAVITON, H_BARB };
    struct HSpec {
        HKind kind = H_NONE;
        float damage = 0.f, charge = 0.f, cooldown = 1.f, energy = 10.f, heat = 10.f;
        float speed = 1000.f, life = 0.6f, knockback = 0.f, stun = 0.f, recoil = 20.f;
        int   pierce = 0, count = 1;
        float blastR = 0.f, tap = 0.22f;
        float range = 500.f, reel = 400.f, minLen = 70.f, maxHold = 10.f, fling = 1000.f;
        float grabRange = 250.f, grabCone = 60.f, maxRadius = 30.f, holdDist = 40.f, drain = 8.f, launch = 1400.f;
        float spread = 12.f, perBarb = 0.08f, rip = 15.f;
        // 6.8b
        float falloff = 0.15f;                                    ///< Rail: damage lost per target after the first
        float pulseDamage = 20.f, pulseRadius = 200.f, pulseKnock = 900.f, pulseCharge = 0.5f, pulseEnergy = 15.f;   ///< Graviton pulse
        float swingMax = 1400.f, detach = 60.f;                   ///< Grapple
        int   maxBarbs = 9;
        // 7.2: the Grapple SWING and the Graviton's held hulls
        float swingLen = 150.f, swingAccel = 5200.f, swingDrag = 0.35f, swingTurn = 0.6f, throwBoost = 1.25f;
        float swingMaxRadius = 30.f, hurlTime = 1.4f, pulseStun = 0.6f, panicDrain = 1.6f;
        std::vector<std::string> swingKinds, grabKinds;
    };
    HSpec m_h;
    int   m_hDef = -2;
    float m_hAge = 0.f;
    bool  m_rmbWas = true;     ///< held through a restart: no phantom press
    float m_rmbHeld = 0.f;
    bool  m_rmbActed = false;  ///< this press already did its thing (limpet throw)

    void loadHSpec(int def) {
        m_hDef = def;
        m_hAge = 0.f;
        m_h = HSpec{};
        const inv::ItemDef* d = (m_inv && m_inv->cat) ? m_inv->cat->get(def) : nullptr;
        if (!d) return;
        sol::optional<sol::table> items = (*m_lua)["items"];
        if (!items) return;
        sol::optional<sol::table> it = (*items)[d->key];
        if (!it) return;
        sol::optional<sol::table> wo = (*it)["weapon"];
        if (!wo) return;
        const sol::table& w = *wo;
        const auto f = [&](const char* k, float v) { return w[k].get_or(v); };
        const std::string k = w["kind"].get_or(std::string());
        HSpec h;
        h.kind = k == "rail" ? H_RAIL : k == "limpet" ? H_LIMPET : k == "grapple" ? H_GRAPPLE
            : k == "graviton" ? H_GRAVITON : k == "barb" ? H_BARB : H_NONE;
        h.damage = f("damage", 0.f);     h.charge = f("charge", 0.f);
        h.cooldown = f("cooldown", 1.f); h.energy = f("energy", 10.f);  h.heat = f("heat", 10.f);
        h.speed = f("speed", 1000.f);    h.life = f("life", 0.6f);
        h.knockback = f("knockback", 0.f); h.stun = f("stun", 0.f);  h.recoil = f("recoil", 20.f);
        h.pierce = std::clamp(w["pierce"].get_or(0), 0, 10);
        h.count = std::clamp(w["count"].get_or(1), 1, 12);
        h.blastR = f("blast_radius", 0.f); h.tap = f("tap", 0.22f);
        h.range = f("range", 500.f);     h.reel = f("reel", 400.f);   h.minLen = f("min_length", 70.f);
        h.maxHold = f("max_hold", 10.f); h.fling = f("fling", 1000.f);
        h.grabRange = f("grab_range", 250.f); h.grabCone = f("grab_cone", 60.f);
        h.maxRadius = f("max_radius", 30.f);  h.holdDist = f("hold_distance", 40.f);
        h.drain = f("drain", 8.f);       h.launch = f("launch", 1400.f);
        h.spread = f("spread", 12.f);    h.perBarb = f("per_barb", 0.08f); h.rip = f("rip", 15.f);
        h.maxBarbs = std::clamp(w["max_barbs"].get_or(9), 1, 30);
        h.falloff = f("falloff", 0.15f);
        h.pulseDamage = f("pulse_damage", 20.f); h.pulseRadius = f("pulse_radius", 200.f);
        h.pulseKnock = f("pulse_knockback", 900.f); h.pulseCharge = f("pulse_charge", 0.5f);
        h.pulseEnergy = f("pulse_energy", 15.f);
        h.swingMax = f("swing_max", 1400.f); h.detach = f("detach", 60.f);
        h.swingLen = f("swing_length", 150.f);   h.swingAccel = f("swing_accel", 5200.f);
        h.swingDrag = f("swing_drag", 0.35f);    h.swingTurn = f("swing_turn", 0.6f);
        h.throwBoost = f("throw_boost", 1.25f);  h.swingMaxRadius = f("swing_max_radius", 30.f);
        h.hurlTime = f("hurl_time", 1.4f);       h.pulseStun = f("pulse_stagger", 0.6f);
        h.panicDrain = f("panic_drain", 1.6f);
        const auto names = [&](const char* key, std::vector<std::string>& out) {
            if (sol::optional<sol::table> t = w[key])
                for (size_t i = 1; i <= t->size(); ++i) out.push_back((*t)[i].get_or(std::string()));
        };
        names("swing_kinds", h.swingKinds);
        names("grab_kinds", h.grabKinds);
        m_h = h;
    }

    void heavyUpdate(float dt, size_t pi, PlayerComponent& ps) {
        const bool rmb = InputRegistry::isPressed((*m_lua)["rift_detonate_key"].get_or(std::string("MouseRight")));
        const bool pressed = rmb && !m_rmbWas;
        const bool released = !rmb && m_rmbWas;
        m_rmbWas = rmb;
        if (pressed) { m_rmbHeld = 0.f; m_rmbActed = false; }
        if (rmb) m_rmbHeld += dt;

        if (ps.heavyStock) { releaseGrapple(false); dropGrab(); m_railCharging = false; m_pulseCharging = false; return; }
        m_hAge += dt;
        if (ps.heavyDef != m_hDef || m_hAge > 0.5f) loadHSpec(ps.heavyDef);
        if (m_h.kind != H_GRAPPLE) releaseGrapple(false);
        if (m_h.kind != H_GRAVITON) dropGrab();
        if (m_h.kind == H_NONE) return;

        const auto& tf = m_em->transforms[pi];
        const bool busy = ps.repairing || ps.staggerTimer > 0.f || ps.staggerRecoverTimer > 0.f;
        const GearMods& g = ps.gear;
        // Static Hoard (6.7): the bank rides on the next Heavy shot (spent in pay()).
        // Static Hoard (6.8b): only the energy Heavies (the Rail here, the Rift in WeaponSystem) spend it.
        const float dmgK = ps.heavyScale * g.riftDmgMul * (m_h.kind == H_RAIL ? 1.f + 0.01f * ps.hoard : 1.f);

        switch (m_h.kind) {
        case H_RAIL: {
            if (pressed && canHeavy(ps, busy)) { m_railCharging = true; m_railT = 0.f; m_em->sfx("player.rift.charge", tf.position, 0.6f, 1.45f); }
            else if (pressed) deny(tf);
            if (!m_railCharging) break;
            if (!rmb || busy) { m_railCharging = false; break; }
            const float need = std::max(0.1f, m_h.charge * g.riftChargeMul / std::max(0.1f, ps.heavyScale2));
            m_railT += dt;
            const float u = std::min(1.f, m_railT / need);
            ps.heavyChargeU = u;   // 7.3 HUD
            sf::Vector2f mz, dir;
            spinal(ps, tf, mz, dir);
            for (int n = 0; n < 1 + static_cast<int>(u * 3.f); ++n) {
                const float a = rnd(0.f, 6.2832f);
                const float dist = rnd(40.f, 80.f);
                const sf::Vector2f from = mz + sf::Vector2f(std::cos(a), std::sin(a)) * dist;
                m_em->particles.push_back({ from, (mz - from) / 0.14f, sf::Color(230, 245, 255, static_cast<uint8_t>(140 + 110 * u)), 0.14f, 0.14f, 2.f + 2.f * u });
            }
            m_em->cameraTrauma = std::max(m_em->cameraTrauma, 0.10f * u * u);
            if (m_railT >= need) {
                m_railCharging = false;
                if (!canHeavy(ps, busy)) { deny(tf); break; }
                pay(ps, tf);
                railShot(mz, dir, m_h.damage * dmgK, m_h.range * ps.heavyScale2, ps.livery.paint.plasma);
                kick(pi, ps, dir, m_h.recoil, 0.38f);
                // The nose kicks: a sniper rail is felt in the hands.
                b2Body_ApplyAngularImpulse(m_em->physics[pi].bodyId, rnd(-1.f, 1.f) * 0.6f * m_h.recoil / SCALE, true);
                m_em->spawnScreenFlash(sf::Color(220, 240, 255), 0.10f, 40.f);
                m_em->spawnShockRing(mz, 8.f, 90.f, 0.22f, sf::Color(220, 240, 255), 4.f, 235.f);
                m_em->sfx("barge.slug", mz, 0.9f, 0.75f);
                m_em->sfx("player.rift.fire", mz, 0.5f, 1.5f);
            }
            break;
        }
        case H_LIMPET: {
            // Hold = throw one; tap = set them all off (no limpets out: a tap throws).
            if (rmb && !m_rmbActed && m_rmbHeld >= m_h.tap) {
                m_rmbActed = true;
                // 6.8b: a throw with all of them out sets those off first; the
                // new one starts the next set (heat keeps the chain honest).
                if (static_cast<int>(m_limpets.size()) >= m_h.count && canHeavy(ps, busy))
                    detonateLimpets(dmgK, g.riftRadiusMul);
                throwLimpet(pi, ps, busy);
            }
            if (released && !m_rmbActed) {
                if (!m_limpets.empty()) detonateLimpets(dmgK, g.riftRadiusMul);
                else throwLimpet(pi, ps, busy);
            }
            break;
        }
        case H_GRAPPLE: {
            if (m_hook.state == Hook::NONE) {
                if (pressed && canHeavy(ps, busy)) fireHook(pi, ps);
                else if (pressed) deny(tf);
            }
            else if (m_hook.state == Hook::HOOKED) {
                // 7.2: HOLD = engaged, LET GO = let go. A light thing (a small
                // ship, a small or medium rock) is SWUNG by turning the ship
                // and THROWN on release with the speed the swing gave it. A
                // heavy one: holding reels (mass decides who moves), release
                // unhooks. The 6.8b tap-fling is gone.
                if (released) letGoHook(ps);
                else if (rmb && !m_hook.light) {
                    m_hook.len = std::max(m_hook.minLen, m_hook.len - m_h.reel * dt);
                    loop("barge.turret.loop", tf.position, 0.6f, 1.4f, 3);
                    // Reeled all the way in: it detaches by itself.
                    const size_t hj = m_em->getEntityIndex(m_hook.target);
                    if (hj != (size_t)-1) {
                        const sf::Vector2f d = m_em->transforms[hj].position - tf.position;
                        if (std::sqrt(d.x * d.x + d.y * d.y) <= radiusOf(hj) + 30.f + m_h.detach) releaseGrapple(true);
                    }
                }
            }
            break;
        }
        case H_GRAVITON: {
            // 6.8b: nothing to grab -> holding RMB charges a knockback PULSE
            // that goes off on release (the Gutter Flak's hold, fired on letting go).
            if (m_pulseCharging) {
                m_pulseT += dt;
                ps.heavyChargeU = std::min(1.f, m_pulseT / std::max(0.05f, m_h.pulseCharge));   // 7.3 HUD
                pulseFx(tf, std::min(1.f, m_pulseT / std::max(0.05f, m_h.pulseCharge)));
                if (busy) m_pulseCharging = false;
                else if (!rmb) { m_pulseCharging = false; firePulse(pi, ps, std::min(1.f, m_pulseT / std::max(0.05f, m_h.pulseCharge))); }
            }
            else if (m_grab.id == 0) {
                if (pressed && canHeavy(ps, busy)) {
                    if (!grab(pi, ps)) { m_pulseCharging = true; m_pulseT = 0.f; }
                }
                else if (pressed) deny(tf);
            }
            else if (!rmb) launchGrab(pi, ps);
            else {
                // 7.2: a thrashing ship is harder to hold than a rock.
                const float e = m_h.drain * (m_grab.ship ? m_h.panicDrain : 1.f) * dt;
                if (ps.energyDrive < e || busy) dropGrab();
                else ps.energyDrive -= e;
            }
            break;
        }
        case H_BARB: {
            if (pressed && canHeavy(ps, busy)) {
                pay(ps, tf);
                sf::Vector2f mz, dir;
                spinal(ps, tf, mz, dir);
                for (int i = 0; i < m_h.count; ++i) {
                    const float a = m_h.count > 1 ? -m_h.spread * 0.5f + m_h.spread * i / (m_h.count - 1) : 0.f;
                    const uint32_t id = spawnBullet(mz, rot(dir, a + rnd(-1.5f, 1.5f)), m_h.speed * rnd(0.95f, 1.05f),
                        m_h.life, m_h.damage * dmgK, 40.f, 0.f, "barb", false);
                    if (id) track(id, T_BARB, 0.f, 0);
                }
                kick(pi, ps, dir, 1.6f * m_ws->wcfg("shot_recoil_impulse", 3.0f), 0.12f);
                m_em->sfx("maniac.scrapfire", mz, 0.7f, 1.2f);
            }
            else if (pressed) deny(tf);
            break;
        }
        default: break;
        }
        if (released) m_rmbHeld = 0.f;
    }

    bool canHeavy(const PlayerComponent& ps, bool busy) const {
        const float cruiseK = CruiseSystem::shotCost(*m_lua, ps.cruise);
        const float e = m_h.energy * cruiseK * ps.gear.shotEnergyMul * (ps.kit.valid ? ps.kit.riftCostScale : 1.f);
        const float h = m_h.heat * cruiseK;
        return !busy && ps.riftCooldown <= 0.f && !ps.weaponOverheated && ps.energyDrive >= e
            && (ps.overdriveTimer > 0.f || ps.weaponHeat + h < ps.maxWeaponHeat);
    }

    void pay(PlayerComponent& ps, const TransformComponent& tf) {
        const float cruiseK = CruiseSystem::shotCost(*m_lua, ps.cruise);
        ps.energyDrive = std::max(0.f, ps.energyDrive
            - m_h.energy * cruiseK * ps.gear.shotEnergyMul * (ps.kit.valid ? ps.kit.riftCostScale : 1.f));
        m_ws->addHeat(ps, m_h.heat * cruiseK, tf.position);
        ps.riftCooldownMax = heavyCooldown(ps);
        ps.riftCooldown = ps.riftCooldownMax;
        if (m_h.kind == H_RAIL) ps.hoard = 0.f;
    }

    /// The fitted Heavy's cooldown: rarity (secondary scale) and cooldown-cut
    /// rolls shorten it (6.8).
    float heavyCooldown(const PlayerComponent& ps) const {
        return std::max(0.05f, m_h.cooldown * ps.gear.cooldownMul / std::max(0.1f, ps.heavyScale2));
    }

    void kick(size_t pi, PlayerComponent& ps, sf::Vector2f dir, float impulse, float trauma) {
        b2Body_ApplyLinearImpulseToCenter(m_em->physics[pi].bodyId, { -dir.x * impulse, -dir.y * impulse }, true);
        if (ps.kit.valid && ps.kit.gunCount > 0) m_ws->addRecoilYaw(ps, ps.kit.gunPosPx[ps.kit.spinalSlot].x, impulse);
        m_em->addTrauma(trauma);
    }

    /// The spinal mount (the Rift's), or the nose.
    void spinal(const PlayerComponent& ps, const TransformComponent& tf, sf::Vector2f& pos, sf::Vector2f& dir) const {
        const float r = (tf.rotation - 90.f) * 3.14159f / 180.f;
        dir = { std::cos(r), std::sin(r) };
        const ship::KitProfile& kit = ps.kit;
        pos = (kit.valid && kit.gunCount > 0)
            ? WeaponSystem::localToWorld(tf, WeaponSystem::spinalMuzzleLocal(kit, 18.f))
            : tf.position + dir * 55.f;
    }

    // ---- RAIL LANCE (6.8b): HITSCAN. One instant line to `range`; the first
    // thing takes the full hit, each one after it `falloff` less. It pierces
    // ships and small / medium rocks and stops at a large rock or a structure. ----
    struct Rail {
        sf::Vector2f start, end;
        sf::Color col;
        float t = 0.f, life = 0.35f;
    };
    std::vector<Rail> m_rails;
    bool  m_railCharging = false;
    float m_railT = 0.f;

    void railShot(sf::Vector2f from, sf::Vector2f dir, float dmg, float range, sf::Color col) {
        std::vector<std::pair<float, size_t>> on;
        forTargets([&](size_t j, BodyType, float rad, const sf::Vector2f& p) {
            const sf::Vector2f rel = p - from;
            const float t = rel.x * dir.x + rel.y * dir.y;
            if (t < -rad || t > range + rad) return;
            if (std::fabs(rel.x * dir.y - rel.y * dir.x) > rad + 3.f) return;
            on.push_back({ std::max(0.f, t - rad * 0.6f), j });
        });
        std::sort(on.begin(), on.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        float end = range, k = 1.f;
        for (const auto& o : on) {
            const size_t j = o.second;
            const sf::Vector2f p = m_em->transforms[j].position;
            const auto& h = m_em->healths[j];
            const BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
            const bool wall = h.indestructible || (ud && ud->type == BodyType::Asteroid && h.asteroidTier >= 2);
            if (strike(j, dmg * k, dir, m_h.knockback, m_h.stun)) {
                m_em->spawnImpact(p, sf::Color(235, 245, 255), dir * 500.f);
                m_em->spawnShockRing(p, 4.f, 44.f, 0.18f, sf::Color(220, 240, 255), 3.f, 230.f);
                m_em->sfx("player.plasma.hit_metal", p, 0.7f, 0.8f);
            }
            k *= 1.f - m_h.falloff;
            if (wall) { end = o.first; break; }
        }
        Rail r;
        r.start = from;
        r.end = from + dir * end;
        r.col = col;
        m_rails.push_back(r);
        for (int n = 0; n < 26; ++n) {   // ionised sparks along the line
            const sf::Vector2f p = from + dir * (end * rnd(0.f, 1.f));
            m_em->particles.push_back({ p, rot(dir, rnd(-90.f, 90.f)) * rnd(40.f, 160.f), sf::Color(220, 240, 255, 220), 0.3f, 0.3f, rnd(1.5f, 3.f) });
        }
        m_em->addTrauma(0.35f);
    }

    void updateRails(float dt) {
        for (size_t i = m_rails.size(); i-- > 0;) {
            m_rails[i].t += dt;
            if (m_rails[i].t >= m_rails[i].life) { m_rails[i] = m_rails.back(); m_rails.pop_back(); }
        }
    }

    // ---- LIMPET CHARGE: up to `count` out, stuck or drifting ----
    struct Limpet {
        sf::Vector2f pos, vel;
        uint32_t target = 0;
        sf::Vector2f off;        ///< in the target's frame
        float t = 0.f, life = 0.8f;
        bool flying = true;
    };
    std::vector<Limpet> m_limpets;

    void throwLimpet(size_t pi, PlayerComponent& ps, bool busy) {
        const auto& tf = m_em->transforms[pi];
        if (static_cast<int>(m_limpets.size()) >= m_h.count || !canHeavy(ps, busy)) { deny(tf); return; }
        pay(ps, tf);
        sf::Vector2f mz, dir;
        spinal(ps, tf, mz, dir);
        Limpet l;
        l.pos = mz;
        l.vel = dir * m_h.speed + tf.velocity * 0.5f;
        l.life = m_h.life;
        m_limpets.push_back(l);
        kick(pi, ps, dir, 8.f, 0.06f);
        m_em->sfx("maniac.mine.toss", mz, 0.7f, 1.15f);
    }

    void updateLimpets(float dt) {
        for (size_t i = m_limpets.size(); i-- > 0;) {
            Limpet& l = m_limpets[i];
            l.t += dt;
            if (l.target) {
                const size_t j = m_em->getEntityIndex(l.target);
                if (j == (size_t)-1 || j >= m_em->healths.size() || m_em->healths[j].currentHp <= 0.f) {
                    l.target = 0;      // its host is gone: it floats where it was
                    l.vel = { 0.f, 0.f };
                    continue;
                }
                l.pos = fromLocal(j, l.off);
                continue;
            }
            if (!l.flying) { l.pos += l.vel * dt; l.vel *= std::exp(-1.5f * dt); continue; }
            const sf::Vector2f next = l.pos + l.vel * dt;
            size_t hitJ = (size_t)-1;
            forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
                if (hitJ != (size_t)-1) return;
                const sf::Vector2f d = p - next;
                if (d.x * d.x + d.y * d.y <= (r + 5.f) * (r + 5.f)) hitJ = j;
            });
            if (hitJ != (size_t)-1) {
                l.target = m_em->transforms[hitJ].entityId;
                const sf::Vector2f p = m_em->transforms[hitJ].position;
                sf::Vector2f d = next - p;
                const float dl = std::sqrt(d.x * d.x + d.y * d.y);
                const float rr = radiusOf(hitJ);
                if (dl > 0.1f) d = d / dl * std::min(dl, rr);
                l.off = toLocal(hitJ, p + d);
                l.pos = p + d;
                l.flying = false;
                m_em->spawnImpact(l.pos, sf::Color(255, 190, 90), -l.vel * 0.2f);
                m_em->sfx("player.bash", l.pos, 0.35f, 1.6f);
                continue;
            }
            l.pos = next;
            if (l.t >= l.life) l.flying = false;
        }
    }

    void detonateLimpets(float dmgK, float radiusK) {
        for (const Limpet& l : m_limpets)
            blast(l.pos, m_h.blastR * radiusK, m_h.damage * dmgK, sf::Color(255, 170, 60), m_h.knockback);
        m_em->sfx("rock.magma.explode", m_limpets.front().pos, 0.8f, 1.05f);
        m_em->addTrauma(0.12f + 0.06f * m_limpets.size());
        m_limpets.clear();
    }

    // ---- GRAPPLE HARPOON: a rope (our own constraint, no Box2D joint) ----
    struct Hook {
        enum State { NONE, FLYING, HOOKED } state = NONE;
        sf::Vector2f pos, vel;
        float travelled = 0.f;
        uint32_t target = 0;
        float len = 0.f, held = 0.f, minLen = 70.f;
        bool  light = false;     ///< 7.2: small enough to swing round the ship
        float offset = 0.f;      ///< 7.2: where it hangs, in degrees off the nose
        float lastRot = 0.f;     ///< 7.2: the ship's rotation last frame (the turn rate)
        float swingSp = 0.f;     ///< 7.2: how fast it's going round (the chain draws taut)
    };
    Hook m_hook;

    void fireHook(size_t pi, PlayerComponent& ps) {
        const auto& tf = m_em->transforms[pi];
        pay(ps, tf);
        ps.riftCooldown = 0.f;     // the cooldown starts when it lets go
        sf::Vector2f mz, dir;
        spinal(ps, tf, mz, dir);
        m_hook = Hook{};
        m_hook.state = Hook::FLYING;
        m_hook.pos = mz;
        m_hook.vel = dir * m_h.speed;
        kick(pi, ps, dir, 6.f, 0.05f);
        m_em->sfx("barge.slug", mz, 0.45f, 1.6f);
    }

    void updateHook(float dt, size_t pi) {
        if (m_hook.state == Hook::NONE) return;
        if (pi == (size_t)-1 || pi >= m_em->players.size()) { releaseGrapple(false); return; }
        const sf::Vector2f ship = m_em->transforms[pi].position;
        if (m_hook.state == Hook::FLYING) {
            const sf::Vector2f next = m_hook.pos + m_hook.vel * dt;
            size_t hitJ = (size_t)-1;
            forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
                if (hitJ != (size_t)-1) return;
                const sf::Vector2f d = p - next;
                if (d.x * d.x + d.y * d.y <= (r + 6.f) * (r + 6.f)) hitJ = j;
            });
            m_hook.travelled += std::sqrt(m_hook.vel.x * m_hook.vel.x + m_hook.vel.y * m_hook.vel.y) * dt;
            m_hook.pos = next;
            if (hitJ != (size_t)-1) {
                m_hook.state = Hook::HOOKED;
                m_hook.target = m_em->transforms[hitJ].entityId;
                const sf::Vector2f d = m_em->transforms[hitJ].position - ship;
                m_hook.minLen = std::max(m_h.minLen, radiusOf(hitJ) + 46.f);   // reel to its edge, not into it
                m_hook.len = std::max(m_hook.minLen, std::sqrt(d.x * d.x + d.y * d.y));
                m_hook.held = 0.f;
                m_hook.light = isLight(hitJ, m_h.swingKinds, m_h.swingMaxRadius);
                if (m_hook.light) {
                    // It hangs where it was hit, off the nose; turning swings it.
                    const float shipA = m_em->transforms[pi].rotation - 90.f;
                    float off = std::atan2(d.y, d.x) * 57.29578f - shipA;
                    while (off > 180.f) off -= 360.f;
                    while (off < -180.f) off += 360.f;
                    m_hook.offset = off;
                    m_hook.lastRot = m_em->transforms[pi].rotation;
                    if (hitJ < m_em->enemies.size()) m_em->enemies[hitJ].provoke();
                }
                const auto& ps = m_em->players[pi];
                strike(hitJ, m_h.damage * ps.heavyScale * ps.gear.riftDmgMul, sf::Vector2f(0.f, 0.f), 0.f, 0.3f);
                m_em->spawnImpact(m_hook.pos, sf::Color(230, 230, 240), -m_hook.vel * 0.3f);
                m_em->sfx("player.bash", m_hook.pos, 0.6f, 1.3f);
            }
            else if (m_hook.travelled >= m_h.range) releaseGrapple(true);
            return;
        }
        // HOOKED: the rope.
        const size_t j = m_em->getEntityIndex(m_hook.target);
        if (j == (size_t)-1 || j >= m_em->healths.size() || m_em->healths[j].currentHp <= 0.f
            || !b2Body_IsValid(m_em->physics[j].bodyId)) { releaseGrapple(true); return; }
        m_hook.held += dt;
        if (m_hook.held > m_h.maxHold) { releaseGrapple(true); return; }
        m_hook.pos = m_em->transforms[j].position;
        const b2BodyId A = m_em->physics[pi].bodyId, B = m_em->physics[j].bodyId;
        sf::Vector2f d = m_hook.pos - ship;
        const float dist = std::sqrt(d.x * d.x + d.y * d.y);
        if (dist > m_hook.len * 2.2f + 300.f) { releaseGrapple(true); return; }
        if (m_hook.light) { swingHook(dt, pi, j); return; }
        // 6.8b: a rock swung fast is a wrecking ball (a kinetic weapon), capped at swing_max.
        {
            const b2Vec2 vb = b2Body_GetLinearVelocity(B);
            const float sp = std::sqrt(vb.x * vb.x + vb.y * vb.y) * SCALE;
            if (sp > m_h.swingMax) b2Body_SetLinearVelocity(B, { vb.x * m_h.swingMax / sp, vb.y * m_h.swingMax / sp });
            if (sp > 420.f) makeKinetic(j);
        }
        if (dist <= m_hook.len || dist < 1.f) return;
        // Mass decides who moves: a rock comes to you, a station pulls you in.
        const sf::Vector2f n = d / dist;
        const float invA = invMass(A), invB = invMass(B);
        if (invA + invB <= 0.f) return;
        const b2Vec2 va = b2Body_GetLinearVelocity(A), vb = b2Body_GetLinearVelocity(B);
        const sf::Vector2f vA(va.x * SCALE, va.y * SCALE), vB(vb.x * SCALE, vb.y * SCALE);
        const float sep = (vB.x - vA.x) * n.x + (vB.y - vA.y) * n.y;
        const float want = sep + 0.35f * (dist - m_hook.len) / std::max(dt, 0.001f);
        if (want <= 0.f) return;
        const float J = want / (invA + invB);
        const sf::Vector2f nA = vA + n * (J * invA), nB = vB - n * (J * invB);
        b2Body_SetLinearVelocity(A, { nA.x / SCALE, nA.y / SCALE });
        if (invB > 0.f) b2Body_SetLinearVelocity(B, { nB.x / SCALE, nB.y / SCALE });
    }

    /**
     * @brief 7.2 SWING: the hooked thing hangs off the nose at swing_length
     * and follows the ship's TURN. It's a body on a stiff chain, not glued:
     * it accelerates at most swing_accel (less the heavier it is), so a fast
     * flick leaves it lagging and then whipping round. Every bit of speed we
     * give it pushes the ship back by swing_drag of it, and a heavier load
     * slows the turn (heavyTurnK, read by InputSystem).
     */
    void swingHook(float dt, size_t pi, size_t j) {
        auto& ps = m_em->players[pi];
        const auto& tf = m_em->transforms[pi];
        const b2BodyId A = m_em->physics[pi].bodyId, B = m_em->physics[j].bodyId;
        const float mA = std::max(0.01f, b2Body_GetMass(A)), mB = std::max(0.01f, b2Body_GetMass(B));
        const float rel = mB / mA;

        // Reel to the swing radius (never into its own hull).
        const float want = std::max(m_hook.minLen, m_h.swingLen + radiusOf(j));
        m_hook.len += std::clamp(want - m_hook.len, -m_h.reel * dt, m_h.reel * dt);
        // The offset settles slowly onto the nose: it ends up in front.
        m_hook.offset *= std::exp(-0.8f * dt);

        const float a = (tf.rotation - 90.f + m_hook.offset) * 3.14159f / 180.f;
        const sf::Vector2f hang = tf.position + sf::Vector2f(std::cos(a), std::sin(a)) * m_hook.len;
        const b2Vec2 vb = b2Body_GetLinearVelocity(B), va = b2Body_GetLinearVelocity(A);
        const sf::Vector2f v(vb.x * SCALE, vb.y * SCALE), vShip(va.x * SCALE, va.y * SCALE);
        // Where its point on the chain is going: the ship's speed plus the turn.
        float turned = tf.rotation - m_hook.lastRot;
        while (turned > 180.f) turned -= 360.f;
        while (turned < -180.f) turned += 360.f;
        const float omega = turned * 3.14159f / 180.f / std::max(dt, 0.001f);
        m_hook.lastRot = tf.rotation;
        const sf::Vector2f tangent(-std::sin(a), std::cos(a));
        const sf::Vector2f target = vShip + tangent * (omega * m_hook.len) + (hang - m_hook.pos) * 9.f;
        sf::Vector2f dv = target - v;
        const float dl = std::sqrt(dv.x * dv.x + dv.y * dv.y);
        const float cap = m_h.swingAccel / std::max(1.f, std::sqrt(rel * 4.f)) * dt;
        if (dl > cap) dv *= cap / dl;
        sf::Vector2f nv = v + dv;
        const float sp = std::sqrt(nv.x * nv.x + nv.y * nv.y);
        if (sp > m_h.swingMax) nv *= m_h.swingMax / sp;
        b2Body_SetLinearVelocity(B, { nv.x / SCALE, nv.y / SCALE });
        // The reaction: the ship feels the load.
        const float J = m_h.swingDrag * mB / SCALE;
        b2Body_ApplyLinearImpulseToCenter(A, { -dv.x * J, -dv.y * J }, true);
        ps.heavyTurnK = 1.f / (1.f + m_h.swingTurn * rel * 2.f);
        m_hook.swingSp = sp;

        // A ship on the chain can't fly or fire; fast, it's a weapon already.
        if (j < m_em->enemies.size()) {
            BodyUserData* ud = bodyUD(B);
            if (ud && ud->type == BodyType::Enemy) {
                m_em->healths[j].stunTimer = std::max(m_em->healths[j].stunTimer, 0.25f);
                if (sp > 420.f) hurl(j, 0.25f);
            }
        }
        if (sp > 420.f) makeKinetic(j);
        if (sp > 500.f && std::rand() % 3 == 0)
            m_em->particles.push_back({ m_hook.pos, -nv * 0.15f + sf::Vector2f(rnd(-40.f, 40.f), rnd(-40.f, 40.f)),
                sf::Color(230, 230, 240, 200), 0.18f, 0.18f, rnd(1.5f, 2.5f) });
        loop("barge.turret.loop", tf.position, 0.25f + 0.35f * std::min(1.f, sp / 900.f), 1.0f + 0.6f * std::min(1.f, sp / 900.f), 3);
    }

    /// RMB released while hooked (7.2): a swung thing is THROWN with the
    /// speed the swing gave it (x throw_boost); anything else just unhooks.
    void letGoHook(PlayerComponent& ps) {
        const size_t j = m_em->getEntityIndex(m_hook.target);
        if (m_hook.light && j != (size_t)-1 && j < m_em->healths.size() && b2Body_IsValid(m_em->physics[j].bodyId)
            && invMass(m_em->physics[j].bodyId) > 0.f) {
            const b2BodyId B = m_em->physics[j].bodyId;
            const b2Vec2 v = b2Body_GetLinearVelocity(B);
            sf::Vector2f nv(v.x * SCALE * m_h.throwBoost, v.y * SCALE * m_h.throwBoost);
            const float sp = std::sqrt(nv.x * nv.x + nv.y * nv.y);
            if (sp > m_h.swingMax) nv *= m_h.swingMax / sp;
            b2Body_SetLinearVelocity(B, { nv.x / SCALE, nv.y / SCALE });
            if (sp > 250.f) {
                makeKinetic(j);
                BodyUserData* ud = bodyUD(B);
                if (ud && ud->type == BodyType::Enemy && j < m_em->enemies.size()) {
                    hurl(j, m_h.hurlTime);
                    m_em->healths[j].stunTimer = std::max(m_em->healths[j].stunTimer, 0.6f + 0.4f * std::min(1.f, sp / 900.f));
                    b2Body_SetAngularVelocity(B, (std::rand() % 2 ? 1.f : -1.f) * rnd(8.f, 14.f));
                }
                m_em->sfx("player.rift.hijack", m_hook.pos, 0.6f, 1.2f);
                m_em->spawnShockRing(m_hook.pos, 6.f, 40.f + 40.f * std::min(1.f, sp / 900.f), 0.2f, ps.livery.paint.homing, 3.f, 220.f);
                m_em->addTrauma(0.06f + 0.08f * std::min(1.f, sp / 900.f));
            }
        }
        releaseGrapple(true);
    }

    void releaseGrapple(bool cooldown) {
        if (m_hook.state == Hook::NONE) return;
        m_hook = Hook{};
        if (const size_t pi = m_em->getEntityIndex(m_playerEntityId); pi != (size_t)-1 && pi < m_em->players.size())
            m_em->players[pi].heavyTurnK = 1.f;
        if (!cooldown) return;
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (pi == (size_t)-1 || pi >= m_em->players.size()) return;
        auto& ps = m_em->players[pi];
        ps.riftCooldownMax = heavyCooldown(ps);
        ps.riftCooldown = ps.riftCooldownMax;
    }

    // ---- GRAVITON MANIPULATOR: hold a small rock in front of you, launch it ----
    struct Grab { uint32_t id = 0; float r = 0.f; bool rocket = false; bool ship = false; };
    Grab m_grab;

    bool grab(size_t pi, PlayerComponent& ps) {
        const auto& tf = m_em->transforms[pi];
        sf::Vector2f mz, dir;
        spinal(ps, tf, mz, dir);
        const float cosC = std::cos(m_h.grabCone * 0.5f * 3.14159f / 180.f);
        size_t best = (size_t)-1;
        float bs = 1e9f;
        forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
            if (!isLight(j, m_h.grabKinds, m_h.maxRadius)) return;   // 7.2: Wardogs too
            const sf::Vector2f d = p - tf.position;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > m_h.grabRange + r || dist < 1.f) return;
            const float c = (d.x * dir.x + d.y * dir.y) / dist;
            if (c < cosC) return;
            const float score = dist * (2.f - c);
            if (score < bs) { bs = score; best = j; }
        });
        // A live enemy rocket in reach wins: catching one is the point (6.7).
        size_t rocket = (size_t)-1;
        float rd = 1e9f;
        for (size_t j = 0; j < m_em->bullets.size() && j < m_em->transforms.size(); ++j) {
            const auto& b = m_em->bullets[j];
            if (!b.isRocket || !b.isEnemyBullet || b.markedForDestroy || !b2Body_IsValid(m_em->physics[j].bodyId)) continue;
            const sf::Vector2f d = m_em->transforms[j].position - tf.position;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > m_h.grabRange * 1.3f || dist < 1.f) continue;
            if ((d.x * dir.x + d.y * dir.y) / dist < cosC * 0.8f) continue;
            if (dist < rd) { rd = dist; rocket = j; }
        }
        if (rocket != (size_t)-1) {
            auto& b = m_em->bullets[rocket];
            b.isEnemyBullet = false;           // it belongs to the player now
            b.ownerEntityId = m_playerEntityId;
            b.homingTargetEntityId = 0;
            b.homingTurnRate = 0.f;
            b.trackTimer = 0.f;
            b.skidTurnRate = 0.f;
            b.seekTargetId = 0;
            b.isWild = false;
            b2ShapeId sid;
            if (b2Body_GetShapes(m_em->physics[rocket].bodyId, &sid, 1) > 0) {
                b2Filter f = b2Shape_GetFilter(sid);
                f.maskBits &= ~static_cast<uint64_t>(CATEGORY_PLAYER);   // never onto the ship that holds it
                b2Shape_SetFilter(sid, f);
            }
            m_grab.id = m_em->transforms[rocket].entityId;
            m_grab.r = 10.f;
            m_grab.rocket = true;
            m_em->sfx("player.parry.rocket", m_em->transforms[rocket].position, 0.6f, 1.2f);
            return true;
        }
        if (best == (size_t)-1) return false;   // nothing: the caller charges a pulse
        m_grab.id = m_em->transforms[best].entityId;
        m_grab.r = radiusOf(best);
        m_grab.rocket = false;
        BodyUserData* bud = bodyUD(m_em->physics[best].bodyId);
        m_grab.ship = bud && bud->type == BodyType::Enemy;
        m_em->healths[best].isHoming = false;
        if (m_grab.ship) {
            auto& e = m_em->enemies[best];
            e.provoke();
            e.bashState = BashState::None;
            e.bashStrikePending = false;
            e.telegraphActive = false;
            e.panic = 0.3f;
        }
        m_em->sfx("player.rift.hijack", m_em->transforms[best].position, 0.5f, 1.4f);
        return true;
    }

    // ---- GRAVITON PULSE (6.8b) ----
    bool  m_pulseCharging = false;
    float m_pulseT = 0.f;

    void pulseFx(const TransformComponent& tf, float u) {
        if (std::rand() % 2) {
            const float a = rnd(0.f, 6.2832f);
            const float r = m_h.pulseRadius * (0.5f + 0.5f * u);
            const sf::Vector2f p = tf.position + sf::Vector2f(std::cos(a), std::sin(a)) * r;
            m_em->particles.push_back({ p, (tf.position - p) * 3.f, sf::Color(170, 140, 255, static_cast<uint8_t>(120 + 120 * u)), 0.22f, 0.22f, 2.5f });
        }
        loop("player.rift.full", tf.position, 0.4f + 0.4f * u, 0.7f + 0.3f * u, 4);
    }

    /// Pushes everything round the ship out; breaks bashes and rams (the
    /// same result as a Heavy's counter shoulder bash).
    void firePulse(size_t pi, PlayerComponent& ps, float u) {
        const auto& tf = m_em->transforms[pi];
        const float cruiseK = CruiseSystem::shotCost(*m_lua, ps.cruise);
        const float e = m_h.pulseEnergy * cruiseK * ps.gear.shotEnergyMul;
        if (ps.energyDrive < e) { deny(tf); return; }
        ps.energyDrive -= e;
        ps.riftCooldownMax = heavyCooldown(ps);
        ps.riftCooldown = ps.riftCooldownMax;
        const float k = 0.35f + 0.65f * u;
        const float R = m_h.pulseRadius * (0.6f + 0.4f * u) * ps.gear.riftRadiusMul;
        const float dmg = m_h.pulseDamage * k * ps.heavyScale * ps.gear.riftDmgMul;
        forTargets([&](size_t j, BodyType type, float r, const sf::Vector2f& p) {
            const sf::Vector2f d = p - tf.position;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > R + r || dist < 1.f) return;
            const sf::Vector2f n = d / dist;
            strike(j, dmg, n, 0.f, 0.f, true);
            // Bigger hulls move less, but they move.
            const b2BodyId b = m_em->physics[j].bodyId;
            const float im = invMass(b);
            if (im > 0.f) {
                const float m = 1.f / im;
                const float imp = m_h.pulseKnock * k * std::clamp(std::sqrt(m) * 0.35f, 0.4f, 6.f);
                b2Body_ApplyLinearImpulseToCenter(b, { n.x * imp / SCALE, n.y * imp / SCALE }, true);
            }
            if (type == BodyType::Enemy && j < m_em->enemies.size()) {
                auto& ec = m_em->enemies[j];
                const bool bashing = ec.bashState == BashState::Windup || ec.bashState == BashState::Lunge;
                const bool ramming = ec.ramState == RamState::Windup || ec.ramState == RamState::Charge;
                // 7.2: the pulse knocks ships into a tumble (DamageSystem's rules,
                // so stagger_resist still holds the big ones).
                if (m_h.pulseStun > 0.f && m_em->healths[j].currentHp > 0.f)
                    m_em->staggerReqs.push_back({ m_em->transforms[j].entityId, n,
                        550.f * k * std::clamp(1.f - dist / std::max(1.f, R + r), 0.4f, 1.f), m_h.pulseStun * k });
                if (bashing || ramming) {
                    ec.bashState = BashState::None;
                    ec.bashStrikePending = false;
                    if (ramming) { ec.ramChainLeft = 0; ec.ramState = RamState::Recover; ec.ramDuration = 1.2f; ec.ramTimer = 1.2f; }
                    m_em->healths[j].stunTimer = std::max(m_em->healths[j].stunTimer, 0.9f);
                    m_em->spawnShockRing(p, 6.f, 70.f, 0.2f, sf::Color(255, 205, 90), 4.f, 250.f);
                }
            }
        });
        m_em->spawnShockRing(tf.position, 14.f, R, 0.32f, sf::Color(170, 140, 255), 6.f, 250.f);
        m_em->spawnShockRing(tf.position, 8.f, R * 0.7f, 0.24f, sf::Color(255, 255, 255), 3.f, 200.f);
        m_em->sfx("player.parry.rock", tf.position, 0.7f, 0.8f);
        m_em->addTrauma(0.25f + 0.2f * u);
    }

    void updateGrab(float dt, size_t pi) {
        if (!m_grab.id) return;
        const size_t j = m_em->getEntityIndex(m_grab.id);
        if (pi == (size_t)-1 || j == (size_t)-1 || j >= m_em->healths.size() || !b2Body_IsValid(m_em->physics[j].bodyId)
            || (m_grab.rocket ? m_em->bullets[j].markedForDestroy : m_em->healths[j].currentHp <= 0.f)) { m_grab = Grab{}; return; }
        if (m_grab.rocket) m_em->bullets[j].lifetime = std::max(m_em->bullets[j].lifetime, 1.5f);   // no fuse in the hand
        const auto& tf = m_em->transforms[pi];
        const auto& ps = m_em->players[pi];
        sf::Vector2f mz, dir;
        spinal(ps, tf, mz, dir);
        sf::Vector2f hold = mz + dir * (m_grab.r + m_h.holdDist);
        const sf::Vector2f p = m_em->transforms[j].position;
        float spin = 1.2f;
        if (m_grab.ship && j < m_em->enemies.size()) {
            // 7.2: a held Wardog PANICS: it thrashes side to side and keeps
            // trying to tear away from the field, its engine sputtering.
            auto& e = m_em->enemies[j];
            e.panic = 0.3f;
            m_em->healths[j].stunTimer = std::max(m_em->healths[j].stunTimer, 0.2f);
            const sf::Vector2f side(-dir.y, dir.x);
            const float t = m_time * 17.f + static_cast<float>(m_grab.id % 7);
            hold += side * (std::sin(t) * 9.f + std::sin(t * 2.3f) * 5.f) + dir * (std::sin(t * 0.7f) * 6.f);
            if (std::rand() % 22 == 0) m_grabTug = rot(dir, rnd(-120.f, 120.f)) * rnd(14.f, 26.f);   // a lunge to escape
            m_grabTug *= std::exp(-6.f * dt);
            hold += m_grabTug;
            spin = std::sin(t * 0.9f) * 9.f;
            if (std::rand() % 3 == 0) {
                const sf::Vector2f back = rot(-dir, rnd(-40.f, 40.f));
                m_em->particles.push_back({ p + back * m_grab.r, back * rnd(120.f, 260.f),
                    sf::Color(255, static_cast<uint8_t>(rnd(140.f, 220.f)), 80, 220), 0.16f, 0.16f, rnd(2.f, 3.5f) });
            }
        }
        const sf::Vector2f v = (hold - p) * 14.f + tf.velocity;
        b2Body_SetLinearVelocity(m_em->physics[j].bodyId, { v.x / SCALE, v.y / SCALE });
        b2Body_SetAngularVelocity(m_em->physics[j].bodyId, spin);
        loop("player.rift.full", p, 0.45f, 0.8f, 4);
        if (std::rand() % 2 == 0) {
            const float a = rnd(0.f, 6.2832f);
            const sf::Vector2f q = p + sf::Vector2f(std::cos(a), std::sin(a)) * (m_grab.r + 14.f);
            m_em->particles.push_back({ q, (p - q) * 3.f, ui(ps.livery.paint.homing, 200.f), 0.2f, 0.2f, 2.f });
        }
        (void)dt;
    }

    void launchGrab(size_t pi, PlayerComponent& ps) {
        const size_t j = m_em->getEntityIndex(m_grab.id);
        const auto& tf = m_em->transforms[pi];
        if (j != (size_t)-1 && j < m_em->healths.size() && b2Body_IsValid(m_em->physics[j].bodyId)) {
            pay(ps, tf);
            sf::Vector2f mz, dir;
            spinal(ps, tf, mz, dir);
            const float sp = m_h.launch * ps.gear.projSpeedMul;
            b2Body_SetLinearVelocity(m_em->physics[j].bodyId, { dir.x * sp / SCALE, dir.y * sp / SCALE });
            if (m_grab.rocket) {
                // Thrown like a parried rocket: armed, hotter, straight.
                auto& b = m_em->bullets[j];
                b.armTimer = 0.1f;
                b.blastDamage *= 1.6f * ps.heavyScale * ps.gear.riftDmgMul;
                b.blastRadius *= 1.15f;
                b.lifetime = std::max(b.lifetime, 2.5f);
                const float ang = std::atan2(dir.y, dir.x) + 1.5707963f;
                b2Body_SetTransform(m_em->physics[j].bodyId, b2Body_GetPosition(m_em->physics[j].bodyId), b2MakeRot(ang));
            }
            else if (m_grab.ship) {
                // 7.2: a flung Wardog is a projectile: what it hits takes its speed.
                hurl(j, m_h.hurlTime);
                m_em->healths[j].stunTimer = std::max(m_em->healths[j].stunTimer, 1.0f);
                b2Body_SetAngularVelocity(m_em->physics[j].bodyId, (std::rand() % 2 ? 1.f : -1.f) * rnd(10.f, 16.f));
            }
            else makeKinetic(j);
            kick(pi, ps, dir, 14.f, 0.22f);
            m_em->spawnShockRing(m_em->transforms[j].position, 6.f, 70.f, 0.22f, ps.livery.paint.homing, 4.f, 230.f);
            m_em->sfx("player.parry.rock", m_em->transforms[j].position, 0.8f, 1.1f);
        }
        m_grab = Grab{};
    }

    void dropGrab() { m_grab = Grab{}; m_grabTug = { 0.f, 0.f }; }
    sf::Vector2f m_grabTug{ 0.f, 0.f };   ///< 7.2: a held Wardog's last lunge

    /// 7.2: the archetype key ("WARDOG") of enemy j, from archetype_order.
    std::string archKey(size_t j) const {
        if (j >= m_em->enemies.size()) return {};
        sol::optional<sol::table> order = (*m_lua)["archetype_order"];
        if (!order) return {};
        const std::string k = (*order)[m_em->enemies[j].archetype + 1].get_or(std::string());
        // 8.0: RAIDER_VETERAN is a RAIDER for swing_kinds / grab_kinds
        return (*m_lua)["enemy_archetypes"][k]["base_key"].get_or(k);
    }

    /// 7.2: light enough to swing / hold: a ship of one of `kinds`, or a
    /// destructible rock or object no bigger than maxR.
    bool isLight(size_t j, const std::vector<std::string>& kinds, float maxR) {
        if (j >= m_em->physics.size() || invMass(m_em->physics[j].bodyId) <= 0.f) return false;
        BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
        if (!ud) return false;
        if (ud->type == BodyType::Asteroid)
            return !m_em->healths[j].indestructible && radiusOf(j) <= maxR;
        if (ud->type != BodyType::Enemy) return false;
        const std::string k = archKey(j);
        return !k.empty() && std::find(kinds.begin(), kinds.end(), k) != kinds.end();
    }

    /// 7.2: enemy j is the player's projectile for `t` seconds (DamageSystem::hurledHit).
    void hurl(size_t j, float t) {
        if (j >= m_em->enemies.size()) return;
        auto& e = m_em->enemies[j];
        if (e.hurled <= 0.f) e.hurlLast = 0;
        e.hurled = std::max(e.hurled, t);
    }

    /// 7.2: hurled hulls count down and remember how fast they were going
    /// BEFORE this step's impacts; a thrown one trails sparks.
    void tickHurled(float dt) {
        for (size_t j = 0; j < m_em->enemies.size() && j < m_em->physics.size(); ++j) {
            auto& e = m_em->enemies[j];
            if (e.panic > 0.f) e.panic = std::max(0.f, e.panic - dt);
            if (e.hurled <= 0.f) continue;
            e.hurled = std::max(0.f, e.hurled - dt);
            if (!b2Body_IsValid(m_em->physics[j].bodyId)) { e.hurled = 0.f; continue; }
            const b2Vec2 v = b2Body_GetLinearVelocity(m_em->physics[j].bodyId);
            e.hurlSpeed = std::sqrt(v.x * v.x + v.y * v.y) * SCALE;
            if (e.hurlSpeed > 300.f && std::rand() % 2 == 0)
                m_em->particles.push_back({ m_em->transforms[j].position, sf::Vector2f(-v.x, -v.y) * (SCALE * 0.2f)
                    + sf::Vector2f(rnd(-50.f, 50.f), rnd(-50.f, 50.f)), sf::Color(255, 200, 120, 210), 0.2f, 0.2f, rnd(2.f, 3.f) });
        }
    }

    /// A rock we threw: DamageSystem's kinetic rules (170 x tier x speed).
    void makeKinetic(size_t j) {
        BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
        if (!ud || ud->type != BodyType::Asteroid) return;
        auto& hp = m_em->healths[j];
        hp.wasParryLaunched = true;
        hp.isKineticWeapon = true;
        hp.isHoming = false;
        hp.homingTargetEntityId = 0;
    }

    float invMass(b2BodyId b) const {
        if (!b2Body_IsValid(b) || b2Body_GetType(b) != b2_dynamicBody) return 0.f;
        const float m = b2Body_GetMass(b);
        return m > 0.f ? 1.f / m : 0.f;
    }

    // ---- BARB THROWER ----
    struct Barb { uint32_t target = 0; sf::Vector2f off, dir; };
    std::vector<Barb> m_barbs;

    void stickBarb(sf::Vector2f at, const Tracked& t) {
        const size_t j = nearestTo(at, 24.f, 0);
        if (j == (size_t)-1) return;
        BodyUserData* ud = bodyUD(m_em->physics[j].bodyId);
        if (!ud || ud->type != BodyType::Enemy) return;     // barbs are for hulls
        auto& hp = m_em->healths[j];
        if (hp.currentHp <= 0.f || hp.barbs >= m_h.maxBarbs) return;
        const auto& tt = m_em->transforms[j];
        Barb b;
        b.target = tt.entityId;
        b.off = toLocal(j, at);
        const float sp = std::sqrt(t.vel.x * t.vel.x + t.vel.y * t.vel.y);
        const sf::Vector2f vd = sp > 0.1f ? -t.vel / sp : sf::Vector2f(0.f, -1.f);
        b.dir = toLocalDir(j, vd);
        m_barbs.push_back(b);
        ++hp.barbs;
        hp.barbBonus = m_h.perBarb;
        hp.barbRip = m_h.rip;
    }

    void updateBarbs() {
        for (size_t i = m_barbs.size(); i-- > 0;) {
            const size_t j = m_em->getEntityIndex(m_barbs[i].target);
            bool gone = j == (size_t)-1 || j >= m_em->healths.size() || m_em->healths[j].currentHp <= 0.f;
            if (!gone) {
                // DamageSystem ripped some out: drop the extras from the picture.
                int mine = 0;
                for (const Barb& b : m_barbs) if (b.target == m_barbs[i].target) ++mine;
                if (mine > m_em->healths[j].barbs) gone = true;
            }
            if (gone) { m_barbs[i] = m_barbs.back(); m_barbs.pop_back(); }
        }
    }

    // ---- local frames of a target ----
    sf::Vector2f toLocal(size_t j, sf::Vector2f world) const {
        const auto& t = m_em->transforms[j];
        return toLocalDir(j, world - t.position);
    }
    sf::Vector2f toLocalDir(size_t j, sf::Vector2f v) const {
        const float rr = -m_em->transforms[j].rotation * 3.14159f / 180.f;
        const float c = std::cos(rr), s = std::sin(rr);
        return { v.x * c - v.y * s, v.x * s + v.y * c };
    }
    sf::Vector2f fromLocal(size_t j, sf::Vector2f local) const {
        const auto& t = m_em->transforms[j];
        const float rr = t.rotation * 3.14159f / 180.f;
        const float c = std::cos(rr), s = std::sin(rr);
        return t.position + sf::Vector2f(local.x * c - local.y * s, local.x * s + local.y * c);
    }
    sf::Vector2f fromLocalDir(size_t j, sf::Vector2f v) const {
        const float rr = m_em->transforms[j].rotation * 3.14159f / 180.f;
        const float c = std::cos(rr), s = std::sin(rr);
        return { v.x * c - v.y * s, v.x * s + v.y * c };
    }

    void drawHeavies(sf::VertexArray& va, sf::VertexArray& glow) {
        // Rail (6.8b): a one-frame white-hot line, then an afterglow that fades.
        for (const Rail& r : m_rails) {
            const float a = 1.f - std::clamp(r.t / r.life, 0.f, 1.f);
            const bool flash = r.t < 0.04f;
            line(glow, r.start, r.end, (flash ? 22.f : 12.f) * a + 2.f, ui(r.col, 130.f * a));
            line(va, r.start, r.end, (flash ? 5.f : 2.4f) * a + 0.6f, ui(sf::Color(250, 252, 255), 255.f * a));
        }
        // Limpets: a dark disc, amber rim, a blinking red light.
        for (const Limpet& l : m_limpets) {
            const float blink = std::fmod(m_time * 3.f + l.t, 1.f) < 0.5f ? 1.f : 0.25f;
            disc(va, l.pos, 6.f, sf::Color(40, 34, 30));
            ring(va, l.pos, 6.5f, 1.6f, sf::Color(255, 170, 70));
            disc(glow, l.pos, 7.f * blink + 2.f, sf::Color(255, 40, 30, static_cast<uint8_t>(170 * blink)));
            disc(va, l.pos, 1.8f, sf::Color(255, 90, 70));
        }
        // Grapple: the chain, link by link.
        const size_t pi = m_em->getEntityIndex(m_playerEntityId);
        if (m_hook.state != Hook::NONE && pi != (size_t)-1 && pi < m_em->players.size()) {
            sf::Vector2f mz, dir;
            spinal(m_em->players[pi], m_em->transforms[pi], mz, dir);
            const sf::Vector2f d = m_hook.pos - mz;
            const float len = std::sqrt(d.x * d.x + d.y * d.y);
            if (len > 1.f) {
                const sf::Vector2f n = d / len;
                const float tight = (m_hook.state == Hook::HOOKED && len >= m_hook.len - 2.f) ? 1.f : 0.f;
                line(va, mz, m_hook.pos, 1.4f, sf::Color(150, 150, 160, 200));
                for (float s = 8.f; s < len; s += 12.f) {
                    const sf::Vector2f p = mz + n * s;
                    line(va, p - n * 4.f, p + n * 4.f, 3.2f, tight > 0.f ? sf::Color(220, 220, 230) : sf::Color(170, 170, 180));
                }
                // The barb head
                const sf::Vector2f side(-n.y, n.x);
                const sf::Vector2f h = m_hook.pos;
                line(va, h - n * 10.f, h + n * 4.f, 3.f, sf::Color(235, 235, 245));
                line(va, h - n * 2.f, h - n * 8.f + side * 6.f, 2.f, sf::Color(235, 235, 245));
                line(va, h - n * 2.f, h - n * 8.f - side * 6.f, 2.f, sf::Color(235, 235, 245));
            }
        }
        // Graviton: a soft cone to what it holds, a ring round it.
        if (m_grab.id && pi != (size_t)-1 && pi < m_em->players.size()) {
            const size_t j = m_em->getEntityIndex(m_grab.id);
            if (j != (size_t)-1 && j < m_em->transforms.size()) {
                sf::Vector2f mz, dir;
                const auto& ps = m_em->players[pi];
                spinal(ps, m_em->transforms[pi], mz, dir);
                const sf::Vector2f p = m_em->transforms[j].position;
                const sf::Vector2f d = p - mz;
                const float l = std::sqrt(d.x * d.x + d.y * d.y);
                if (l > 1.f) {
                    const sf::Vector2f side(-d.y / l, d.x / l);
                    const sf::Color c = ui(ps.livery.paint.homing, 60.f);
                    sf::Color e = c; e.a = 10;
                    glow.append(sf::Vertex{ mz, c });
                    glow.append(sf::Vertex{ p + side * (m_grab.r + 10.f), e });
                    glow.append(sf::Vertex{ p - side * (m_grab.r + 10.f), e });
                }
                const float pulse = 0.6f + 0.4f * std::sin(m_time * 9.f);
                ring(glow, p, m_grab.r + 9.f + 3.f * pulse, 3.f, ui(ps.livery.paint.homing, 150.f * pulse));
            }
        }
        // Barbs: short jagged hooks, rust with a hot tip.
        for (const Barb& b : m_barbs) {
            const size_t j = m_em->getEntityIndex(b.target);
            if (j == (size_t)-1 || j >= m_em->transforms.size()) continue;
            const sf::Vector2f p = fromLocal(j, b.off);
            const sf::Vector2f d = fromLocalDir(j, b.dir);
            const sf::Vector2f side(-d.y, d.x);
            line(va, p - d * 3.f, p + d * 11.f, 2.4f, sf::Color(170, 96, 62));
            line(va, p + d * 11.f, p + d * 6.f + side * 4.f, 1.8f, sf::Color(210, 120, 70));
            disc(glow, p, 3.f, sf::Color(255, 120, 50, 150));
        }
    }

    static void disc(sf::VertexArray& va, sf::Vector2f c, float r, sf::Color col) {
        const int N = 10;
        for (int k = 0; k < N; ++k) {
            const float a0 = 6.2832f * k / N, a1 = 6.2832f * (k + 1) / N;
            va.append(sf::Vertex{ c, col });
            va.append(sf::Vertex{ c + sf::Vector2f(std::cos(a0), std::sin(a0)) * r, col });
            va.append(sf::Vertex{ c + sf::Vector2f(std::cos(a1), std::sin(a1)) * r, col });
        }
    }
    static void ring(sf::VertexArray& va, sf::Vector2f c, float r, float w, sf::Color col) {
        const int N = 18;
        for (int k = 0; k < N; ++k) {
            const float a0 = 6.2832f * k / N, a1 = 6.2832f * (k + 1) / N;
            line(va, c + sf::Vector2f(std::cos(a0), std::sin(a0)) * r, c + sf::Vector2f(std::cos(a1), std::sin(a1)) * r, w, col);
        }
    }

    // ========================================================================
    // SHARED
    // ========================================================================
    /// Every ship and object worth hitting: its index, type, radius, position.
    template <class F> void forTargets(F&& f) {
        for (size_t j = 0; j < m_em->physics.size(); ++j) {
            if (j >= m_em->healths.size() || j >= m_em->transforms.size()) break;
            if (m_em->transforms[j].entityId == m_playerEntityId) continue;
            const b2BodyId body = m_em->physics[j].bodyId;
            if (!b2Body_IsValid(body)) continue;
            BodyUserData* ud = bodyUD(body);
            if (!ud || (ud->type != BodyType::Enemy && ud->type != BodyType::Asteroid)) continue;
            if (m_em->healths[j].currentHp <= 0.f) continue;
            f(j, ud->type, radiusOf(j), m_em->transforms[j].position);
        }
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

    size_t nearestTo(sf::Vector2f at, float slack, uint32_t skip) {
        size_t best = (size_t)-1;
        float bd = 1e9f;
        forTargets([&](size_t j, BodyType, float r, const sf::Vector2f& p) {
            if (skip && m_em->transforms[j].entityId == skip) return;
            const sf::Vector2f d = p - at;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y) - r;
            if (dist > slack) return;
            if (dist < bd) { bd = dist; best = j; }
        });
        return best;
    }

    /// The awake enemy nearest the aim line, within range and cone (0 = none).
    uint32_t lockTarget(sf::Vector2f from, sf::Vector2f dir, float range, float cone) {
        uint32_t best = 0;
        float bs = 1e9f;
        const float cosC = std::cos(std::min(180.f, cone) * 3.14159f / 180.f);
        forTargets([&](size_t j, BodyType type, float, const sf::Vector2f& p) {
            if (type != BodyType::Enemy || m_em->enemies[j].dormant) return;
            const sf::Vector2f d = p - from;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist > range || dist < 1.f) return;
            const float c = (d.x * dir.x + d.y * dir.y) / dist;
            if (c < cosC) return;
            // 6.8: the one you POINT at wins; distance only breaks near-ties
            // (it was nearest-first, so a close hull stole every lock).
            const float score = std::acos(std::clamp(c, -1.f, 1.f)) * 57.29578f * 40.f + dist * 0.1f;
            if (score < bs) { bs = score; best = m_em->transforms[j].entityId; }
        });
        return best;
    }

    /**
     * @brief A hit that isn't a Box2D bullet: the same rules as one.
     * @param quiet  streams (flame, beam) and bursts: no timesHit spam.
     * @return false if it was refused (a charging ram shrugs it off).
     */
    bool strike(size_t j, float dmg, sf::Vector2f dir, float knock, float stun = 0.f, bool quiet = false) {
        if (j >= m_em->healths.size() || j >= m_em->physics.size()) return false;
        const b2BodyId body = m_em->physics[j].bodyId;
        if (!b2Body_IsValid(body)) return false;
        BodyUserData* ud = bodyUD(body);
        if (!ud || (ud->type != BodyType::Enemy && ud->type != BodyType::Asteroid)) return false;
        auto& hp = m_em->healths[j];
        if (hp.currentHp <= 0.f) return false;
        if (ud->type == BodyType::Enemy && j < m_em->enemies.size()) {
            auto& e = m_em->enemies[j];
            if (e.ramState == RamState::Charge) {
                if (!quiet || std::rand() % 6 == 0)
                    m_em->spawnImpact(m_em->transforms[j].position, sf::Color(255, 230, 160), dir * 200.f);
                return false;
            }
            hp.currentHp -= dmg * m_fxDmg;
            m_em->fxDealt += dmg * m_fxDmg;
            hp.hitFlash = 0.18f;
            e.hitFlashTimer = 0.18f;
            if (!quiet) e.timesHit++;
            e.provoke();
            if (stun > 0.f) hp.stunTimer = std::max(hp.stunTimer, stun);
        }
        else {
            hp.currentHp -= dmg * m_fxDmg;
            hp.hitFlash = 0.16f;
        }
        if (knock > 0.f && (dir.x != 0.f || dir.y != 0.f))
            b2Body_ApplyLinearImpulseToCenter(body, { dir.x * knock / SCALE, dir.y * knock / SCALE }, true);
        if (!quiet) m_em->fxHitPts.push_back(m_em->transforms[j].position);   // Grave Magnet (6.8b): ticks don't count
        return true;
    }

    /// The muzzle this shot leaves from: cycles the Primary barrels like
    /// plasma, toed in to the convergence point.
    void muzzle(PlayerComponent& ps, const TransformComponent& tf, sf::Vector2f& pos, sf::Vector2f& dir,
                float& gunLocalX, float& feel) {
        const float r = (tf.rotation - 90.f) * 3.14159f / 180.f;
        dir = { std::cos(r), std::sin(r) };
        pos = tf.position + dir * 50.f;
        gunLocalX = 0.f;
        feel = 1.f;
        const ship::KitProfile& kit = ps.kit;
        if (!(kit.valid && kit.gunCount > 0)) return;
        const int n = std::max(1, kit.primaryCount);
        const int slot = kit.primarySlots[ps.plasmaCycle % n];
        ps.plasmaCycle = (ps.plasmaCycle + 1) % n;
        const sf::Vector2f mount = kit.gunPosPx[slot];
        const sf::Vector2f mz = kit.gunMuzzlePx[slot];
        pos = WeaponSystem::localToWorld(tf, { mz.x, mz.y - 10.f });
        gunLocalX = mount.x - kit.centreOfMassPx.x;
        const sf::Vector2f conv = tf.position + dir * m_ws->convergence(ps, tf);   // 6.8: on the cursor
        const sf::Vector2f d = conv - pos;
        const float dl = std::sqrt(d.x * d.x + d.y * d.y);
        if (dl > 1.f) dir = d / dl;
        feel = 1.f / std::sqrt(std::sqrt(static_cast<float>(n)));
    }

    /// One stream from between the Primary guns, straight ahead.
    void centreMuzzle(const PlayerComponent& ps, const TransformComponent& tf, sf::Vector2f& pos, sf::Vector2f& dir) {
        const float r = (tf.rotation - 90.f) * 3.14159f / 180.f;
        dir = { std::cos(r), std::sin(r) };
        pos = tf.position + dir * 50.f;
        const ship::KitProfile& kit = ps.kit;
        if (!(kit.valid && kit.gunCount > 0)) return;
        const int n = std::max(1, kit.primaryCount);
        sf::Vector2f sum(0.f, 0.f);
        float front = 0.f;
        for (int i = 0; i < n; ++i) {
            const sf::Vector2f mz = kit.gunMuzzlePx[kit.primarySlots[i]];
            sum += mz;
            front = std::min(front, mz.y);
        }
        pos = WeaponSystem::localToWorld(tf, { sum.x / n, front - 10.f });
    }

    /// Gutter Flak gathering: sparks pulled into the muzzle, hotter as it fills.
    void chargeFx(const PlayerComponent& ps, const TransformComponent& tf, float u) {
        sf::Vector2f pos, dir;
        centreMuzzle(ps, tf, pos, dir);
        const int n = 1 + static_cast<int>(u * 3.f);
        for (int k = 0; k < n; ++k) {
            const float a = rnd(0.f, 6.2832f);
            const float dist = rnd(30.f, 60.f);
            const sf::Vector2f from = pos + sf::Vector2f(std::cos(a), std::sin(a)) * dist;
            m_em->particles.push_back({ from, (pos - from) / 0.14f,
                sf::Color(255, static_cast<uint8_t>(200 - 90 * u), 70, static_cast<uint8_t>(150 + 100 * u)), 0.14f, 0.14f, 2.f + 2.f * u });
        }
        if (u >= 0.999f && std::rand() % 4 == 0)
            m_em->spawnShockRing(pos, 3.f, 18.f, 0.12f, sf::Color(255, 140, 50), 2.f, 200.f);
    }

    void deny(const TransformComponent& tf) {
        if (m_deny > 0.f) return;
        m_deny = 0.25f;
        m_ws->spawnDenyPuff(tf);
    }

    /// A held sound (keep-alive, keyed).
    void loop(const char* id, sf::Vector2f pos, float gain, float pitch, uint64_t k) {
        SoundEvent e;
        e.id = id;
        e.pos = pos;
        e.gain = gain;
        e.pitch = pitch;
        e.key = 0xA2A5000000ull + k;
        m_em->sounds.push_back(e);
    }

    static sf::Vector2f rot(sf::Vector2f v, float deg) {
        const float r = deg * 3.14159f / 180.f;
        const float c = std::cos(r), s = std::sin(r);
        return { v.x * c - v.y * s, v.x * s + v.y * c };
    }
    static float rnd(float a, float b) { return a + (b - a) * (std::rand() % 10001) / 10000.f; }
    static sf::Color ui(sf::Color c, float a) { c.a = static_cast<std::uint8_t>(std::clamp(a, 0.f, 255.f)); return c; }

    /// A thick segment as two triangles.
    static void line(sf::VertexArray& va, sf::Vector2f a, sf::Vector2f b, float w, sf::Color c) {
        sf::Vector2f d = b - a;
        const float l = std::sqrt(d.x * d.x + d.y * d.y);
        if (l < 0.01f) return;
        const sf::Vector2f n(-d.y / l * w * 0.5f, d.x / l * w * 0.5f);
        va.append(sf::Vertex{ a + n, c }); va.append(sf::Vertex{ a - n, c }); va.append(sf::Vertex{ b + n, c });
        va.append(sf::Vertex{ b + n, c }); va.append(sf::Vertex{ a - n, c }); va.append(sf::Vertex{ b - n, c });
    }

    EntityManager* m_em = nullptr;
    EntityFactory* m_ef = nullptr;
    b2WorldId m_worldId{};
    uint32_t m_playerEntityId = 0;
    sol::state* m_lua = nullptr;
    sf::RenderWindow* m_window = nullptr;
    inv::Inventory* m_inv = nullptr;
    WeaponSystem* m_ws = nullptr;

    Spec  m_spec;
    int   m_specDef = -2;
    float m_specAge = 0.f;
    float m_flameTick = 0.f;
    float m_charge = 0.f;
    bool  m_charging = false;
    bool  m_autoChained = false;   ///< Gutter Flak: a held charge already fired (6.8)
    float m_deny = 0.f;
    float m_time = 0.f;
    float m_fxDmg = 1.f;      ///< the player's gear-effect damage multiplier this frame (6.7)
    float m_rangeK = 1.f;     ///< tier secondary scale x Range rolls, for fixed-range Primaries (6.8)
    int   m_echoN = 0;        ///< Echo Cogitator shot count (6.8b)
    float range() const { return m_spec.range * m_rangeK; }
};
