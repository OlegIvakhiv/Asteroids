#pragma once

// Makes relative paths like "assets/..." and "scripts/..." work no matter
// where the game was started from (a shortcut, a terminal in another folder,
// a file manager on Linux). Call once, first thing in main().
namespace app {

// Debug builds: switch to the source tree (live Lua editing + F5 reload).
// Otherwise: switch to the folder holding the executable, if it has scripts/.
// Does nothing when neither applies, so old behaviour is the fallback.
void enterDataDir();

} // namespace app
