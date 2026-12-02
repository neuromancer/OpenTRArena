#pragma once

#include "Scene.h"

namespace Rampage
{
    Frame loadMenu(const char *name, Palette *colors = nullptr);
    Frame makeVtecMenu(const VtecParts &parts, bool showList);
    Frame makeVictoryMenu(const Level &level);
}
