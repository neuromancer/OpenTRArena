#include "MenuArt.h"

#include <algorithm>
#include <stdexcept>

#include "../Assets/CIFFile.h"
#include "../Assets/IMGFile.h"
#include "../UI/TextRenderUtils.h"

namespace
{
    void drawIndexed(Span2D<uint32_t> pixels, const Palette &colors, int left, int top, int width, int height, const uint8_t *src)
    {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const uint8_t index = src[y * width + x];
                if (index != 0) pixels.set(left + x, top + y, colors[index].toRGBA());
            }
    }

    void drawOverlay(Span2D<uint32_t> pixels, const Palette &colors, const std::string &name)
    {
        IMGFile img;
        if (!img.init(name.c_str()) || img.getXOffset() < 0 || img.getYOffset() < 0 ||
            img.getXOffset() + img.getWidth() > pixels.getWidth() || img.getYOffset() + img.getHeight() > pixels.getHeight())
            throw std::runtime_error("Invalid menu overlay " + name);
        drawIndexed(pixels, colors, img.getXOffset(), img.getYOffset(), img.getWidth(), img.getHeight(), img.getPixels());
    }
}

bool Rampage::tryLoadScreen(const char *name, Frame &frame, Palette *colors)
{
    IMGFile img;
    if (!img.init(name) || img.getWidth() != ScreenWidth || img.getHeight() != ScreenHeight || !img.getPalette())
        return false;
    Palette palette = *img.getPalette();
    palette[0].a = 255; // Index zero is opaque in full-screen artwork.
    if (colors) *colors = palette;
    std::transform(img.getPixels(), img.getPixels() + frame.size(), frame.begin(),
                   [&](uint8_t index) { return palette[index].toRGBA(); });
    return true;
}

Rampage::Frame Rampage::loadMenu(const char *name, Palette *colors)
{
    Frame frame;
    if (!tryLoadScreen(name, frame, colors)) throw std::runtime_error(std::string("Invalid retail menu ") + name);
    return frame;
}

Rampage::Frame Rampage::makeVictoryMenu(const Level &level)
{
    Palette palette;
    Frame result = loadMenu("SCORE.MNU", &palette);
    Span2D<uint32_t> pixels(result.data(), ScreenWidth, ScreenHeight);
    FontDefinition font;
    if (!font.init("FONT.DAT")) throw std::runtime_error("Cannot load the retail score font");
    const auto text = [&](int x, int y, const std::string &value, int color) {
        TextRenderUtils::drawTextLine(value, font, x, y, palette[color], nullptr, nullptr, pixels);
    };
    const auto &stats = level.actors.stats;
    text(163, 4, std::to_string(level.number), 15);
    text(226, 4, std::to_string(stats.score), 15);

    // Score callback 4ce9 places W00..07 and E00..05 at their embedded offsets.
    constexpr Int2 labels[] = {{137,43},{137,68},{137,94},{137,120},{137,145},{137,172},{310,39},{310,66},
                               {226,108},{304,108},{304,141},{226,141},{226,177},{304,177}};
    const auto entry = [&](int index, const std::string &name, const std::string &value) {
        drawOverlay(pixels, palette, name);
        const auto pos = labels[index];
        text(pos.x + 1 - TextRenderUtils::getLinePixelWidth(value, font), pos.y - 8, value, 0x70);
    };
    for (size_t i = 0; i < stats.accuracy.size(); ++i)
    {
        const auto &a = stats.accuracy[i];
        if (a.shots) entry(i, "W0" + std::to_string(i) + ".IMG", std::to_string(100ULL * a.hits / a.shots) + "%");
    }
    for (int i = 0; i < static_cast<int>(ActorType::MetaNode); ++i)
        if (stats.kills[i]) entry(8 + i, "E0" + std::to_string(i) + ".IMG", std::to_string(stats.kills[i]));
    return result;
}

Rampage::Frame Rampage::makeVtecMenu(const VtecParts &parts, bool showList)
{
    Palette colors;
    Frame frame = loadMenu("VTEC.MNU", &colors);
    Span2D<uint32_t> pixels(frame.data(), ScreenWidth, ScreenHeight);
    // Retail 50fd overlays VTEC00..13 at their embedded offsets for each acquired bit.
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (!parts.test(i)) continue;
        const auto name = std::string(i < 10 ? "VTEC0" : "VTEC") + std::to_string(i) + ".IMG";
        drawOverlay(pixels, colors, name);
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
                drawIndexed(pixels, colors, 30 + col * 8, 20 + row * 8, 8, 8, tiles.getPixels(3 * slice(row, 16) + slice(col, 20)));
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
