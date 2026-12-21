-- Void Hunter ship. Drop this file in the game's ships/ folder.
return {
    format = "voidhunter.ship.v1",
    name   = "HEAVY-6",
    class  = "heavy",
    hull = { {-42,2}, {-20,-34}, {20,-34}, {42,4}, {24,34}, {-24,34}, },
    mounts = { guns = { 1, 2, 3, 0, }, drives = { 4, }, spinal = 1, rift_shared = false },
    model = { {-21,-34}, {-14,-34}, {-14,-43}, {-7,-46}, {-10,-41}, {-9,-34}, {-0,-34}, {6,-34}, {7,-40}, {5,-46}, {12,-44}, {12,-34}, {20,-34}, {23,-38}, {31,-39}, {38,-35}, {48,-19}, {51,-9}, {51,-0}, {47,4}, {42,4}, {40,15}, {41,22}, {39,29}, {36,34}, {31,39}, {25,39}, {13,34}, {0,34}, {-14,34}, {-20,38}, {-28,40}, {-32,38}, {-37,33}, {-39,27}, {-41,20}, {-39,14}, {-42,2}, {-49,1}, {-50,-6}, {-49,-16}, {-44,-26}, {-37,-34}, {-29,-38}, },
    paint = {
        hull = "#FF3232FF", outline = "#FF8686FF",
        plasma = "#FF9776FF", thrust = "#3CA0FFB4",
        turbo = "#B4DCFFDC", dodge = "#00DCFFE6",
        parry = "#00FFC8FF", cockpit = "#B4F5FFEB",
        homing = "#00FFC8FF",
    },
    decals = {
    },
    cockpit = { style = "none", x = 0, y = -6, w = 13, h = 17, angle = 0 },
}
