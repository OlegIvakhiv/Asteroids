-- =============================================================================
-- items.lua -- the equipment catalogue, rarity tiers and the inventory rules.
--
-- Stage 6.0: the cargo hold, the inventory / equip screen, the load bar, the belt.
-- Stage 6.1: every item ROLLS its stats (ItemStats.hpp). The numbers come from
--            the Equipment Tables sheet. They show on the item card, the Info
--            window and the STATS comparison; they go live on the ship in the
--            stages after (Plating / Deflector / Core, then Rigs).
--
-- Load never scales with rarity. F5 reloads this file.
-- =============================================================================

inventory = {
    cargo_slots   = 18,          -- the hold (doesn't count toward load)
    belt_slots    = 8,           -- keys 1..8
    -- Equip load capacity by hull class. Bands: under 70% free,
    -- 70-100% HEAVY (dodge drops a tier), over 100% OVERLOADED.
    capacity      = { light = 25, medium = 40, heavy = 60 },
    heavy_at      = 0.70,
    overload_at   = 1.00,
    overload_thrust = 0.5,       -- x thrust and turbo while OVERLOADED (and no dodge)
    -- HEAVY on a Heavy hull: there's no tier below, so the roll gets slower.
    heavy_heavy   = { distance = 0.85, duration = 1.15, recovery = 1.40, iframes = 0.80 },
    swap_delay    = 0.45,        -- s the Primary can't fire after a loadout swap
    craft_time    = 0.8,         -- s the fabricator takes per item (CRAFT slide-out)
    hover_delay   = 1.0,         -- 7.0: s the mouse rests on an item before its holographic card opens
    -- 7.0: SCRAP (RMB menu). Gear breaks into scrap plus a material, by tier
    -- (Grey..Purple). The material comes from the item's `salvage = "..."`,
    -- else its type: plating, cores and ballistic / explosive / utility guns
    -- give Alloy; deflectors, rigs and energy guns give Circuits; Void gear
    -- gives Void residue. A Purple item also gives 1 Void residue.
    -- A material scraps for its own `value` in scrap.
    salvage = {
        scrap     = { 6, 12, 22, 40, 65 },
        materials = { 1, 1, 2, 3, 4 },
    },
    -- Deflector shields (6.4). The shield soaks the raw hit (plating
    -- resistance is for the hull). A hit bigger than what's left pops it and
    -- the rest reaches the hull x shield_overflow.
    shield_overflow  = 0.5,
    bulwark_per_cube = 2,        -- Scrap Bulwark: shield per scrap cube picked up
    start_kit     = { { item = "repair_kit", count = 2, belt = 1 } },
}

-- -----------------------------------------------------------------------------
-- LOOT (Stage 6.2, LootSystem.hpp). Template numbers until the sheet sets them.
--   sources[ARCHETYPE] : chance per kill, rolls, lowest tier (1..5), faction
--   carrier            : extra roll from a POI loot carrier (a Barge with loot)
--   objects            : caches and the derelict carry item_chance in asteroids.lua
--   faction_share      : a faction source's Red/Purple roll is that faction's gear this often
--   sector_luck        : per sector cleared, the chance a drop goes up one tier
--   items[k].drop      : weight in the pool (default 1; stock types 0.35)
-- -----------------------------------------------------------------------------
loot = {
    rarity_weights = { 50, 28, 14, 6, 2 },     -- sheet: Rarity, drop weight %
    sector_luck    = 0.08,
    faction_share  = 0.45,
    lifetime       = 180,                       -- s on the ground (blinks the last 15)
    collect_radius = 40,
    magnet_radius  = 120,                       -- only while the hold has room
    sources = {
        WARDOG      = { chance = 0.0 },
        RAIDER      = { chance = 0.06, faction = "RAKSHARI" },
        BERSERKER   = { chance = 0.12, faction = "RAKSHARI" },
        MANIAC      = { chance = 0.12, faction = "RAKSHARI" },
        BARGE       = { chance = 0.30, min_tier = 2, faction = "RAKSHARI" },
        BLOODSEEKER = { chance = 0.60, min_tier = 3, faction = "RAKSHARI" },
        DREADNOUGHT = { chance = 1.0, count = 2, min_tier = 4, faction = "RAKSHARI" },
    },
    carrier = { chance = 0.5, count = 1, min_tier = 2 },
    -- 8.0: enemy ranks (Recruit / Soldier / Veteran). The source's chance is
    -- multiplied, and its lowest tier raised by `floor` steps.
    rank = { chance = { 1.0, 1.25, 1.5 }, floor = { 0, 0, 1 } },
}

-- Rarity (6.8, sheet: Rarity). Catalogue numbers are written at GREY, the
-- stock level: a Grey item is never worse than stock, every tier above is an
-- upgrade. `scale` = MAIN stats (damage, HP, capacity); `scale2` = SECONDARY
-- stats (fire rate, projectile speed, range, regen, charge and cooldown,
-- which get shorter): half the step. A downside never scales, nor does Load.
-- `bonus` = extra stats rolled, from the item's own slot pool (bonus_pools).
rarity = {
    { key = "grey",   name = "JUNK-RIGGED",   rakshari = "",                      color = { 138, 143, 150 }, text = { 164, 169, 176 }, scale = 1.00, scale2 = 1.000, bonus = 0 },
    { key = "bone",   name = "SALVAGE",       rakshari = "",                      color = { 230, 221, 200 }, text = { 230, 221, 200 }, scale = 1.07, scale2 = 1.035, bonus = 0 },
    { key = "blue",   name = "COMBINE ISSUE", rakshari = "",                      color = {  47,  91, 216 }, text = { 127, 156, 242 }, scale = 1.15, scale2 = 1.075, bonus = 1 },
    { key = "red",    name = "HUNTER-GRADE",  rakshari = "BLOODWORK",             color = { 179,  32,  42 }, text = { 236,  90,  98 }, scale = 1.25, scale2 = 1.125, bonus = 2 },
    { key = "purple", name = "VOID-TOUCHED",  rakshari = "VOID-WARPED BLOODWORK", color = { 138,  63, 209 }, text = { 189, 140, 242 }, scale = 1.35, scale2 = 1.175, bonus = 3 },
}

-- -----------------------------------------------------------------------------
-- RIG STATS (sheet: Rig Stats). Range per tier: grey, bone, blue, red, purple.
-- A family rig rolls 2 stats from its family, and its bonus stats from the
-- same family. Every other slot rolls its bonus stats from bonus_pools below
-- (6.8). Family "pool" = no rig rolls it; only the slot pools use it.
-- "_cut" stats are reductions: +8 = 8% less.
-- -----------------------------------------------------------------------------
rig_stats = {
    plasma_dmg       = { family = "cogitator",      tiers = { {2,4}, {4,6}, {6,9}, {9,12}, {12,16} } },
    fire_rate        = { family = "cogitator",      tiers = { {2,4}, {4,6}, {6,8}, {8,11}, {11,14} } },
    proj_speed       = { family = "cogitator",      tiers = { {4,6}, {6,9}, {9,12}, {12,16}, {16,20} } },
    rift_dmg         = { family = "rift_lens",      tiers = { {3,5}, {5,8}, {8,12}, {12,16}, {16,22} } },
    rift_charge_cut  = { family = "rift_lens",      tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,17} } },
    rift_radius      = { family = "rift_lens",      tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    heat_cap         = { family = "coolant_loop",   tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    cooling          = { family = "coolant_loop",   tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    vent_window      = { family = "coolant_loop",   tiers = { {3,5}, {5,8}, {8,11}, {11,14}, {14,18} } },
    overdrive        = { family = "coolant_loop",   tiers = { 0.2, {0.3,0.4}, {0.4,0.6}, {0.6,0.8}, {0.8,1.0} } },
    energy_pct       = { family = "capacitor",      tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    regen            = { family = "capacitor",      tiers = { {3,5}, {5,8}, {8,12}, {12,16}, {16,20} } },
    turbo_drain_cut  = { family = "capacitor",      tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,16} } },
    dash_cost_cut    = { family = "capacitor",      tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,16} } },
    thrust           = { family = "gyro",           tiers = { {2,3}, {3,5}, {5,7}, {7,9}, {9,12} } },
    turn             = { family = "gyro",           tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,16} } },
    hull             = { family = "bulkhead_brace", tiers = { {2,4}, {4,6}, {6,9}, {9,12}, {12,15} } },
    resist           = { family = "bulkhead_brace", tiers = { {1,2}, {2,3}, {3,4}, {4,5}, {5,6} } },
    poise            = { family = "bulkhead_brace", tiers = { {5,8}, {8,12}, {12,16}, {16,20}, {20,25} } },
    stagger_cut      = { family = "bulkhead_brace", tiers = { {4,6}, {6,9}, {9,12}, {12,15}, {15,18} } },
    parry_window     = { family = "reflex_loom",    tiers = { {3,4}, {4,6}, {6,8}, {8,10}, {10,12} } },
    iframes          = { family = "reflex_loom",    tiers = { {3,5}, {5,8}, {8,12}, {12,16}, {16,20} } },
    parry_reflect    = { family = "reflex_loom",    tiers = { {5,8}, {8,12}, {12,17}, {17,22}, {22,28} } },
    shield_cap_pct   = { family = "ward_tuner",     tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    shield_regen_pct = { family = "ward_tuner",     tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    shield_delay_cut = { family = "ward_tuner",     tiers = { {4,6}, {6,9}, {9,12}, {12,15}, {15,18} } },
    kinetic          = { family = "ram_brace",      tiers = { {4,6}, {6,9}, {9,13}, {13,17}, {17,22} } },
    ram_bash         = { family = "ram_brace",      tiers = { {5,8}, {8,12}, {12,16}, {16,21}, {21,27} } },
    magnet           = { family = "magnet_coil",    tiers = { {10,15}, {15,22}, {22,30}, {30,40}, {40,50} } },
    scrap_gain       = { family = "hunters_charm",  tiers = { {2,3}, {3,5}, {5,7}, {7,10}, {10,13} } },
    load_cap         = { family = "load_frame",     tiers = { {4,6}, {6,9}, {9,12}, {12,15}, {15,18} } },
    cargo            = { family = "cargo_rack",     tiers = { 1, 1, 2, {2,3}, {3,4} } },
    -- 6.8: slot-pool stats (per-tier values copy the closest existing row)
    range            = { family = "pool",           tiers = { {4,6}, {6,9}, {9,12}, {12,16}, {16,20} } },   -- = proj_speed
    heat_cut         = { family = "pool",           tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,16} } },   -- = turbo_drain_cut
    weapon_energy_cut = { family = "pool",          tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,16} } },   -- = dash_cost_cut
    cooldown_cut     = { family = "pool",           tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,17} } },   -- = rift_charge_cut
    shield_break_cut = { family = "pool",           tiers = { {4,6}, {6,9}, {9,12}, {12,15}, {15,18} } },   -- = shield_delay_cut
    melee            = { family = "pool",           tiers = { {5,8}, {8,12}, {12,16}, {16,21}, {21,27} } }, -- = ram_bash
    dash_dist        = { family = "pool",           tiers = { {3,5}, {5,7}, {7,10}, {10,13}, {13,16} } },
}

