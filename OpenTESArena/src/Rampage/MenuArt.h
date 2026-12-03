#pragma once

#include <string_view>

#include "Scene.h"

struct FontDefinition;

namespace Rampage
{
    bool tryLoadScreen(const char *name, Frame &frame, Palette *colors = nullptr);
    Frame loadMenu(const char *name, Palette *colors = nullptr);
    void drawMenuMessage(Frame &frame, const Palette &colors, const FontDefinition &font, std::string_view text, int color);
    Frame makeVtecMenu(const VtecParts &parts, bool showList, const FontDefinition &font);
    Frame makeVictoryMenu(const Level &level, const FontDefinition &font);
}
