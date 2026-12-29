#include "GameplayHud.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

#include "../Assets/CFAFile.h"
#include "../Assets/IMGFile.h"
#include "../Math/MathUtils.h"
#include "../Rendering/RendererUtils.h"
#include "../Rendering/Window.h"
#include "../UI/TextAlignment.h"
#include "../UI/TextRenderUtils.h"
#include "components/vfs/manager.hpp"

namespace
{
    using namespace Rampage;
    constexpr int ScannerX = 252, ScannerY = 106, VitalsY = 156;
    constexpr Int2 ScannerMapCenter(31, 41);
    constexpr int HintDirections = 32, HintHeight = 13;
    constexpr double HintStep = 2.0 * std::numbers::pi / HintDirections;
    const TextRenderShadowInfo HudShadow(-1, 1, Colors::Black);

    int mapDirection(double angle)
    {
        const int heading = MathUtils::roundToInt(128.0 - angle * (256.0 / std::numbers::pi));
        return ((heading + 16) & 511) >> 5; // Retail 16-way compass, zero toward +Y.
    }

    // Collect missing parts and obtain clearance before heading downstairs.
    enum class Objective { VtecPart, AccessCard, Exit };

    std::optional<Objective> objectiveAt(const Level &level, int cell)
    {
        const auto &stats = level.actors.stats;
        const Pickup item = level.pickupAt(cell);
        if (isVtecPart(item) && !stats.vtecParts.test(static_cast<int>(item) - static_cast<int>(Pickup::FirstVtecPart)))
            return Objective::VtecPart;
        if (item == Pickup::AccessCard && level.requiresAccessCard() && stats.accessThrough < level.number)
            return Objective::AccessCard;
        if (level.number < level.floorCount && level.stairDirection(cell % level.width, cell / level.width) > 0)
            return Objective::Exit;
        return std::nullopt;
    }

    // G.EXE 3f0b reads two 4-pixel glyphs per byte, 48 bytes per scanline.
    FontDefinition loadHudFont()
    {
        Buffer<std::byte> data;
        if (!VFS::Manager::get().read("SMTXT.IMG", &data) || data.getCount() != 6 * 48)
        {
            throw std::runtime_error("Invalid retail HUD font SMTXT.IMG");
        }
        FontDefinition font;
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
        return font;
    }

