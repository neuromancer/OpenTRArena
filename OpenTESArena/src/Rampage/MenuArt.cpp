#include "MenuArt.h"

#include <algorithm>
#include <stdexcept>

#include "../Assets/CIFFile.h"
#include "../Assets/IMGFile.h"
#include "../UI/TextRenderUtils.h"

Rampage::Frame Rampage::loadMenu(const char *name, Palette *colors)
{
    IMGFile img;
    if (!img.init(name) || img.getWidth() != ScreenWidth || img.getHeight() != ScreenHeight || !img.getPalette())
        throw std::runtime_error(std::string("Invalid retail menu ") + name);
    Palette palette = *img.getPalette();
    palette[0].a = 255; // Index zero is opaque in a full-screen menu.
    if (colors) *colors = palette;
    Frame frame;
    std::transform(img.getPixels(), img.getPixels() + frame.size(), frame.begin(),
                   [&](uint8_t index) { return palette[index].toRGBA(); });
    return frame;
}

Rampage::Frame Rampage::makeVtecMenu(const VtecParts &parts, bool showList)
{
    Palette colors;
    Frame frame = loadMenu("VTEC.MNU", &colors);
    Span2D<uint32_t> pixels(frame.data(), ScreenWidth, ScreenHeight);
    const auto draw = [&](int left, int top, int width, int height, const uint8_t *src) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const uint8_t index = src[y * width + x];
                if (index != 0) pixels.set(left + x, top + y, colors[index].toRGBA());
            }
    };
    // Retail 50fd overlays VTEC00..13 at their embedded offsets for each acquired bit.
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (!parts.test(i)) continue;
        const auto name = std::string(i < 10 ? "VTEC0" : "VTEC") + std::to_string(i) + ".IMG";
        IMGFile img;
        if (!img.init(name.c_str()) || img.getXOffset() + img.getWidth() > ScreenWidth ||
            img.getYOffset() + img.getHeight() > ScreenHeight) throw std::runtime_error("Invalid schematic part " + name);
        draw(img.getXOffset(), img.getYOffset(), img.getWidth(), img.getHeight(), img.getPixels());
    }
    if (showList)
    {
        constexpr std::array<const char *, VtecPartCount> names = {
            "FORWARD RETICULE", "FOCUSING PRISM", "TRI-CARBIUM BARREL", "FIRING ACTUATOR", "M-16 TRIGGER",
            "SMARTLINK INTERFACE", "PROTONIUM CRYSTALS", "CARBON LASER PACK", "PARTICLE PHASED INDUCER",
            "LIQUID NITROGEN PUMP", "LIQUID NITROGEN", "POWER COUPLINGS", "PLASMAGEN", "MAGNETIC SHIELDING ARRAY"
        };
        FontDefinition font;
        if (!font.init("FONT.DAT")) throw std::runtime_error("Cannot load the retail component list font");
        CIFFile tiles;
        if (!tiles.init("PART8X8.CIF")) throw std::runtime_error("Cannot load the retail component list frame");
        // Retail 515e opens this 168x136 dialog at (30,20), using the 3x3 tiles installed at 3a1f.
        const auto slice = [](int pos, int last) { return pos == 0 ? 0 : (pos == last ? 2 : 1); };
        for (int row = 0; row < 17; ++row)
            for (int col = 0; col < 21; ++col)
                draw(30 + col * 8, 20 + row * 8, 8, 8, tiles.getPixels(3 * slice(row, 16) + slice(col, 20)));
        TextRenderUtils::drawTextLine("V-TEC COMPONENTS", font, 66, 24, colors[14], nullptr, nullptr, pixels);
        for (size_t i = 0; i < names.size(); ++i)
        {
            const auto line = std::to_string(i + 1) + " - " + names[i];
            TextRenderUtils::drawTextLine(line, font, 35, 24 + static_cast<int>(i + 1) * (font.characterHeight + 1),
                                          colors[parts.test(i) ? 4 : 8], nullptr, nullptr, pixels);
        }
    }
    return frame;
}
