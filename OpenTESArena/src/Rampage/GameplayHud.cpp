#include "GameplayHud.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

#include "../Assets/CFAFile.h"
#include "../Assets/IMGFile.h"
#include "../Rendering/Window.h"
#include "../UI/TextRenderUtils.h"
#include "components/vfs/manager.hpp"

namespace
{
    using namespace Rampage;
    constexpr int ScannerX = 252, ScannerY = 106, VitalsY = 164;

    // G.EXE 3f0b reads two 4-pixel glyphs per byte, 48 bytes per scanline.
    void loadHudFont(FontDefinition &font)
    {
        Buffer<std::byte> data;
        if (!VFS::Manager::get().read("SMTXT.IMG", &data) || data.getCount() != 6 * 48)
        {
            throw std::runtime_error("Invalid retail HUD font SMTXT.IMG");
        }
        font.name = "SMTXT.IMG";
        font.characterHeight = 6;
        font.characters.init(96);
        for (int i = 0; i < font.characters.getCount(); ++i)
        {
            font.charIDs.emplace(std::string(1, static_cast<char>(32 + i)), i);
            auto &glyph = font.characters[i];
            glyph.init(4, 6);
            for (int y = 0; y < 6; ++y)
            {
                const int bits = i == 0 ? 0 : std::to_integer<int>(data[y * 48 + (i - 1) / 2]);
                const int mask = (i % 2 == 1) ? 0x80 : 0x08;
                for (int x = 0; x < 4; ++x)
                {
                    glyph.set(x, y, (bits & (mask >> x)) != 0);
                }
            }
        }
    }

    ScopedUiTextureRef makeTexture(Renderer &renderer, int w, int h, const uint8_t *indices = nullptr,
                                   const Palette *palette = nullptr)
    {
        const int id = renderer.createUiTexture(w, h);
        if (id < 0)
        {
            throw std::runtime_error("Could not allocate a Rampage HUD texture");
        }
        ScopedUiTextureRef texture(id, renderer);
        if (indices && !renderer.populateUiTexture(id, {reinterpret_cast<const std::byte *>(indices), w * h}, palette))
        {
            throw std::runtime_error("Could not upload retail HUD artwork");
        }
        return texture;
    }

    Span2D<uint32_t> clearTexture(ScopedUiTextureRef &texture)
    {
        auto locked = texture.lockTexels();
        if (!locked.isValid())
        {
            throw std::runtime_error("Could not update a Rampage HUD texture");
        }
        auto pixels = locked.getTexels32();
        pixels.fill(0);
        return pixels;
    }

    void fill(Span2D<uint32_t> pixels, int x, int y, int w, int h, Color color)
    {
        for (int row = y; row < y + h; ++row)
        {
            std::fill_n(&pixels.get(x, row), w, color.toRGBA());
        }
    }

    void label(Span2D<uint32_t> pixels, const FontDefinition &font, int x, int y, std::string_view text, Color color)
    {
        const TextRenderShadowInfo shadow(-1, 1, Colors::Black);
        TextRenderUtils::drawTextLine(text, font, x, y, color, nullptr, &shadow, pixels);
    }
} // namespace

Rampage::GameplayHud::GameplayHud(Renderer &renderer, const Level &level)
{
    loadHudFont(font);
    for (size_t i = 0; i < Weapons.size(); ++i)
    {
        const auto &gun = Weapons[i];
        auto &art = weaponArt[i];
        CFAFile raise, muzzle;
        const auto load = [&](CFAFile &clip, const char *name, int count, std::vector<ScopedUiTextureRef> &textures) {
            if (!clip.init(name) || clip.getImageCount() != count)
                throw std::runtime_error(std::string("Invalid retail weapon animation ") + name);
            for (int j = 0; j < count; ++j)
                textures.emplace_back(makeTexture(renderer, clip.getWidth(), clip.getHeight(), clip.getPixels(j), &level.palette));
        };
        load(raise, gun.raiseFile, gun.raiseFrames, art.raise);
        load(muzzle, gun.muzzleFile, 1 + gun.firingFrames, art.muzzle);
        const auto state = [&](const std::string &name, const CFAFile &clip, const char *file, int first, int count, int step) {
            const int index = art.definition.addState(name.c_str(), count * ActorSystem::Tick);
            for (int j = 0; j < count; ++j)
                art.definition.addFrame(index, TextureAsset(file, first + j * step), clip.getWidth(), clip.getHeight(),
                                        clip.getXOffset(), clip.getYOffset());
        };
        state(WeaponAnimationUtils::STATE_UNSHEATHING, raise, gun.raiseFile, 0, gun.raiseFrames, 1);
        state(WeaponAnimationUtils::STATE_IDLE, muzzle, gun.muzzleFile, 0, 1, 1);
        state(WeaponAnimationUtils::STATE_FIRING, muzzle, gun.muzzleFile, 1, gun.firingFrames, 1);
        state(WeaponAnimationUtils::STATE_SHEATHING, raise, gun.raiseFile, gun.raiseFrames - 1, gun.raiseFrames, -1);
    }
    IMGFile image;
    if (!image.init("TARGET.IMG"))
    {
        throw std::runtime_error("Could not read the retail target frame");
    }
    targetFrame = {makeTexture(renderer, image.getWidth(), image.getHeight(), image.getPixels(), &level.palette),
                   {image.getXOffset(), image.getYOffset()}};
    for (size_t type = 0; type < portraits.size(); ++type)
    {
        const auto &name = level.actors.definitions[type].targetPortrait;
        if (name.empty())
        {
            continue;
        }
        CFAFile cfa;
        if (!cfa.init(name.c_str()))
        {
            throw std::runtime_error("Could not read retail target portrait " + name);
        }
        for (int i = 0; i < cfa.getImageCount(); ++i)
        {
            portraits[type].push_back(
                {makeTexture(renderer, cfa.getWidth(), cfa.getHeight(), cfa.getPixels(i), &level.palette),
                 {cfa.getXOffset(), cfa.getYOffset()}});
        }
    }
    readouts = makeTexture(renderer, ScreenWidth, 60);
    vitals = makeTexture(renderer, 14, ScreenHeight - VitalsY);
    scanner = makeTexture(renderer, ScreenWidth - ScannerX, ScreenHeight - ScannerY);
}

