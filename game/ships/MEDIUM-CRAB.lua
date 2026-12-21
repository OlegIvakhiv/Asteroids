-- Void Hunter ship. Drop this file in the game's ships/ folder.
return {
    format = "voidhunter.ship.v1",
    name   = "MEDIUM-CRAB",
    class  = "medium",
    hull = { {-24,-8}, {0,-34}, {24,-8}, {18,28}, {-18,28}, },
    mounts = { guns = { 1, 0, 2, }, drives = { 3, }, spinal = 1, rift_shared = false },
    model = { {0,-46}, {10,-37}, {10,-24}, {19,-25}, {24,-13}, {33,-15}, {23,2}, {29,8}, {22,14}, {20,24}, {22,39}, {8,30}, {0,34}, {-8,30}, {-22,39}, {-20,24}, {-22,14}, {-29,8}, {-23,2}, {-33,-15}, {-24,-13}, {-19,-25}, {-10,-24}, {-10,-37}, },
    paint = {
        hull = "#0047FFFF", outline = "#FFFFFFFF",
        plasma = "#00CFFFFF", thrust = "#0082FFB4",
        turbo = "#0087FFDC", dodge = "#00DCFFE6",
        parry = "#00FFC8FF", cockpit = "#A2D2DAEB",
        homing = "#00FFC8FF",
    },
    decals = {
    },
    plates = {
        { shape = { {-0.435414,-0.5}, {0.5,-0.494256}, {0.451249,0.5}, {-0.5,0.488182}, }, x = -0.0488741, y = -30.4011, w = 13.9671, h = 19.8063, angle = 88.0197, ink = "tone", shade = 0.72, color = "#FFFFFFFF", accent = false, over = true, mirror = false },
        { shape = { {-0.299538,0.5}, {-0.5,-0.131895}, {-0.258854,-0.5}, {-0.114628,-0.104079}, {3.57195e-09,-0.15385}, {0.114628,-0.104078}, {0.258854,-0.5}, {0.5,-0.131895}, {0.299538,0.5}, }, x = 22.3176, y = 21.7969, w = 26.7078, h = 12.2352, angle = 101.069, ink = "color", shade = 0.700093, color = "#FF0000FF", accent = true, over = false, mirror = true },
    },
    cockpit = { style = "none", x = 0, y = -6, w = 13, h = 17, angle = 0 },
}
