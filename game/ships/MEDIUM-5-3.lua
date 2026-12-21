-- Void Hunter ship. Drop this file in the game's ships/ folder.
return {
    format = "voidhunter.ship.v1",
    name   = "MEDIUM-5",
    class  = "light",
    hull = { {-14,16}, {0,-34}, {14,16}, {8,26}, {-8,26}, },
    mounts = { guns = { 1, }, drives = { 3, }, spinal = 1, rift_shared = true },
    model = { {0,-48}, {3,-32}, {8,-12}, {15,12}, {20,21}, {12,24}, {9,30}, {0,28}, {-9,30}, {-12,24}, {-20,21}, {-15,12}, {-8,-12}, {-3,-32}, },
    paint = {
        hull = "#2864FFFF", outline = "#1496BEFF",
        plasma = "#0002FFFF", thrust = "#0082FFB4",
        turbo = "#C140FFDC", dodge = "#0FDEFFE6",
        parry = "#04FFC8FF", cockpit = "#00DCFFEB",
        homing = "#9700FFFF",
    },
    decals = {
    },
    plates = {
        { shape = { {-0.5,-0.478591}, {0.5,-0.5}, {0.299884,0.374768}, {-0.202955,0.5}, }, x = 9.62548, y = -10.5318, w = 31.6767, h = 6.11873, angle = 61.8336, ink = "tone", shade = 0.730949, color = "#7CF8FFFF", accent = true, over = true, mirror = true, thickness = 0 },
        { shape = { {-0.5,-0.478591}, {0.5,-0.5}, {0.299884,0.374768}, {-0.202955,0.5}, }, x = 9.14713, y = -4.41222, w = 31.6767, h = 6.11873, angle = 61.8336, ink = "tone", shade = 0.612847, color = "#FFFFFFFF", accent = true, over = true, mirror = true, thickness = 0 },
        { shape = { {-0.5,-0.478591}, {0.5,-0.5}, {0.299884,0.374768}, {-0.202955,0.5}, }, x = 8.66878, y = 1.46819, w = 31.6767, h = 6.11873, angle = 61.8336, ink = "tone", shade = 1.25147, color = "#FFFFFFFF", accent = true, over = true, mirror = true, thickness = 0 },
        { shape = { {-0.238636,0.177012}, {-0.5,-0.5}, {-0.12521,-0.420759}, {0.5,0.5}, }, x = 21.5768, y = 34.4475, w = 19.3047, h = 16.3626, angle = 57.8656, ink = "tone", shade = 0.792186, color = "#FFFFFFFF", accent = true, over = false, mirror = true, thickness = 0 },
        { shape = { {-0.21951,0.29038}, {-0.347435,0.466701}, {-0.5,-0.5}, {-0.217323,-0.166883}, {-0.0464585,0.000586722}, {0.135873,-0.0540961}, {0.5,-0.106052}, {0.282709,0.233955}, {0.00717111,0.5}, }, x = -28.1997, y = 7.51021, w = 29.8508, h = 8.03439, angle = 286.987, ink = "tone", shade = 0.728762, color = "#1496BEFF", accent = true, over = true, mirror = true, thickness = 0 },
        { shape = { {9.47957e-09,-0.5}, {0.313436,0.225225}, {0.5,0.5}, {9.47957e-09,-0.126126}, {-0.5,0.5}, {-0.313436,0.225225}, }, x = -1.93715e-07, y = -28.6274, w = 20.435, h = 26.5483, angle = 0, ink = "tone", shade = 0.433508, color = "#1496BEFF", accent = true, over = true, mirror = false, thickness = 0 },
        { shape = { {-0.5,-0.478591}, {0.5,-0.5}, {0.299884,0.374768}, {-0.202955,0.5}, }, x = 9.75219, y = 21.0749, w = 31.6767, h = 6.11873, angle = 91.2143, ink = "tone", shade = 1.25147, color = "#FFFFFFFF", accent = true, over = false, mirror = true, thickness = 0 },
    },
    cockpit = { style = "none", x = 0.0721165, y = -15.4554, w = 7.88242, h = 25.6264, angle = 0 },
}
