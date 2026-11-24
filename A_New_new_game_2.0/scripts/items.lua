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
}

-- Rarity. Catalogue numbers are written at Blue; `scale` stretches an upside
-- away from zero (and shrinks a downside). `bonus` = extra stats rolled.
rarity = {
    { key = "grey",   name = "JUNK-RIGGED",   rakshari = "",                      color = { 138, 143, 150 }, text = { 164, 169, 176 }, scale = 0.85, bonus = 0 },
    { key = "bone",   name = "SALVAGE",       rakshari = "",                      color = { 230, 221, 200 }, text = { 230, 221, 200 }, scale = 0.93, bonus = 0 },
    { key = "blue",   name = "COMBINE ISSUE", rakshari = "",                      color = {  47,  91, 216 }, text = { 127, 156, 242 }, scale = 1.00, bonus = 0 },
    { key = "red",    name = "HUNTER-GRADE",  rakshari = "BLOODWORK",             color = { 179,  32,  42 }, text = { 236,  90,  98 }, scale = 1.08, bonus = 1 },
    { key = "purple", name = "VOID-TOUCHED",  rakshari = "VOID-WARPED BLOODWORK", color = { 138,  63, 209 }, text = { 189, 140, 242 }, scale = 1.16, bonus = 2 },
}

-- -----------------------------------------------------------------------------
-- RIG STATS (sheet: Rig Stats). Range per tier: grey, bone, blue, red, purple.
-- A family rig rolls 2 stats from its family. Red/Purple items of ANY slot roll
-- `bonus` extra stats from this whole pool (shield stats only on Deflectors
-- and Ward Tuners). "_cut" stats are reductions: +8 = 8% less.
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
}