void Rampage::GameplayHud::drawMap(Span2D<uint32_t> pixels, const Level &level, const MapView &map) const
{
    // Retail 350d draws 32 by 32 cells, with increasing map X going to the left.
    const auto &pal = level.palette;
    fill(pixels, 0, 8, 66, 66, pal[0x41]);
    fill(pixels, 1, 9, 64, 64, pal[0x46]);
    for (int j = 0; j < 32; ++j)
    {
        for (int i = 0; i < 32; ++i)
        {
            const int x = map.cell.x - 16 + i, y = map.cell.y - 16 + j;
            if (!level.contains(x, y))
            {
                continue;
            }
            Color color = Colors::Black;
            const int tile = level.wallTexture(x, y);
            if (level.isDoor(x, y))
            {
                if (level.doors.at(y * level.width + x).stateType == VoxelDoorAnimationStateType::Closed)
                {
                    color = pal[0x40];
                }
            }
            else if (tile >= 0)
            {
                if (tile == level.stairsUp)
                {
                    color = pal[0x1B];
                }
                else if (tile == level.stairsDown)
                {
                    color = pal[0xF8];
                }
                else
                {
                    continue;
                }
            }
            fill(pixels, 63 - 2 * i, 9 + 2 * j, 2, 2, color);
        }
    }
    constexpr int dx[] = {0, -2, -2, -2, 0, 2, 2, 2};
    constexpr int dy[] = {2, 2, 0, -2, -2, -2, 0, 2};
    fill(pixels, 31, 41, 2, 2, pal[14]);
    fill(pixels, 31 + dx[map.direction], 41 + dy[map.direction], 2, 2, pal[6]);
    label(pixels, font, 6, 67, "X:" + std::to_string(map.cell.x) + " Y:" + std::to_string(map.cell.y), pal[4]);
}