    const FontDefinition &getHudFont()
    {
        static const FontDefinition font = loadHudFont();
        return font;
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

    Span2D<uint32_t> clearTexture(ScopedUiTextureRef &texture, uint32_t background = 0)
    {
        auto locked = texture.lockTexels();
        if (!locked.isValid())
        {
            throw std::runtime_error("Could not update a Rampage HUD texture");
        }
        auto pixels = locked.getTexels32();
        pixels.fill(background);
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
        TextRenderUtils::drawTextLine(text, font, x, y, color, nullptr, &HudShadow, pixels);
    }

    ScopedUiTextureRef makeObjectiveHint(Renderer &renderer, const FontDefinition &font, std::string_view text, Color color)
    {
        const int width = 17 + TextRenderUtils::getLinePixelWidth(text, font);
        auto texture = makeTexture(renderer, width, HintDirections * HintHeight);
        auto pixels = clearTexture(texture, Color(0, 0, 0, 160).toRGBA());
        for (int i = 0; i < HintDirections; ++i)
        {
            auto frame = pixels.slice(0, i * HintHeight, width, HintHeight);
            const double angle = i * HintStep;
            const Double2 forward(std::sin(angle), -std::cos(angle));
            const auto point = [&](int ahead, int right) {
                return Int2(6 + MathUtils::roundToInt(ahead * forward.x - right * forward.y),
                            6 + MathUtils::roundToInt(ahead * forward.y + right * forward.x));
            };
            const Int2 tip = point(5, 0);
            for (const Int2 end : {point(-4, 0), point(1, -3), point(1, 3)})
                for (const Int2 p : MathUtils::bresenhamLine(end, tip))
                    frame.set(p.x, p.y, color.toRGBA());
            label(frame, font, 15, 3, text, color);
        }
        texture.unlockTexels();
        return texture;
    }
} // namespace

ScopedUiTextureRef Rampage::makeHudLabel(Renderer &renderer, std::string_view text, Color color)
{
    const auto &font = getHudFont();
    const auto lines = TextRenderUtils::getTextLines(text);
    const auto size = TextRenderUtils::makeTextureGenInfo(lines, font, HudShadow, 0);
    auto texture = makeTexture(renderer, size.width, size.height);
    TextRenderUtils::drawTextLines(lines, font, 0, 0, color, nullptr, TextAlignment::TopLeft, 0,
                                   &HudShadow, false, clearTexture(texture));
    texture.unlockTexels();
    return texture;
}

Rampage::GameplayHud::WeaponArt &Rampage::GameplayHud::getWeaponArt(WeaponType type, const Palette &palette)
{
    const size_t i = static_cast<size_t>(type);
    auto &art = weaponArt[i];
    if (!art.raise.empty()) return art;
    const auto &gun = Weapons[i];
    CFAFile raise, muzzle, reload;
    const auto load = [&](CFAFile &clip, const char *name, int count, std::vector<ScopedUiTextureRef> &textures) {
        if (!clip.init(name) || clip.getImageCount() != count)
            throw std::runtime_error(std::string("Invalid retail weapon animation ") + name);
        for (int j = 0; j < count; ++j)
            textures.emplace_back(makeTexture(renderer, clip.getWidth(), clip.getHeight(), clip.getPixels(j), &palette));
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
    if (gun.reloadFile)
    {
        load(reload, gun.reloadFile, gun.reloadFrames, art.reload);
        state("Reloading", reload, gun.reloadFile, 0, gun.reloadFrames, 1);
    }
    art.name = makeHudLabel(renderer, gun.name, palette[4]);
    return art;
}

Rampage::GameplayHud::GameplayHud(Renderer &renderer, const Level &level, bool objectiveHintAvailable)
    : renderer(renderer), font(getHudFont())
{
    if (objectiveHintAvailable)
    {
        for (int cell = 0; cell < static_cast<int>(level.walls.size()); ++cell)
            if (objectiveAt(level, cell)) objectiveCells.push_back(cell);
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
    vitals = makeTexture(renderer, 32, ScreenHeight - VitalsY);
    scanner = makeTexture(renderer, ScreenWidth - ScannerX, ScreenHeight - ScannerY);
    constexpr uint8_t tip[] = {6, 6, 6, 6};
    scannerTip = makeTexture(renderer, 2, 2, tip, &level.palette);
    crosshair.init(RendererUtils::allocReticleTexture(renderer), renderer);
    // Retail 08a3 writes palette index four to odd checkerboard pixels after drawing the HUD.
    hitFlash = makeTexture(renderer, ScreenWidth, ScreenHeight);
    auto flashPixels = clearTexture(hitFlash);
    const uint32_t red = level.palette[4].toRGBA();
    for (int y = 0; y < ScreenHeight; ++y)
        for (int x = (y + 1) & 1; x < ScreenWidth; x += 2)
            flashPixels.set(x, y, red);
    hitFlash.unlockTexels();
    // Retail 11a4 initializes the flat palette and then maps each INF item to its flat index.
    for (size_t i = 0; i < flatColors.size(); i += 4) flatColors[i] = 0x68;
    constexpr uint8_t itemColors[] = {0x9E, 0xA5, 0x61, 0xE4, 0x3E};
    for (int i = 0; i < static_cast<int>(level.itemFlats.size()); ++i)
    {
        const int flat = level.itemFlats[i];
        if (flat < 0 || flat >= static_cast<int>(flatColors.size())) continue;
        if (i >= 40) flatColors[flat] = flatColors[i - 40];
        else
        {
            constexpr int ends[] = {7, 12, 19, 26, 40};
            flatColors[flat] = itemColors[std::upper_bound(std::begin(ends), std::end(ends), i) - std::begin(ends)];
        }
    }
}

void Rampage::GameplayHud::drawFullMap(const Level &level, const Camera &camera)
{
    const int w = level.width, h = level.height;
    if (fullMap.get() < 0) fullMap = makeTexture(renderer, w + 2, h + 2);
    auto lock = fullMap.lockTexels();
    if (!lock.isValid()) throw std::runtime_error("Could not update the full floor map");
    auto pixels = lock.getTexels32();
    const auto &pal = level.palette;
    pixels.fill(Colors::Black.toRGBA()); // The VGA map background uses an opaque palette zero.
    // Retail 0c39 places one pixel per MAP1 cell in the upper-right, with X reversed.
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const uint16_t word = level.walls[y * w + x];
            uint8_t color = 0;
            switch (word >> 12)
            {
            case 8:
                // Simulated enemy spawns remain in MAP1. Draw their current positions below.
                if (level.enemySpawnAt(y * w + x)) break;
                [[fallthrough]];
            case 14: case 15: color = flatColors[word & 255]; break;
            case 10: color = 1; break;
            case 11: color = 0x40; break;
            case 12: break;
            default: if (word != 0) color = 8; break;
            }
            if (color != 0) pixels.set(w - x, y + 1, pal[color].toRGBA());
        }
    for (const Actor &actor : level.actors.instances)
        if (actor.ammoDropCell >= 0)
            pixels.set(w - actor.ammoDropCell % w, 1 + actor.ammoDropCell / w,
                       pal[flatColors[level.itemFlats[actor.info().ammoDrop]]].toRGBA());
    const int x = w - static_cast<int>(camera.x), y = static_cast<int>(camera.y) + 1;
    pixels.set(x, y, pal[14].toRGBA());
    constexpr int dx[] = {0, -1, -2, -2, -2, -2, -2, -1, 0, 1, 2, 2, 2, 2, 2, 1};
    constexpr int dy[] = {2, 2, 2, 1, 0, -1, -2, -2, -2, -2, -2, -1, 0, 1, 2, 2};
    const int direction = mapDirection(camera.angle);
    const int tx = x + dx[direction], ty = y + dy[direction];
    if (tx >= 0 && tx < w + 2 && ty >= 0 && ty < h + 2) pixels.set(tx, ty, pal[6].toRGBA());
    for (size_t i = 0; i < level.actors.instances.size(); ++i)
    {
        const Actor &a = level.actors.instances[i];
        if (!level.actors.defeated.test(i))
            pixels.set(w - a.position.x / ActorSystem::Units, 1 + a.position.y / ActorSystem::Units,
                       pal[a.active ? 0x61 : 0x63].toRGBA());
    }
    fullMap.unlockTexels();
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
    fill(pixels, ScannerMapCenter.x, ScannerMapCenter.y, 2, 2, pal[14]);
    label(pixels, font, 6, 67, "X:" + std::to_string(map.cell.x) + " Y:" + std::to_string(map.cell.y), pal[4]);
}

bool Rampage::GameplayHud::updateObjectiveHint(const Level &level, const Camera &camera)
{
    Objective goal = Objective::Exit;
    double nearestDistanceSq = std::numeric_limits<double>::infinity();
    Double2 offset;
    for (const int cell : objectiveCells)
    {
        const auto candidate = objectiveAt(level, cell);
        if (!candidate) continue;
        const Double2 delta(cell % level.width + 0.5 - camera.x, cell / level.width + 0.5 - camera.y);
        const double distanceSq = delta.lengthSquared();
        if (*candidate < goal || (*candidate == goal && distanceSq < nearestDistanceSq))
        {
            goal = *candidate;
            nearestDistanceSq = distanceSq;
            offset = delta;
        }
    }
    if (!std::isfinite(nearestDistanceSq) || nearestDistanceSq == 0.0) return false;

    // Ahead is up on the indicator.
    const Double2 ahead = camera.forward();
    const double bearing = std::atan2(offset.dot(ahead.rightPerp()), offset.dot(ahead));
    hintHeading = (MathUtils::roundToInt(bearing / HintStep) + HintDirections) % HintDirections;
    constexpr std::string_view names[] = {"V-TEC PART", "ACCESS CARD", "EXIT"};
    const auto text = names[static_cast<int>(goal)];
    if (text != hintLabel)
    {
        objectiveHint = makeObjectiveHint(renderer, font, text, level.palette[14]);
        hintLabel = text;
    }
    return true;
}

Span<const RenderElement2D> Rampage::GameplayHud::draw(const Level &level, const Camera &camera, const HudState &state,
                                                       const Window &window, bool showCrosshair, bool showObjectiveHint)
{
    const ActorSystem &actors = level.actors;
    const auto &pal = level.palette;
    const PlayerStats &stats = actors.stats;
    const auto ammo = stats.ammoType(actors.weapon.type);
    const bool ppc = ammo == PlayerStats::Charge;
    const std::array counts = {stats.score, stats.ammo[0], stats.ammo[1], stats.ammo[2], stats.ammo[3], stats.ammo[4], stats.watts};
    const bool access = level.requiresAccessCard() && stats.accessThrough >= level.number;
    const bool automatic = stats.automatic(actors.weapon.type);
    if (counts != lastReadouts || ammo != lastAmmo || access != lastAccess || automatic != lastAutomatic || state.notice != lastNotice)
    {
        auto pixels = clearTexture(readouts);
        label(pixels, font, 5, 4, level.name, pal[4]);
        constexpr const char *names[] = {"SCORE: ", "AMMO: ", "SHEL: ", "SCAT: ", "CONC: ", "HIEX: ", "HEAT: "};
        for (int i = 0; i < (ppc ? 7 : 6); ++i)
        {
            int color = i == 0 ? 4 : 8;
            if (i == 1 + ammo) color = automatic ? 14 : 4;
            label(pixels, font, 5, 10 + i * 6, names[i] + std::to_string(counts[i]), pal[color]);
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
        lastAmmo = ammo;
        lastAccess = access;
        lastAutomatic = automatic;
        lastNotice = state.notice;
    }

    const std::array heights = {(stats.health + 3) / 4, stats.totalArmor() / 32, ppc ? stats.ammo[PlayerStats::Charge] / 32 : -1};
    if (heights != lastVitals)
    {
        auto pixels = clearTexture(vitals);
        const auto bar = [&](int x, int height, Color color, const char *name) {
            if (x != 12) fill(pixels, x - 1, 165 - VitalsY, 4, 1, color);
            if (height > 0)
            {
                fill(pixels, x, 190 - VitalsY - height, 3, height, color);
                TextRenderUtils::drawTextLine(name, font, x, 191 - VitalsY, color, nullptr, nullptr, pixels);
            }
        };
        bar(4, heights[0], pal[2], "H");
        bar(8, heights[1], pal[1], "A");
        if (ppc) bar(12, heights[2], pal[4], "HEAT");
        vitals.unlockTexels();
        lastVitals = heights;
    }

    // Use the engine's classic pixel scale, anchoring each group to its viewport edge after resize.
    elements.clear();
    const Rect canvas = window.getLetterboxRect();
    const Rect viewport = window.getSceneViewRect();
    const int left = viewport.x - canvas.x, top = viewport.y - canvas.y;
    const int right = viewport.getRight() - canvas.getRight(), bottom = viewport.getBottom() - canvas.getBottom();
    const auto add = [&](const ScopedUiTextureRef &texture, Int2 at, int dx, int dy) {
        Rect dest = window.originalToNative(Rect(at.x, at.y, texture.getWidth(), texture.getHeight()));
        dest.x += dx;
        dest.y += dy;
        elements.emplace_back(texture.get(), dest, viewport.containsInclusive(dest) ? Rect() : viewport);
        return dest;
    };
    const auto &gun = actors.weapon;
    const auto &art = getWeaponArt(gun.type, pal);
    const auto &frame = art.definition.frames[WeaponAnimationUtils::getFrameIndex(gun.animation, art.definition)];
    Int2 gunAt(frame.xOffset, frame.yOffset);
    if (state.walking)
    {
        constexpr int bobX[] = {0, -1, -1, -2, -2, -1, -1, 0, 0, 1, 1, 2, 2, 1, 1, 0};
        constexpr int bobY[] = {1, 2, 3, 4, 3, 2, 1, 0, 1, 2, 3, 4, 3, 2, 1, 0};
        gunAt = gunAt + Int2(bobX[state.bobPhase], bobY[state.bobPhase]);
    }
    const int pose = gun.animation.currentStateIndex;
    const auto &clip = pose == EquippedWeapon::Raising || pose == EquippedWeapon::Lowering ? art.raise :
                       (pose == EquippedWeapon::Reloading ? art.reload : art.muzzle);
    add(clip[frame.textureAsset.index], gunAt, 0, bottom);
    if (showCrosshair)
    {
        const Rect scaled = window.originalToNative(Rect(0, 0, crosshair.getWidth(), crosshair.getHeight()));
        elements.emplace_back(crosshair.get(), Rect(viewport.getCenter(), scaled.width, scaled.height));
    }

    ScannerView view{std::nullopt, -1, 0};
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
        view.map = MapView{{static_cast<int>(camera.x), static_cast<int>(camera.y)}, level.wallRevision};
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
                const int maximum = target.maxHealth() >> target.info().healthShift;
                const int current = view.health >> target.info().healthShift;
                fill(pixels, 2, 72 - maximum, 3, maximum, pal[1]);
                fill(pixels, 2, 72 - current, 3, current, pal[4]);
            }
            label(pixels, font, 9, 65, target.info().name, pal[4]);
        }
        scanner.unlockTexels();
        lastScanner = view;
    }
    add(readouts, {0, 0}, left, top);
    if (showObjectiveHint && !objectiveCells.empty() && stats.health > 0 && actors.victoryTicks < 0 &&
        updateObjectiveHint(level, camera))
    {
        // Clip the texture to one heading, keeping each row at the original HUD scale.
        const int width = objectiveHint.getWidth();
        Rect row = window.originalToNative(Rect((ScreenWidth - width) / 2, 1, width, HintHeight));
        row.y += top;
        const Rect sheet(row.x, row.y - hintHeading * row.height, row.width, HintDirections * row.height);
        if (!row.isEmpty()) elements.emplace_back(objectiveHint.get(), sheet, row);
    }
    add(vitals, {0, VitalsY}, left, bottom);
    const Rect scannerRect = add(scanner, {ScannerX, ScannerY}, right, bottom);
    if (view.map)
    {
        constexpr Int2 tips[] = {{0, 2}, {-2, 2}, {-2, 0}, {-2, -2}, {0, -2}, {2, -2}, {2, 0}, {2, 2}};
        const Int2 tip = ScannerMapCenter + tips[mapDirection(camera.angle) / 2];
        // Match the scanner's nearest-neighbor texels even at fractional window scales.
        const auto texelEdge = [&](Int2 p) {
            return Int2(RendererUtils::getLowerBoundedPixel(double(p.x) * scannerRect.width / (ScreenWidth - ScannerX), scannerRect.width),
                        RendererUtils::getLowerBoundedPixel(double(p.y) * scannerRect.height / (ScreenHeight - ScannerY), scannerRect.height));
        };
        const Int2 start = texelEdge(tip), end = texelEdge(tip + Int2(2, 2));
        const Rect marker(scannerRect.x + start.x, scannerRect.y + start.y, end.x - start.x, end.y - start.y);
        if (!marker.isEmpty()) elements.emplace_back(scannerTip.get(), marker, viewport);
    }
    add(art.name, {311 - art.name.getWidth(), 189}, right, bottom);
    if (stats.cheats.fullMap)
    {
        drawFullMap(level, camera);
        add(fullMap, {ScreenWidth - fullMap.getWidth(), 0}, right, top);
    }
    if (!state.cheatNotice.empty())
    {
        if (state.cheatNotice != lastCheatNotice)
        {
            cheatLabel = makeHudLabel(renderer, state.cheatNotice, pal[14]);
            lastCheatNotice = state.cheatNotice;
        }
        add(cheatLabel, {(ScreenWidth - cheatLabel.getWidth()) / 2, 38}, 0, top);
    }
    if (state.hitFlashSeconds > 0.0)
        elements.emplace_back(hitFlash.get(), viewport);
    return elements;
}