-- slot:     plating | deflector | core | primary | heavy | rig | consumable
-- origin:   NEUTRAL | STOCK | RAKSHARI | CULTIST | COMBINE
-- tiers:    { min, max } rarity indices 1..5. Faction gear is red/purple only.
-- stats:    the item's own stats at Blue (or at `stats_at`): {lo, hi} or a fixed number
-- family:   a rig family (rolls 2 stats from rig_stats)
-- specs:    display-only lines for the Info window (weapons until the weapons stage)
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
                           line = "Adds a RAM on its own key: windup, charge, smash.",
                           desc = "Hold LCtrl: 0.6 s windup, 0.45 s charge, 60 damage and a 900 shove; smashes small rocks. 30 energy, 4 s cooldown. No i-frames. Purple chains 2 rams." },

    -- ---- PRIMARY (LMB) (sheet: Hardpoints) ----
    plasma_repeater    = { name = "PLASMA REPEATER",    slot = "primary", origin = "STOCK", load = 0, stock = true,
                           line = "The reliable middle.",
                           specs = { {"DAMAGE","25"}, {"INTERVAL","0.20 S"}, {"ENERGY / SHOT","6"}, {"HEAT / SHOT","5"}, {"SPEED","800 PX/S"} },
                           desc = "The default primary. No spread, no gimmick. A purple one is a real endgame pick." },
    twin_autocannon    = { name = "TWIN AUTOCANNON",    slot = "primary", origin = "NEUTRAL", load = 3,
                           specs = { {"DAMAGE","11"}, {"INTERVAL","0.08 S"}, {"ENERGY / SHOT","3"}, {"HEAT / SHOT","3"}, {"SPEED","950 PX/S"} },
                           line = "Spray: low damage, very high rate.", desc = "Spray and pray. 6 degree spread, low damage, very high rate." },
    flak_scatter       = { name = "FLAK SCATTER",       slot = "primary", origin = "NEUTRAL", load = 4,
                           specs = { {"DAMAGE","6 x 7"}, {"INTERVAL","0.55 S"}, {"ENERGY / SHOT","10"}, {"HEAT / SHOT","12"} },
                           line = "Basic shotgun, 25 degree cone.", desc = "A basic shotgun: 25 degree cone, point-blank." },
    breacher_slug      = { name = "BREACHER SLUG",      slot = "primary", origin = "NEUTRAL", load = 5,
                           specs = { {"DAMAGE","55"}, {"INTERVAL","0.75 S"}, {"ENERGY / SHOT","10"}, {"HEAT / SHOT","14"}, {"SPEED","1600 PX/S"} },
                           line = "Fast heavy slug that staggers.", desc = "A fast, heavy slug. Lands before enemies can sidestep and staggers them. Few shots, each one hurts." },
    seeker_pod         = { name = "SEEKER POD",         slot = "primary", origin = "NEUTRAL", load = 4,
                           specs = { {"DAMAGE","30 + 20 BLAST"}, {"INTERVAL","0.60 S"}, {"ENERGY / SHOT","10"}, {"HEAT / SHOT","10"} },
                           line = "Homing rockets.", desc = "Homing rockets on the Maniac's rocket logic: fuse and contact blast." },
    arc_caster         = { name = "ARC CASTER",         slot = "primary", origin = "NEUTRAL", load = 3,
                           specs = { {"DAMAGE","16"}, {"INTERVAL","0.45 S"}, {"ENERGY / SHOT","9"}, {"HEAT / SHOT","9"} },
                           line = "Crescent wave through everything. Anti-horde.", desc = "A crescent energy wave, about 120 px wide, that passes through everything and hits each target once." },
    chain_coil         = { name = "CHAIN COIL",         slot = "primary", origin = "NEUTRAL", load = 3,
                           specs = { {"DAMAGE","18"}, {"INTERVAL","0.30 S"}, {"RANGE","380 PX"}, {"JUMPS","2 AT 70%"} },
                           line = "Instant lightning; jumps to 2 more targets.", desc = "An instant lightning bolt. Jumps to 2 more targets within 160 px." },
    ember_thrower      = { name = "EMBER THROWER",      slot = "primary", origin = "NEUTRAL", load = 4,
                           specs = { {"DAMAGE","40/S + BURN"}, {"RANGE","260 PX"}, {"HEAT","30/S"} },
                           line = "Flamethrower; burn stacks.", desc = "A short flame stream. Burn stacks to 3 and melts tanky targets. Sets off magma rocks." },
    cutter_beam        = { name = "CUTTER BEAM",        slot = "primary", origin = "NEUTRAL", load = 5,
                           specs = { {"DAMAGE","30 -> 120/S"}, {"RANGE","900 PX"}, {"HEAT","35/S"} },
                           line = "Beam; damage ramps x4 on one target.", desc = "A long beam. Damage ramps x4 over 3 s on one target and resets when it slips off." },
    void_needler       = { name = "VOID NEEDLER",       slot = "primary", origin = "NEUTRAL", load = 2,
                           specs = { {"DAMAGE","12 + 20 BURST"}, {"INTERVAL","0.15 S"} },
                           line = "Sticky needles; 5 open a Void tear.", desc = "Needles stick and burst after 1 s. Five on one target open a Void tear. The Void notices you." },
    scrapcannon        = { name = "SCRAPCANNON",        slot = "primary", origin = "RAKSHARI", load = 6, tiers = { 4, 5 },
                           specs = { {"DAMAGE","20 (+10% PER 100 SCRAP)"}, {"INTERVAL","0.16 S"}, {"SPEED","850 PX/S"} },
                           line = "+10% damage per 100 scrap carried.", desc = "Damage +10% per 100 scrap you carry, up to +60%. Hoard and hit hard." },
    gutter_flak        = { name = "GUTTER FLAK",        slot = "primary", origin = "RAKSHARI", load = 7, tiers = { 4, 5 },
                           specs = { {"DAMAGE","6 x 9"}, {"INTERVAL","0.60 S"}, {"CHARGED","+60% DMG, RICOCHET"} },
                           line = "Charged shotgun; pellets ricochet once.", desc = "Hold fire to charge: hotter pellets, +60% damage, +50% range, and each ricochets once." },

    -- ---- HEAVY (RMB) ----
    rift_bolt          = { name = "RIFT BOLT",          slot = "heavy", origin = "STOCK", load = 0, stock = true,
                           specs = { {"DAMAGE","130 (+50 BURST)"}, {"CHARGE / CD","0.5 / 2.0 S"}, {"ENERGY","40"}, {"HEAT","52"} },
                           line = "Charge, release, detonate.", desc = "The default heavy. Charge, release, detonate in flight. Detonate on a rock and it hunts." },
    rail_lance         = { name = "RAIL LANCE",         slot = "heavy", origin = "NEUTRAL", load = 6,
                           specs = { {"DAMAGE","110"}, {"CHARGE / CD","0.7 / 2.2 S"}, {"PIERCE","2"}, {"SPEED","2200 PX/S"} },
                           line = "Sniper; pierces 2; heavy recoil.", desc = "A sniper rail. Pierces 2 enemies. The recoil kicks the nose." },
    limpet_charge      = { name = "LIMPET CHARGE",      slot = "heavy", origin = "NEUTRAL", load = 4,
                           specs = { {"DAMAGE","90 AOE EACH"}, {"CHARGES","3"} },
                           line = "Plant up to 3, detonate together.", desc = "Plant up to 3 charges on enemies, rocks or wrecks; tap RMB to set them all off." },
    grapple_harpoon    = { name = "GRAPPLE HARPOON",    slot = "heavy", origin = "NEUTRAL", load = 5,
                           specs = { {"DAMAGE","15"}, {"COOLDOWN","1.5 S"} },
                           line = "Reel, swing like a mace, fling.", desc = "Hook anything. Mass decides who moves. Lock the chain to swing it like a mace; tap to fling." },
    graviton_manipulator = { name = "GRAVITON MANIPULATOR", slot = "heavy", origin = "NEUTRAL", load = 6,
                           specs = { {"DAMAGE","KINETIC"}, {"LAUNCH","1400 PX/S"} },
                           line = "Gravity gun: hold a rock as a shield, launch it.", desc = "Grab a small or medium object within 250 px, hold it as a shield, launch it." },
    barb_thrower       = { name = "BARB THROWER",       slot = "heavy", origin = "RAKSHARI", load = 6, tiers = { 4, 5 },
                           specs = { {"DAMAGE","3 x 10"}, {"PER BARB","+8% MELEE TAKEN"} },
                           line = "Sticky barbs; your next bash rips them out.", desc = "Three sticky barbs. Your next bash or ram rips them all out for 15 each." },

    -- ---- RIGS: families (roll 2 stats from rig_stats) ----
    rig_cogitator      = { name = "COGITATOR",      slot = "rig", origin = "NEUTRAL", load = 1, family = "cogitator",      line = "Plasma damage, fire rate, bolt speed." },
    rig_rift_lens      = { name = "RIFT LENS",      slot = "rig", origin = "NEUTRAL", load = 1, family = "rift_lens",      line = "Rift damage, charge time, burst radius." },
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
    hunters_tally      = { name = "HUNTER'S TALLY",    slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 3, 5 }, line = "Clean kills stack scrap gain. A hit resets it." },
    echo_cogitator     = { name = "ECHO COGITATOR",    slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "Every 6th plasma bolt fires twice." },
    vent_choir         = { name = "VENT CHOIR",        slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "A perfect vent releases a stun pulse." },
    static_hoard       = { name = "STATIC HOARD",      slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "Banks energy past full for the next Rift." },
    rift_siphon        = { name = "RIFT SIPHON",       slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "Rift detonation refunds energy per enemy." },
    afterimage_coil    = { name = "AFTERIMAGE COIL",   slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "Perfect dodge leaves a decoy." },
    drift_gyro         = { name = "DRIFT GYRO",        slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "Keep the dodge's speed and slide." },
    grave_magnet       = { name = "GRAVE MAGNET",      slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "Magnet pulls small rocks too." },
    last_breath_relay  = { name = "LAST BREATH RELAY", slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 4, 5 }, line = "First lethal hit leaves 1 HP, once per level." },
    combine_black_box  = { name = "COMBINE BLACK BOX", slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 5, 5 }, line = "On death one fitted item returns to the Hub." },
    whisper_lattice    = { name = "WHISPER LATTICE",   slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 5, 5 }, line = "Telegraphs earlier; corruption rises faster." },
    hollow_heart       = { name = "HOLLOW HEART",      slot = "rig", origin = "NEUTRAL", load = 1, tiers = { 5, 5 }, line = "+25% damage below 40% hull; max HP -15%.",
                           stats = { hull = -15 }, stats_at = 5 },
    trophy_rig         = { name = "TROPHY RIG",        slot = "rig", origin = "RAKSHARI", load = 1, tiers = { 4, 5 }, line = "Parry and kinetic kills stack fire rate and thrust." },
    bloodseeker_gland  = { name = "BLOODSEEKER GLAND", slot = "rig", origin = "RAKSHARI", load = 1, tiers = { 4, 5 }, line = "+10% damage with an enemy close; more heat." },
    kennel_rig         = { name = "KENNEL RIG",        slot = "rig", origin = "RAKSHARI", load = 1, tiers = { 5, 5 }, line = "Two mini-Wardogs harass your target." },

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
    drone_worker = { name = "DRONE WORKER",       slot = "consumable", origin = "COMBINE", load = 0, stack = 3, craft = 200,
                     heal = 0.35, heal_time = 6.0,
                     line = "A faster heal that doesn't slow you down.",
                     desc = "A small repair drone circles the ship and mends 35% of max hull over 6 s. You keep flying and fighting. Hits don't stop it." },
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
