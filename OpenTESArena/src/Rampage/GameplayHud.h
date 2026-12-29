#pragma once

#include <string>
#include <string_view>

#include "Scene.h"
#include "../Rendering/Renderer.h"
#include "../UI/FontDefinition.h"

namespace Rampage
{
    ScopedUiTextureRef makeHudLabel(Renderer &renderer, std::string_view text, Color color);

    struct HudState
    {
        int target = -1, bobPhase = 0;
        bool showMap = true, showTarget = true, walking = false;
        PickupNotice notice;
        double noticeSeconds = 0.0, hitFlashSeconds = 0.0;
        std::string cheatNotice;
        double cheatNoticeSeconds = 0.0;

        void showNotice(PickupNotice value, int ticks = 10)
        {
            notice = value;
            noticeSeconds = ticks * ActorSystem::Tick;
        }

        void showCheatNotice(std::string_view text)
        {
            cheatNotice = text;
            cheatNoticeSeconds = 2.0;
        }

        void updateNotices(double dt)
        {
            if (!notice.text.empty())
            {
                noticeSeconds -= dt;
                if (noticeSeconds <= 0.0) notice = {};
            }
            if (!cheatNotice.empty())
            {
                cheatNoticeSeconds -= dt;
                if (cheatNoticeSeconds <= 0.0) cheatNotice.clear();
            }
        }
    };

    class GameplayHud
    {
      public:
        GameplayHud(Renderer &renderer, const Level &level, bool objectiveHintAvailable);
        Span<const RenderElement2D> draw(const Level &level, const Camera &camera, const HudState &state,
                                         const Window &window, bool showCrosshair, bool showObjectiveHint);

      private:
        struct Picture
        {
            ScopedUiTextureRef texture;
            Int2 offset;
        };
        struct MapView
        {
            Int2 cell;
            uint64_t wallRevision;
            bool operator==(const MapView &) const = default;
        };
        struct ScannerView
        {
            std::optional<MapView> map;
            int target, health;
            bool operator==(const ScannerView &) const = default;
        };
        struct WeaponArt
        {
            WeaponAnimationDefinition definition;
            std::vector<ScopedUiTextureRef> raise, muzzle, reload;
            ScopedUiTextureRef name;
        };
        Renderer &renderer;
        const FontDefinition &font;
        std::array<WeaponArt, Weapons.size()> weaponArt;
        Picture targetFrame;
        std::array<std::vector<Picture>, Enemies.size()> portraits;
        ScopedUiTextureRef readouts, vitals, scanner, scannerTip, fullMap, hitFlash, crosshair, objectiveHint;
        std::vector<int> objectiveCells;
        std::string_view hintLabel;
        int hintHeading = 0;
        std::array<uint8_t, 256> flatColors{};
        std::optional<std::array<int, 7>> lastReadouts;
        PlayerStats::Ammo lastAmmo = PlayerStats::Bullets;
        bool lastAccess = false, lastAutomatic = false;
        PickupNotice lastNotice;
        std::string lastCheatNotice;
        ScopedUiTextureRef cheatLabel;
        std::optional<std::array<int, 3>> lastVitals;
        std::optional<ScannerView> lastScanner;
        std::vector<RenderElement2D> elements;

        void drawMap(Span2D<uint32_t> pixels, const Level &level, const MapView &map) const;
        void drawFullMap(const Level &level, const Camera &camera);
        bool updateObjectiveHint(const Level &level, const Camera &camera);
        WeaponArt &getWeaponArt(WeaponType type, const Palette &palette);
    };
} // namespace Rampage
