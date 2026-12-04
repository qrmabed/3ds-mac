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
} // namespace Korys