Span<const RenderElement2D> Rampage::GameplayHud::draw(const Level &level, const Camera &camera, const HudState &state,
                                                       const Window &window)
{
    const ActorSystem &actors = level.actors;
    const auto &pal = level.palette;
    const PlayerStats &stats = actors.stats;
    const std::array counts = {stats.score, stats.ammunition, stats.shells,
                               stats.scatter, stats.concussion, stats.highExplosive};
    const bool access = level.requiresAccessCard() && stats.accessThrough >= level.number;
    const bool automatic = actors.weapon.info().automatic;
    if (counts != lastReadouts || access != lastAccess || automatic != lastAutomatic || state.notice != lastNotice)
    {
        auto pixels = clearTexture(readouts);
        label(pixels, font, 5, 4, level.name, pal[4]);
        constexpr const char *names[] = {"SCORE: ", "AMMO: ", "SHEL: ", "SCAT: ", "CONC: ", "HIEX: "};
        const std::array colors = {4, automatic ? 14 : 4, 8, 8, 8, 8};
        for (size_t i = 0; i < counts.size(); ++i)
        {
            label(pixels, font, 5, 10 + static_cast<int>(i) * 6, names[i] + std::to_string(counts[i]), pal[colors[i]]);
        }
        if (access) label(pixels, font, 10, 52, "ACCESS", pal[4]);
        if (!state.notice.text.empty())
        {
            // Retail 33a6 centers the message in a 43-character field starting at x=81.
            const int x = 81 + 4 * ((43 - static_cast<int>(state.notice.text.size())) / 2);
            label(pixels, font, x, 29, state.notice.text, pal[state.notice.color]);
        }
        readouts.unlockTexels();
        lastReadouts = counts;
        lastAccess = access;
        lastAutomatic = automatic;
        lastNotice = state.notice;
    }

    const Int2 heights(std::clamp((stats.health + 3) / 4, 0, 25), std::clamp(stats.totalArmor() / 32, 0, 25));
    if (heights != lastVitals)
    {
        auto pixels = clearTexture(vitals);
        const auto bar = [&](int x, int height, Color color, const char *name) {
            fill(pixels, x - 1, 1, 4, 1, color);
            if (height > 0)
            {
                fill(pixels, x, 26 - height, 3, height, color);
                TextRenderUtils::drawTextLine(name, font, x, 27, color, nullptr, nullptr, pixels);
            }
        };
        bar(4, heights.x, pal[2], "H");
        bar(8, heights.y, pal[1], "A");
        vitals.unlockTexels();
        lastVitals = heights;
    }

    // Use the engine's classic pixel scale, anchoring each group to its viewport edge after resize.
    elements.clear();
    const Rect canvas = window.getLetterboxRect();
    const Int2 size = window.getPixelDimensions();
    const int right = size.x - canvas.getRight(), bottom = size.y - canvas.getBottom();
    const auto add = [&](const ScopedUiTextureRef &texture, Int2 at, int dx, int dy) {
        Rect dest = window.originalToNative(Rect(at.x, at.y, texture.getWidth(), texture.getHeight()));
        dest.x += dx;
        dest.y += dy;
        elements.emplace_back(texture.get(), dest);
    };
    const auto &gun = actors.weapon;
    const auto &art = weaponArt[static_cast<size_t>(gun.type)];
    const auto &frame = art.definition.frames[WeaponAnimationUtils::getFrameIndex(gun.animation, art.definition)];
    Int2 gunAt(frame.xOffset, frame.yOffset);
    if (state.walking)
    {
        constexpr int bobX[] = {0, -1, -1, -2, -2, -1, -1, 0, 0, 1, 1, 2, 2, 1, 1, 0};
        constexpr int bobY[] = {1, 2, 3, 4, 3, 2, 1, 0, 1, 2, 3, 4, 3, 2, 1, 0};
        gunAt = gunAt + Int2(bobX[state.bobPhase], bobY[state.bobPhase]);
    }
    const int pose = gun.animation.currentStateIndex;
    const auto &clip = pose == EquippedWeapon::Raising || pose == EquippedWeapon::Lowering ? art.raise : art.muzzle;
    add(clip[frame.textureAsset.index], gunAt, 0, bottom);

    ScannerView view{std::nullopt, -1, 0, gun.type};
    if (state.showTarget && state.target >= 0)
    {
        const auto &target = actors.instances[state.target];
        const auto &frames = portraits[static_cast<int>(target.type)];
        if (!frames.empty())
        {
            view.target = state.target;
            view.health = target.health;
            add(targetFrame.texture, targetFrame.offset, right, bottom);
            const auto &portrait = frames[actors.ticks % frames.size()];
            add(portrait.texture, portrait.offset, right, bottom);
        }
    }
    if (view.target < 0 && state.showMap)
    {
        const int heading = static_cast<int>(std::lround(128.0 - camera.angle * (256.0 / std::numbers::pi)));
        view.map = MapView{
            {static_cast<int>(camera.x), static_cast<int>(camera.y)}, ((heading + 16) & 511) >> 6, level.wallRevision};
    }
    if (view != lastScanner)
    {
        auto pixels = clearTexture(scanner);
        if (view.map)
        {
            drawMap(pixels, level, *view.map);
        }
        else if (view.target >= 0)
        {
            const Actor &target = actors.instances[view.target];
            if (view.health > 0)
            {
                fill(pixels, 2, 72 - target.maxHealth(), 3, target.maxHealth(), pal[1]);
                fill(pixels, 2, 72 - view.health, 3, view.health, pal[4]);
            }
            label(pixels, font, 9, 65, target.type == ActorType::Skimmer ? "Skimmer" : "Seeker", pal[4]);
        }
        label(pixels, font, 30, 83, gun.info().name, pal[4]);
        scanner.unlockTexels();
        lastScanner = view;
    }
    add(readouts, {0, 0}, -canvas.x, -canvas.y);
    add(vitals, {0, VitalsY}, -canvas.x, bottom);
    add(scanner, {ScannerX, ScannerY}, right, bottom);
    return elements;
}
