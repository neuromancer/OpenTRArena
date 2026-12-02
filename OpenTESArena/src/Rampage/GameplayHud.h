#pragma once

#include "Scene.h"
#include "../Rendering/Renderer.h"
#include "../UI/FontDefinition.h"

namespace Rampage
{
    struct HudState
    {
        int target = -1, bobPhase = 0;
        bool showMap = true, showTarget = true, walking = false;
        PickupNotice notice;
        double noticeSeconds = 0.0;

        void showNotice(PickupNotice value)
        {
            notice = value;
            noticeSeconds = 10 * ActorSystem::Tick;
        }
    };

    class GameplayHud
    {
      public:
        GameplayHud(Renderer &renderer, const Level &level);
        Span<const RenderElement2D> draw(const Level &level, const Camera &camera, const HudState &state,
                                         const Window &window);

      private:
        struct Picture
        {
            ScopedUiTextureRef texture;
            Int2 offset;
        };
        struct MapView
        {
            Int2 cell;
            int direction;
            uint64_t wallRevision;
            bool operator==(const MapView &) const = default;
        };
        struct ScannerView
        {
            std::optional<MapView> map;
            int target, health;
            bool operator==(const ScannerView &) const = default;
        };
        FontDefinition font;
        WeaponAnimationDefinition weapon;
        std::vector<ScopedUiTextureRef> weaponTextures;
        Picture targetFrame;
        std::array<std::vector<Picture>, 2> portraits;
        ScopedUiTextureRef readouts, vitals, scanner;
        std::optional<std::array<int, 6>> lastReadouts;
        bool lastAccess = false;
        PickupNotice lastNotice;
        std::optional<Int2> lastVitals;
        std::optional<ScannerView> lastScanner;
        std::vector<RenderElement2D> elements;

        void drawMap(Span2D<uint32_t> pixels, const Level &level, const MapView &map) const;
    };
} // namespace Rampage
