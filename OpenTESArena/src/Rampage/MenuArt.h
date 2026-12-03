#pragma once

#include "Scene.h"

struct FontDefinition;

namespace Rampage
{
    bool tryLoadScreen(const char *name, Frame &frame, Palette *colors = nullptr);
    Frame loadMenu(const char *name, Palette *colors = nullptr);
    Frame makeVtecMenu(const VtecParts &parts, bool showList, const FontDefinition &font);
    Frame makeVictoryMenu(const Level &level, const FontDefinition &font);
}
