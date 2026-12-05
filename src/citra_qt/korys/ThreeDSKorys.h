// korys kool konsoles: the 3DS app's own pieces (see common/DESIGN.md).
#pragma once
#include "KonsoleHome.h"

namespace Korys {
// Reads a 3DS game (.3ds/.cci/.cxi/.3dsx/.app): its name, title id and its own 48x48 icon.
// A .cia is not read here (ok=false, no error): it goes to the install step instead (see citra_qt.cpp).
Konsole::GameInfo Read3DS(const QString& path);

// Title id of the application inside a .cia, 0 when it isn't one (an update, DLC, a system title...).
quint64 CIAApplicationId(const QString& path);

// "scale=2x renderer=Vulkan shaders=async vsync=1 ...": the settings that matter for speed, for the play log.
QString Summary();

// Mods (common/DESIGN.md, "Mods"): LayeredFS mods (romfs/, exefs/, code.ips) go to load/mods/<title id>, texture
// packs to load/textures/<title id>. Azahar reads one of each per game, so the others wait, switched off, in
// load/mods-off/<title id>/<name> and load/textures-off/<title id>/<name>; switching one on swaps the folders.
// texturesOn runs on the UI thread when a texture pack goes in (it turns on Azahar's custom textures).
Konsole::Mods Mods(std::function<void()> texturesOn);

// Test aids (env, Linux test runs): KONSOLE_TEST_MENUS=<s> prints the menu bar after s seconds, then clicks the
// items in KONSOLE_TEST_TRIGGER ("Settings…,Back to Home"), 2 s apart. KONSOLE_TEST_DROP="<s>:<path>@<x>,<y>;…"
// drops a file on Home at x,y after s seconds; KONSOLE_TEST_RIGHTCLICK="<s>@<x>,<y>" right-clicks there.
// KONSOLE_TEST_PAD=<s> plugs in a pretend controller 4 s after open and pulls it out s seconds later.
void TestHooks(class QMenuBar* bar, QWidget* home);
} // namespace Korys