-- Bonus-stat pools per slot (6.8, sheet: Rules > Bonus stats). Blue rolls 1,
-- Red 2, Purple 3, never one the item already has. A gun never rolls thrust.
bonus_pools = {
    primary   = { "plasma_dmg", "fire_rate", "proj_speed", "range", "heat_cut", "weapon_energy_cut" },
    heavy     = { "rift_dmg", "rift_charge_cut", "cooldown_cut", "rift_radius", "heat_cut", "weapon_energy_cut" },
    plating   = { "hull", "resist", "poise", "stagger_cut", "melee", "kinetic" },
    deflector = { "shield_cap_pct", "shield_regen_pct", "shield_delay_cut", "shield_break_cut" },
    core      = { "thrust", "turn", "energy_pct", "regen", "turbo_drain_cut", "dash_cost_cut", "dash_dist" },
}

-- The melee Cores (6.8b, GearFxSystem). One key: key_bindings.ram / ram_alt.
-- Damage x melee rolls (Spiked Ram, Ram Brace, Bloodrage). Every hit rips barbs.
melee_cores = {
    -- Ganked Ram-Drive: the enemies' cyan BASH (Berserker / Maniac / Bloodseeker), scaled to you.
    bash = { energy = 30, windup = 0.40, coil_speed = 70, lunge_time = 0.19, lunge_speed = 1150,
             reach = 44,          -- px past the target's hull; the strike lands inside the bash's arc
             lock_cone = 25, lock_rate = 200,   -- the lunge steers toward a ship in this cone (deg, deg/s)
             damage = 120, stun = 1.0, knockback = 950,
             recoil = 160,        -- bounce back off the hit (px/s); 0.4 s impact i-frames
             recover = 0.30, whiff_recover = 0.50, cooldown = 3.0 },
    -- Blood Dive Drive: the Berserker / Bloodseeker 3x RAM COMBO, scaled to you.
    dive = { energy = 40, windup = 0.60, chain_windup = 0.36, links = 3,
             charge_time = 0.42, charge_speed = 1250, lock_cone = 25, lock_rate = 200,
             damage = 70, stun = 0.6, knockback = 1000,   -- per ship, per link
             recover = 0.6, cooldown = 5.0 },
}

