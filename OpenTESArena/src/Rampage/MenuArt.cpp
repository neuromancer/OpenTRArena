#include "MenuArt.h"

#include <algorithm>
#include <stdexcept>

#include "../Assets/CIFFile.h"
#include "../Assets/IMGFile.h"
#include "../Assets/NineSlice.h"
#include "../Math/Rect.h"
#include "../Rendering/ArenaRenderUtils.h"
#include "../UI/TextAlignment.h"
#include "../UI/TextRenderUtils.h"

namespace
{
    void drawIndexed(Span2D<uint32_t> pixels, const Palette &colors, int left, int top, Span2D<const uint8_t> src)
    {
        for (int y = 0; y < src.getHeight(); ++y)
            for (int x = 0; x < src.getWidth(); ++x)
            {
                const uint8_t index = src.get(x, y);
                if (index != 0) pixels.set(left + x, top + y, colors[index].toRGBA());
            }
    }

    void drawOverlay(Span2D<uint32_t> pixels, const Palette &colors, const std::string &name)
    {
        IMGFile img;
        if (!img.init(name.c_str()) || img.getXOffset() < 0 || img.getYOffset() < 0 ||
            img.getXOffset() + img.getWidth() > pixels.getWidth() || img.getYOffset() + img.getHeight() > pixels.getHeight())
            throw std::runtime_error("Invalid menu overlay " + name);
        drawIndexed(pixels, colors, img.getXOffset(), img.getYOffset(), {img.getPixels(), img.getWidth(), img.getHeight()});
    }

    void drawDialogFrame(Span2D<uint32_t> pixels, const Palette &colors)
    {
        CIFFile frame;
        if (!frame.init("PART8X8.CIF")) throw std::runtime_error("Cannot load the dialog frame");
        std::array<Span2D<const uint8_t>, 9> tiles;
        for (int i = 0; i < static_cast<int>(tiles.size()); ++i)
            tiles[i].init(frame.getPixels(i), frame.getWidth(i), frame.getHeight(i));

        TextureUtils::draw9SlicedTiles(tiles, pixels.getWidth(), pixels.getHeight(),
            [&](const auto &tile, int x, int y) { drawIndexed(pixels, colors, x, y, tile); });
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

void Rampage::drawMenuMessage(Frame &frame, const Palette &colors, const FontDefinition &font, std::string_view text, int color)
{
    constexpr int lineSpacing = 1;
    const auto lines = TextRenderUtils::getTextLines(text);
    const auto size = TextRenderUtils::makeTextureGenInfo(lines, font, std::nullopt, lineSpacing);
    if (!size.isValid()) return;
    const int cols = std::min((size.width + 15) / 8, ScreenWidth / 8);
    const int rows = std::min((size.height + 15) / 8, ScreenHeight / 8);
    const Rect bounds(ArenaRenderUtils::SCREEN_CENTER, cols * 8, rows * 8);
    Span2D<uint32_t> pixels(frame.data(), ScreenWidth, ScreenHeight);
    const auto dialog = pixels.slice(bounds.x, bounds.y, bounds.width, bounds.height);
    drawDialogFrame(dialog, colors);
    TextRenderUtils::drawTextLines(lines, font, 0, 0, colors[color], &colors, TextAlignment::MiddleCenter,
                                   lineSpacing, nullptr, false, dialog);
}

Rampage::Frame Rampage::makeVictoryMenu(const Level &level, const FontDefinition &font)
{
    Palette palette;
    Frame result = loadMenu("SCORE.MNU", &palette);
    Span2D<uint32_t> pixels(result.data(), ScreenWidth, ScreenHeight);
    const auto &stats = level.actors.stats;
    TextRenderUtils::drawTextLine(std::to_string(level.number), font, 163, 4, palette[15], nullptr, nullptr, pixels);
    TextRenderUtils::drawTextLine(std::to_string(stats.score), font, 226, 4, palette[15], nullptr, nullptr, pixels);

    // Score callback 4ce9 places W00..07 and E00..05 at their embedded offsets.
    constexpr Int2 labels[] = {{137,43},{137,68},{137,94},{137,120},{137,145},{137,172},{310,39},{310,66},
                               {226,108},{304,108},{304,141},{226,141},{226,177},{304,177}};
    const auto entry = [&](int index, const std::string &name, const std::string &value) {
        drawOverlay(pixels, palette, name);
        const auto pos = labels[index];
        const std::string_view lines[] = { value };
        TextRenderUtils::drawTextLines(lines, font, 0, 0, palette[0x70], nullptr, TextAlignment::TopRight, 0,
                                       nullptr, false, pixels.slice(0, pos.y - 8, pos.x + 1, font.characterHeight));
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

Rampage::Frame Rampage::makeVtecMenu(const VtecParts &parts, bool showList, const FontDefinition &font)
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
        // Retail 515e opens this 168x136 dialog at (30,20), using the 3x3 tiles installed at 3a1f.
        drawDialogFrame(pixels.slice(30, 20, 168, 136), colors);
        TextRenderUtils::drawTextLine("V-TEC COMPONENTS", font, 66, 24, colors[14], nullptr, nullptr, pixels);
        std::string list;
        for (size_t i = 0; i < names.size(); ++i)
        {
            list += "\n\t"; // Leave the first row for the title. Each tab selects a palette index.
            list += static_cast<char>(parts.test(i) ? 4 : 8);
            list += std::to_string(i + 1) + " - " + names[i];
        }
        const auto lines = TextRenderUtils::getTextLines(list);
        TextRenderUtils::drawTextLines(lines, font, 0, 0, colors[8], &colors, TextAlignment::TopLeft, 1,
                                       nullptr, false, pixels.slice(35, 24, 158, 128));
    }
    return frame;
}