-- slot:     plating | deflector | core | primary | heavy | rig | consumable
-- origin:   NEUTRAL | STOCK | RAKSHARI | CULTIST | COMBINE
-- tiers:    { min, max } rarity indices 1..5. Faction gear is red/purple only.
-- stats:    the item's own stats at Grey (or at `stats_at`, e.g. Rakshari at Red): {lo, hi} or a fixed number
-- family:   a rig family (rolls 2 stats from rig_stats)
-- specs:    display-only lines for the Info window
-- weapon:   how a Primary or Heavy fires (6.5 / 6.6, ArmsSystem). Numbers at Grey (Rakshari: at Red).
--           Rarity: damage x the main scale; fire rate, speed and fixed ranges
--           x the secondary scale; charge and cooldown / the secondary scale.
-- bonus_family: a Named Rig's bonus-stat pool (its sheet family).
--           Primary kind = bullet | pellets | seeker | arc | chain | flame | beam | needle
--           Heavy kind   = rail | limpet | grapple | graviton | barb
-- desc:     the long text for the Info window
-- icon:     name in assets/ui/items.png (defaults to the key)
items = {
    -- ---- PLATING (sheet: Plating) ----
    ablative_plating   = { name = "ABLATIVE PLATING",   slot = "plating", origin = "NEUTRAL",  load = 10,
                           stats = { hull = {30,40}, resist = {3,5} },
                           line = "Lots of hull, little resistance.",
                           desc = "Sacrificial slabs bolted over the hull. They burn away instead of you. Heavy: best on a hull that can carry it." },
    hardened_plating   = { name = "HARDENED PLATING",   slot = "plating", origin = "NEUTRAL",  load = 11,
                           stats = { hull = {12,18}, resist = {9,12} },
                           line = "Resistance first.",
                           desc = "Dense alloy plate. Less hull than ablative, but every hit lands softer. Resistance multiplies with a Heavy's own 20%." },
    composite_plating  = { name = "COMPOSITE PLATING",  slot = "plating", origin = "NEUTRAL",  load = 5,
                           stats = { hull = {18,24}, resist = {5,7} },
                           line = "Half the load: what a Light can afford.",
                           desc = "Layered composite. Half the weight of the other plates: the plating a light hull can carry and still dodge." },
    spiked_ram_plating = { name = "SPIKED RAM PLATING", slot = "plating", origin = "RAKSHARI", load = 15, tiers = { 4, 5 }, stats_at = 4,
                           stats = { hull = {35,50}, resist = {8,11}, melee = {25,35}, thorns = {30,45} },
                           line = "Most hull, melee damage and thorns. Heaviest.",
                           desc = "A spiked prow frame welded over the hull, Rakshari style. Melee hits (bash, ram, hits on stunned enemies) do more, and part of every melee hit you take goes back to the attacker. You pay for the spikes in load." },

    -- ---- DEFLECTOR (sheet: Deflector). Capacity is flat, not a % of hull. ----
    combine_deflector  = { name = "COMBINE DEFLECTOR",  slot = "deflector", origin = "NEUTRAL", load = 4,
                           stats = { shield_cap = {28,38}, shield_regen = 6, shield_delay = 3, shield_break = 6 },
                           line = "A balanced regenerating shield.",
                           desc = "Combine standard issue. Regenerates after 3 s without a hit. A hit bigger than the shield pops it: the rest reaches the hull at 50%." },
    bastion_ward       = { name = "BASTION WARD",       slot = "deflector", origin = "NEUTRAL", load = 8,
                           stats = { shield_cap = {45,55}, shield_regen = 4, shield_delay = 4, shield_break = 8 },
                           line = "Big buffer, slow to come back.",
                           desc = "A heavy ward generator. The biggest neutral shield, and the slowest to recover once it breaks." },
    flicker_shield     = { name = "FLICKER SHIELD",     slot = "deflector", origin = "NEUTRAL", load = 2.5,
                           stats = { shield_cap = {15,20}, shield_regen = 12, shield_delay = 1.5, shield_break = 3 },
                           line = "Tiny, tops up between hits.",
                           desc = "A cheap flicker field. Barely holds a ram, but it's back up between bursts of chip fire." },
    scrap_bulwark      = { name = "SCRAP BULWARK",      slot = "deflector", origin = "RAKSHARI", load = 10, tiers = { 4, 5 }, stats_at = 4,
                           stats = { shield_cap = {30,40} },
                           line = "Welded scrap. Never regenerates; scrap you pick up repairs it.",
                           desc = "A layer of welded scrap that soaks hits like a shield. It never regenerates on its own: each scrap cube you pick up repairs 2. Pairs with a Magnet Coil." },
    bloodrage_inhibitor = { name = "BLOODRAGE INHIBITOR", slot = "deflector", origin = "RAKSHARI", load = 6, tiers = { 4, 5 }, stats_at = 4,
                           line = "No shield: a rage meter. More damage and speed, less defence.",
                           desc = "Rage 0-100 in 4 stages, fed by hits, melee, kills and damage taken. Each stage: +6% damage, +4% thrust, faster recovery, but +6% damage taken and -12% poise. Drains after 2.5 s without gain." },
    grudge_engine      = { name = "GRUDGE ENGINE",      slot = "deflector", origin = "CULTIST", load = 5, tiers = { 4, 5 }, stats_at = 4,
                           line = "Hits are held as grudge; deal damage to win it back.",
                           desc = "60% of every hit is held as grudge for 4 s. Damage you deal wins it back 1:1 (melee x2). What you don't win back becomes real damage." },

    -- ---- CORE (sheet: Core). Multipliers become % and cuts (x0.95 drain = +5 cut). ----
    stock_drive_core   = { name = "STOCK DRIVE CORE",   slot = "core", origin = "STOCK", load = 0, stock = true,
                           line = "Always fitted until replaced.",
                           desc = "The frame's own drive. No bonuses, no drawbacks." },
    combine_standard_core = { name = "COMBINE STANDARD CORE", slot = "core", origin = "NEUTRAL", load = 3,
                           stats = { thrust = 5, turbo_drain_cut = 5, energy = 10, regen = 5, dash_cost_cut = 5 },
                           line = "Safe upgrade, no downside.",
                           desc = "A Combine drive core. A little better at everything, worse at nothing. The yardstick." },
    interceptor_core   = { name = "INTERCEPTOR CORE",   slot = "core", origin = "NEUTRAL", load = 2,
                           stats = { thrust = 20, turbo_power = 10, turbo_drain_cut = 15, energy = -20, regen = 15, dash_cost_cut = 20, weapon_energy_cut = -25 },
                           line = "Moving is cheap, fighting is expensive.",
                           desc = "Built for hit-and-run. Fast and cheap to fly, but a smaller tank and every shot costs a quarter more energy. Best on a Light." },
    long_haul_reactor  = { name = "LONG-HAUL REACTOR",  slot = "core", origin = "NEUTRAL", load = 6,
                           stats = { thrust = -15, turbo_power = -10, energy = 35, regen = 25 },
                           line = "Fighting is cheap, moving is expensive.",
                           desc = "A big slow reactor. A deep tank and strong regen for long fights, beams and shields. Sluggish to fly. Best on a Heavy." },
    afterburner_core   = { name = "AFTERBURNER CORE",   slot = "core", origin = "NEUTRAL", load = 4,
                           stats = { turbo_power = 30, turbo_drain_cut = -30, regen = -5 },
                           line = "Turbo x3.25, drains the tank fast.",
                           desc = "Turbo 2.5x becomes 3.25x. It empties the tank just as fast." },
    phase_drive        = { name = "PHASE DRIVE",        slot = "core", origin = "NEUTRAL", load = 3,
                           stats = { thrust = -5, dash_cost_cut = -15, dash_dist = 20, iframes = 25 },
                           line = "Longer dash, more i-frames; dodges cost more.",
                           desc = "Dash distance +20% and the class's own i-frame window +25%. Each dodge costs more energy." },
    pre_collapse_fusion_core = { name = "PRE-COLLAPSE FUSION CORE", slot = "core", origin = "NEUTRAL", load = 5,
                           stats = { thrust = 10, turbo_power = 10, energy = 20, regen = 40 },
                           line = "Biggest tank, fastest regen. Chokes below 20% energy.",
                           desc = "Old tech. The biggest tank and the fastest regen. Below 20% energy it chokes: thrust x0.7 until you refill past 50%. Never run it dry." },
    ganked_ram_drive   = { name = "GANKED RAM-DRIVE",   slot = "core", origin = "RAKSHARI", load = 8, tiers = { 4, 5 }, stats_at = 4,
                           stats = { thrust = 10, turbo_drain_cut = -10, regen = -5 },
                           line = "A cyan BASH on its own key (LCtrl / Mouse 4).",
                           desc = "The Rakshari bash, yours: LCtrl winds up a cyan crescent at the prow, then lunges. The lunge steers onto a ship in front of you; the hit does 120 (melee), stuns 1 s, rips out barbs, and you stop, bounce back and get 0.4 s of i-frames. Smashes small rocks. 30 energy, 3 s cooldown." },
    blood_dive_drive   = { name = "BLOOD DIVE DRIVE",   slot = "core", origin = "RAKSHARI", load = 8, tiers = { 4, 5 }, stats_at = 4,
                           stats = { thrust = 12, turbo_drain_cut = -10, regen = -5 },
                           line = "The Berserker's 3x ram combo on its own key (LCtrl / Mouse 4).",
                           desc = "The Berserker's chained ram, yours: LCtrl winds up the amber glow and lane, then charges; it re-aims at your cursor and charges again, three times. Each link hits every ship in its path for 70 (melee), stuns, shoves and rips out barbs; impact i-frames on every hit. Smashes small rocks. 40 energy, 5 s cooldown." },

    -- ---- PRIMARY (LMB) (sheet: Hardpoints) ----
    plasma_repeater    = { name = "PLASMA REPEATER",    slot = "primary", origin = "STOCK", load = 0, stock = true,
                           line = "The reliable middle.",
                           specs = { {"DAMAGE","25"}, {"INTERVAL","0.20 S"}, {"ENERGY / SHOT","6"}, {"HEAT / SHOT","5"}, {"SPEED","800 PX/S"} },
                           desc = "The default primary. No spread, no gimmick. A purple one is a real endgame pick." },
    twin_autocannon    = { name = "TWIN AUTOCANNON",    slot = "primary", origin = "NEUTRAL", load = 3,
                           weapon = { kind = "bullet", damage = 11, interval = 0.08, energy = 3, heat = 3, speed = 950, life = 1.0, spread = 4, knockback = 12, look = "tracer" },
                           specs = { {"DAMAGE","11"}, {"INTERVAL","0.08 S"}, {"ENERGY / SHOT","3"}, {"HEAT / SHOT","3"}, {"RANGE","ENDLESS"} },
                           line = "Spray: low damage, very high rate.", desc = "Spray and pray. 4 degree spread, low damage, very high rate. Rounds fly until they leave the screen." },
    flak_scatter       = { name = "FLAK SCATTER",       slot = "primary", origin = "NEUTRAL", load = 4,
                           weapon = { kind = "pellets", pellets = 9, damage = 9, interval = 0.50, energy = 10, heat = 12, speed = 900, life = 0.55, cone = 22, knockback = 22, look = "pellet" },
                           specs = { {"DAMAGE","9 x 9"}, {"INTERVAL","0.50 S"}, {"ENERGY / SHOT","10"}, {"HEAT / SHOT","12"}, {"RANGE","ENDLESS"} },
                           line = "Basic shotgun, 22 degree fan.", desc = "A basic shotgun: 22 degree fan. Pellets fly until they leave the screen, but the fan spreads: big damage up close." },
    breacher_slug      = { name = "BREACHER SLUG",      slot = "primary", origin = "NEUTRAL", load = 5,
                           weapon = { kind = "bullet", damage = 70, interval = 0.70, energy = 10, heat = 14, speed = 1800, life = 0.8, stun = 0.35, knockback = 480, look = "slug", no_yaw = true },
                           specs = { {"DAMAGE","70"}, {"INTERVAL","0.70 S"}, {"ENERGY / SHOT","10"}, {"HEAT / SHOT","14"}, {"SPEED","1800 PX/S"} },
                           line = "Fast heavy slug that staggers.", desc = "A fast, heavy slug. Lands before enemies can sidestep and staggers them. Few shots, each one hurts." },
    seeker_pod         = { name = "SEEKER POD",         slot = "primary", origin = "NEUTRAL", load = 4,
                           weapon = { kind = "seeker", damage = 30, blast_radius = 70, blast_damage = 20, interval = 0.50, energy = 10, heat = 10, speed = 600, top_speed = 950, turn = 240, life = 3.0, lock_range = 1100, lock_cone = 70 },
                           specs = { {"DAMAGE","30 + 20 BLAST"}, {"INTERVAL","0.50 S"}, {"ENERGY / SHOT","10"}, {"HEAT / SHOT","10"} },
                           line = "Homing rockets.", desc = "Homing rockets on the Maniac's rocket logic: fuse and contact blast." },
    arc_caster         = { name = "ARC CASTER",         slot = "primary", origin = "NEUTRAL", load = 3,
                           weapon = { kind = "arc", damage = 24, interval = 0.40, energy = 9, heat = 9, speed = 900, life = 1.2, width = 140, width_end = 240, knockback = 50,
                                      orb_time = 0.12, orb_width = 14 },   -- 7.2: leaves the gun as a 14 px orb, opens into the arc over 0.12 s
                           specs = { {"DAMAGE","24"}, {"INTERVAL","0.40 S"}, {"ENERGY / SHOT","9"}, {"HEAT / SHOT","9"}, {"RANGE","~1080 PX"} },
                           line = "Crescent wave through everything. Anti-horde.", desc = "A crescent energy wave that widens from 140 to 240 px as it flies, passes through everything and hits each target once. The zone-clearer." },
    chain_coil         = { name = "CHAIN COIL",         slot = "primary", origin = "NEUTRAL", load = 3,
                           weapon = { kind = "chain", damage = 26, interval = 0.30, energy = 8, heat = 7, range = 600, aim_cone = 45, jumps = 3, jump_falloff = 0.8, jump_range = 220, stun = 0.08 },
                           specs = { {"DAMAGE","26"}, {"INTERVAL","0.30 S"}, {"RANGE","600 PX"}, {"JUMPS","3 AT 80%"} },
                           line = "Instant lightning; jumps to 3 more targets.", desc = "An instant lightning bolt, 600 px. Jumps to 3 more targets within 220 px at 80% damage." },
    ember_thrower      = { name = "EMBER THROWER",      slot = "primary", origin = "NEUTRAL", load = 4,
                           weapon = { kind = "flame", dps = 100, range = 420, cone = 22, heat_per_s = 26, energy_per_s = 10, tick = 0.1, burn_dps = 10, burn_time = 3, burn_stacks = 3 },
                           specs = { {"DAMAGE","100/S + BURN"}, {"RANGE","420 PX"}, {"HEAT","26/S"} },
                           line = "Flamethrower; burn stacks.", desc = "A short flame stream. Burn stacks to 3 and melts tanky targets. Sets off magma rocks." },
    cutter_beam        = { name = "CUTTER BEAM",        slot = "primary", origin = "NEUTRAL", load = 5,
                           weapon = { kind = "beam", dps = 40, dps_max = 140, ramp = 2.5, range = 1100, heat_per_s = 35, energy_per_s = 16, width = 6, tick = 0.1,
                                        ramp_grace = 0.3, ramp_decay = 0.25, ramp_decay_step = 0.25, magnet = 3,
                                        focus = 70 },   -- 7.2: two or more guns: their beams meet this far ahead, then go on as one
                           specs = { {"DAMAGE","40 -> 140/S"}, {"RANGE","1100 PX"}, {"HEAT","35/S"} },
                           line = "Beam; damage ramps x3.5 on one target.", desc = "A long beam, 1100 px. Damage ramps x3.5 over 2.5 s on one target. Slip off and it decays instead of resetting; it bends slightly toward the target it's ramping on." },
    void_needler       = { name = "VOID NEEDLER",       slot = "primary", origin = "NEUTRAL", load = 2, salvage = "material_void_residue",
                           weapon = { kind = "needle", damage = 12, interval = 0.15, energy = 5, heat = 4, speed = 900, life = 1.5, burst = 20, burst_delay = 1.0, tear_count = 5, tear_damage = 60, tear_radius = 110 },
                           specs = { {"DAMAGE","12 + 20 BURST"}, {"INTERVAL","0.15 S"} },
                           line = "Sticky needles; 5 open a Void tear. Corrupts.", desc = "Needles stick and burst after 1 s. Five on one target open a Void tear. Void-touched: while fitted, corruption eats 1% of max hull every 10 s (down to 40%). Only a Corruption Disruptor clears it." },
    scrapcannon        = { name = "SCRAPCANNON",        slot = "primary", origin = "RAKSHARI", load = 6, tiers = { 4, 5 }, stats_at = 4,
                           weapon = { kind = "bullet", damage = 20, interval = 0.16, energy = 4, heat = 6, speed = 850, life = 1.2, spread = 2, knockback = 30, scrap_bonus = 0.10, scrap_cap = 0.60, look = "molten" },
                           specs = { {"DAMAGE","20 (+10% PER 100 SCRAP)"}, {"INTERVAL","0.16 S"}, {"SPEED","850 PX/S"} },
                           line = "+10% damage per 100 scrap carried.", desc = "Damage +10% per 100 scrap you carry, up to +60%. Hoard and hit hard." },
    gutter_flak        = { name = "GUTTER FLAK",        slot = "primary", origin = "RAKSHARI", load = 7, tiers = { 4, 5 }, stats_at = 4,
                           weapon = { kind = "pellets", pellets = 10, damage = 10, interval = 0.55, energy = 8, heat = 16, charged_heat = 26, speed = 900, life = 0.55, cone = 26, knockback = 26, look = "scrap",
                                      charge = 0.5, charge_damage = 0.6, ricochet = 1, ricochet_damage = 0.3, auto_charge = true },
                           specs = { {"DAMAGE","10 x 10"}, {"INTERVAL","0.55 S"}, {"CHARGED","+60% DMG, RICOCHET 30%"} },
                           line = "Tap: a shotgun blast. Hold: charged blasts, again and again.", desc = "A tap fires a plain blast. Hold fire and it charges for 0.5 s and fires itself at full charge, again and again: hot pellets, +60% damage, and every pellet that lands ricochets once in a random direction for 30% of its damage. Pellets fly until they leave the screen." },

    -- ---- HEAVY (RMB) ----
    rift_bolt          = { name = "RIFT BOLT",          slot = "heavy", origin = "STOCK", load = 0, stock = true,
                           specs = { {"DAMAGE","130 (+50 BURST)"}, {"CHARGE / CD","0.5 / 2.0 S"}, {"ENERGY","40"}, {"HEAT","52"} },
                           line = "Charge, release, detonate.", desc = "The default heavy. Charge, release, detonate in flight. Detonate on a rock and it hunts." },
    rail_lance         = { name = "RAIL LANCE",         slot = "heavy", origin = "NEUTRAL", load = 6,
                           weapon = { kind = "rail", damage = 160, charge = 0.9, cooldown = 2.2, energy = 30, heat = 40, range = 1800, falloff = 0.15, knockback = 600, stun = 0.5, recoil = 40 },
                           specs = { {"DAMAGE","160"}, {"CHARGE / CD","0.9 / 2.2 S"}, {"RANGE","1800 PX, INSTANT"}, {"PIERCE","-15% PER TARGET"} },
                           line = "A real railgun: an instant line, pierces everything small.", desc = "Hold RMB 0.9 s; it fires when full. An instant line to 1800 px: 160 to the first thing, 15% less for each one after it. Pierces ships and small or medium rocks; a large rock or a structure stops it. Heavy recoil." },
    limpet_charge      = { name = "LIMPET CHARGE",      slot = "heavy", origin = "NEUTRAL", load = 4,
                           weapon = { kind = "limpet", damage = 90, blast_radius = 110, count = 3, energy = 12, heat = 10, cooldown = 0.4, speed = 700, life = 0.8, tap = 0.22, knockback = 380 },
                           specs = { {"DAMAGE","90 AOE EACH"}, {"CHARGES","3"} },
                           line = "Plant up to 3, detonate together.", desc = "Hold RMB to throw a charge; it sticks to ships, rocks and wrecks. Tap RMB to set them all off. Throwing a 4th sets the 3 off and starts a new set." },
    grapple_harpoon    = { name = "GRAPPLE HARPOON",    slot = "heavy", origin = "NEUTRAL", load = 5,
                           weapon = { kind = "grapple", damage = 15, cooldown = 1.5, energy = 10, heat = 6, speed = 1500, range = 560, reel = 480, min_length = 70, max_hold = 10,
                                      swing_max = 1400, detach = 60,
                                      -- 7.2: the SWING. These are light enough to swing round the ship; anything
                                      -- else is heavy (hold RMB to reel, mass decides who moves).
                                      swing_kinds = { "WARDOG", "RAIDER", "MANIAC", "BERSERKER" }, swing_max_radius = 30,
                                      swing_length = 150,   -- px past its hull, off the nose
                                      swing_accel = 5200,   -- px/s^2 at most (less for heavier loads): the lag that makes it whip
                                      swing_drag = 0.35,    -- share of the speed you give it that pushes the ship back
                                      swing_turn = 0.6,     -- how much a heavy load slows the turn
                                      throw_boost = 1.25,   -- the throw: its swing speed x this (capped at swing_max)
                                      hurl_time = 1.4 },    -- a thrown ship is a projectile this long
                           specs = { {"DAMAGE","15 + IMPACT"}, {"COOLDOWN","1.5 S"}, {"THROW","UP TO 1400 PX/S"} },
                           line = "Hook it, spin it round, sling it.", desc = "Hold RMB to fire the hook and keep hold. A small ship (Wardog, Raider, Maniac, Berserker) or a small or medium rock is swung on the chain: turn the ship and it whips round you; let go of RMB and it's slung off at the speed you spun it. Whatever it slams into takes damage by its speed, and so does it. Anything bigger: holding reels in, mass decides who moves, letting go unhooks." },
    graviton_manipulator = { name = "GRAVITON MANIPULATOR", slot = "heavy", origin = "NEUTRAL", load = 6,
                           weapon = { kind = "graviton", grab_range = 250, grab_cone = 60, max_radius = 30, hold_distance = 40, drain = 8, energy = 15, heat = 20, launch = 1400, cooldown = 1.0,
                                      grab_kinds = { "WARDOG" },   -- 7.2: ships it can hold (they panic: panic_drain x the drain)
                                      panic_drain = 1.6, hurl_time = 1.4,
                                      pulse_damage = 20, pulse_radius = 300, pulse_knockback = 1500, pulse_charge = 0.5, pulse_energy = 15,
                                      pulse_stagger = 0.6 },       -- 7.2: tumble severity at full charge (stagger_resist still applies)
                           specs = { {"DAMAGE","KINETIC"}, {"LAUNCH","1400 PX/S"}, {"PULSE","20, 300 PX, STAGGER"} },
                           line = "Gravity gun: hold a rock, a rocket or a Wardog, launch it; or a pulse.", desc = "Hold RMB to grab a small or medium rock, a live enemy rocket or a Wardog within 250 px and hold it as a shield (a Wardog thrashes to get free and costs more to hold); let go to launch it at 1400 px/s. A flung Wardog damages whatever it hits by its speed. Nothing to grab: holding RMB charges a pulse that goes off on release, knocking every ship round you into a tumble and shoving even big hulls, breaking any bash or ram it catches." },
    barb_thrower       = { name = "BARB THROWER",       slot = "heavy", origin = "RAKSHARI", load = 6, tiers = { 4, 5 }, stats_at = 4,
                           weapon = { kind = "barb", damage = 10, count = 3, spread = 12, speed = 1000, life = 0.7, energy = 12, heat = 10, cooldown = 1.2, per_barb = 0.10, rip = 25, max_barbs = 9 },
                           specs = { {"DAMAGE","3 x 10"}, {"PER BARB","+10% MELEE TAKEN"}, {"RIP","25 EACH"} },
                           line = "Sticky barbs; your next melee hit rips them out.", desc = "Three sticky barbs. Each makes your melee 10% harder on that hull. Your next ram, bash or parry hit rips them all out for 25 each." },

    -- ---- RIGS: families (roll 2 stats from rig_stats) ----
    rig_cogitator      = { name = "COGITATOR",      slot = "rig", origin = "NEUTRAL", load = 1, family = "cogitator",      line = "Primary damage, fire rate, bolt speed." },
    rig_rift_lens      = { name = "RIFT LENS",      slot = "rig", origin = "NEUTRAL", load = 1, family = "rift_lens",      line = "Heavy damage, charge time, blast radius." },
    rig_coolant_loop   = { name = "COOLANT LOOP",   slot = "rig", origin = "NEUTRAL", load = 1, family = "coolant_loop",   line = "Heat capacity, cooling, vent window." },
    rig_capacitor      = { name = "CAPACITOR",      slot = "rig", origin = "NEUTRAL", load = 1, family = "capacitor",      line = "Energy pool, regen, turbo drain, dash cost." },
    rig_gyro           = { name = "GYRO",           slot = "rig", origin = "NEUTRAL", load = 1, family = "gyro",           line = "Thrust, turn rate." },
    rig_bulkhead_brace = { name = "BULKHEAD BRACE", slot = "rig", origin = "NEUTRAL", load = 1, family = "bulkhead_brace", line = "Max hull, resistance, poise." },
    rig_reflex_loom    = { name = "REFLEX LOOM",    slot = "rig", origin = "NEUTRAL", load = 1, family = "reflex_loom",    line = "Parry window, dash i-frames." },
    rig_ward_tuner     = { name = "WARD TUNER",     slot = "rig", origin = "NEUTRAL", load = 1, family = "ward_tuner",     line = "Shield capacity, regen, delay." },
    rig_ram_brace      = { name = "RAM BRACE",      slot = "rig", origin = "NEUTRAL", load = 1, family = "ram_brace",      line = "Kinetic, ram and bash damage." },
    rig_magnet_coil    = { name = "MAGNET COIL",    slot = "rig", origin = "NEUTRAL", load = 1, family = "magnet_coil",    line = "Magnet radius." },
    rig_hunters_charm  = { name = "HUNTER'S CHARM", slot = "rig", origin = "NEUTRAL", load = 1, family = "hunters_charm",  line = "Scrap gain." },
    rig_load_frame     = { name = "LOAD FRAME",     slot = "rig", origin = "NEUTRAL", load = 1, family = "load_frame",     line = "Load capacity +%." },
    rig_cargo_rack     = { name = "CARGO RACK",     slot = "rig", origin = "NEUTRAL", load = 1, family = "cargo_rack",     line = "Extra cargo slots." },

    -- ---- RIGS: named (rarity-gated; the effect is the reward) ----
    hunters_tally      = { name = "HUNTER'S TALLY",    slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "hunters_charm", tiers = { 3, 5 }, line = "Clean kills stack scrap gain. A hit resets it." },
    echo_cogitator     = { name = "ECHO COGITATOR",    slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "cogitator", tiers = { 4, 5 }, line = "Energy guns: every 6th shot fires twice (plasma, arc, chain; the Cutter doubles every 6th tick)." },
    vent_choir         = { name = "VENT CHOIR",        slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "coolant_loop", tiers = { 4, 5 }, line = "A perfect vent releases a stun pulse." },
    static_hoard       = { name = "STATIC HOARD",      slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "capacitor", tiers = { 4, 5 }, line = "Banks energy past full (shown past the bar). Rift and Rail spend it as damage; turbo and dash can draw on it." },
    rift_siphon        = { name = "RIFT AMPLIFIER",    slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "rift_lens", tiers = { 4, 5 }, line = "Bigger Rift bolt; hits splash 50% around; overload catches from further." },
    afterimage_coil    = { name = "AFTERIMAGE COIL",   slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "reflex_loom", tiers = { 4, 5 }, line = "Perfect dodge leaves a decoy that drifts the other way for 1.2 s." },
    drift_gyro         = { name = "DRIFT GYRO",        slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "gyro", tiers = { 4, 5 }, line = "Keep the dodge's speed and slide." },
    grave_magnet       = { name = "GRAVE MAGNET",      slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "magnet_coil", tiers = { 4, 5 }, line = "Stronger magnet; 15% of hits rip 1-2 scrap loose." },
    last_breath_relay  = { name = "LAST BREATH RELAY", slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "bulkhead_brace", tiers = { 4, 5 }, line = "First lethal hit leaves 1 HP, then 5 s untouchable: endless energy, no heat. Once per level." },
    combine_black_box  = { name = "COMBINE BLACK BOX", slot = "rig", origin = "NEUTRAL", load = 1, bonus_family = "hunters_charm", tiers = { 5, 5 }, line = "On death one fitted item returns to the Hub." },
    whisper_lattice    = { name = "WHISPER LATTICE",   slot = "rig", origin = "NEUTRAL", load = 1, salvage = "material_void_residue", bonus_family = "reflex_loom", tiers = { 5, 5 }, line = "Every dodge slows the world 0.5-1 s; you stay at full speed. Corrupts." },
    hollow_heart       = { name = "HOLLOW HEART",      slot = "rig", origin = "NEUTRAL", load = 1, salvage = "material_void_residue", bonus_family = "bulkhead_brace", tiers = { 5, 5 }, line = "+25% damage while hull is at 40% or more; max HP -15%.",
                           stats = { hull = -15 }, stats_at = 5 },
    trophy_rig         = { name = "TROPHY RIG",        slot = "rig", origin = "RAKSHARI", load = 1, bonus_family = "ram_brace", tiers = { 4, 5 }, line = "Parry, kinetic and melee kills: +2% fire rate and thrust each (max 5). Lost on the next level or after 1 min out of HUNT." },
    bloodseeker_gland  = { name = "BLOODSEEKER GLAND", slot = "rig", origin = "RAKSHARI", load = 1, bonus_family = "ram_brace", tiers = { 4, 5 }, line = "+10% damage per enemy within 1000 px (max 30%). +10% heat; enemies see you further." },
    kennel_rig         = { name = "KENNEL RIG",        slot = "rig", origin = "RAKSHARI", load = 1, tiers = { 5, 5 }, line = "Every 50 scrap picked up releases 2 mini-Wardogs (max 2) in your colours." },

    -- ---- CONSUMABLES (the belt) ----
    -- craft = scrap cost in the inventory's fabricator (CRAFT slide-out). Template numbers.
    repair_kit   = { name = "REPAIR KIT",         slot = "consumable", origin = "COMBINE", load = 0, stack = 5, craft = 150,
                     line = "Mends half the hull, slowly. No guns or parry while it runs.",
                     desc = "Mends 50% of max hull over 10 s in HUNT (5 s in CRUISE). While it runs the ship crawls and can't shoot or parry, but can dodge. Any hit stops it, and the rest of the kit is lost." },
    -- Placeholder numbers until the sheet sets them.
    fusion_cell  = { name = "FUSION ENERGY CELL", slot = "consumable", origin = "COMBINE", load = 0, stack = 3, craft = 90,
                     restore = 0.5, regen_boost = 1.6, boost_time = 8.0,
                     line = "Half your energy back, then faster energy regen.",
                     desc = "Restores half the energy pool at once, then energy regen x1.6 for 8 s." },
    -- 6.8b
    coolant_flask = { name = "COOLANT FLASK",    slot = "consumable", origin = "COMBINE", load = 0, stack = 3, craft = 80,
                     line = "Dumps all the heat at once, even under COOLANT LOCK.",
                     desc = "Dumps all weapon heat at once, even with the guns locked. No Overdrive: that stays the vent's reward." },
    corruption_disruptor = { name = "CORRUPTION DISRUPTOR", slot = "consumable", origin = "COMBINE", load = 0, stack = 2, craft = 160,
                     line = "Clears the Void's corruption: your max hull comes back.",
                     desc = "Void gear (the Void Needler, the Whisper Lattice) corrupts the pilot while it's fitted: max hull shrinks 1% every 10 s, down to 40%. This clears all of it. Nothing else does." },
    drone_worker = { name = "DRONE WORKER",       slot = "consumable", origin = "COMBINE", load = 0, stack = 3, craft = 200,
                     heal = 0.35, heal_time = 6.0,
                     line = "A faster heal that doesn't slow you down.",
                     desc = "A small repair drone circles the ship and mends 35% of max hull over 6 s. You keep flying and fighting. Hits don't stop it." },

    -- ===== MATERIALS (7.0) =====================================================
    -- What SCRAP gives besides scrap. No use yet: kept for the crafting to come.
    -- They stack in the hold, never drop as loot, and scrap for `value` each.
    material_alloy        = { name = "SCRAP ALLOY",       slot = "material", origin = "NEUTRAL", load = 0, stack = 20, tiers = { 1, 1 }, value = 4,
                     line = "Cut and pressed hull metal. Kept for crafting.",
                     desc = "What plating, cores and the ballistic, explosive and utility guns break down into. It does nothing yet: crafting will use it. Scrap it for 4 scrap each." },
    material_circuits     = { name = "SALVAGED CIRCUITS", slot = "material", origin = "NEUTRAL", load = 0, stack = 20, tiers = { 1, 1 }, value = 6,
                     line = "Boards, coils and emitter cores. Kept for crafting.",
                     desc = "What deflectors, rigs and the energy guns break down into. It does nothing yet: crafting will use it. Scrap it for 6 scrap each." },
    material_void_residue = { name = "VOID RESIDUE",      slot = "material", origin = "NEUTRAL", load = 0, stack = 20, tiers = { 1, 1 }, value = 10,
                     line = "Something that shouldn't stay still. Kept for crafting.",
                     desc = "What Void gear and every Void-touched (Purple) item leave behind. It does nothing yet: crafting will use it. Scrap it for 10 scrap each." },
}

-- Dev menu: STOCK THE HOLD. A mixed hold for testing the screen.
inventory_test_kit = {
    { item = "spiked_ram_plating", tier = 4 }, { item = "ablative_plating", tier = 1 },
    { item = "combine_deflector", tier = 2 },  { item = "interceptor_core", tier = 3 },
    { item = "long_haul_reactor", tier = 3 },  { item = "rig_gyro", tier = 5 },
    { item = "rig_capacitor", tier = 1 },      { item = "rig_cogitator", tier = 3 },
    { item = "rig_coolant_loop", tier = 4 },   { item = "plasma_repeater", tier = 4 },
    { item = "arc_caster", tier = 3 },         { item = "rail_lance", tier = 2 },
    { item = "kennel_rig", tier = 5 },         { item = "gutter_flak", tier = 4 },
    { item = "fusion_cell", count = 2 },       { item = "drone_worker", count = 1 },
    { item = "hardened_plating", tier = 5 },   { item = "rig_bulkhead_brace", tier = 3 },
}
