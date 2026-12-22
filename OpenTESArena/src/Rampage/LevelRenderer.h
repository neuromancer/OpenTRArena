#pragma once

#include <map>

#include "Lighting.h"
#include "Scene.h"
#include "../Math/BoundingBox.h"
#include "../Rendering/RenderDrawCall.h"
#include "../Rendering/RenderFrameSettings.h"
#include "../Rendering/RenderMeshInstance.h"

class Renderer;
struct RenderCamera;
struct UiDrawCommandList;

namespace Rampage
{
    // Translates retail map cells and flat placements into the engine's textured meshes and draw calls.
    class LevelRenderer
    {
      public:
        LevelRenderer(Renderer &renderer, const Level &level, int renderThreadsMode);
        ~LevelRenderer();
        void draw(const Level &level, const RenderCamera &camera, double angle, const UiDrawCommandList &ui);

      private:
        struct Object
        {
            RenderDrawCall call;
            BoundingBox3D bounds;
        };
        struct SpriteMaterial
        {
            ScopedObjectTextureRef texture;
            RenderMaterialID id = -1;
        };
        Renderer &renderer;
        std::vector<ScopedObjectTextureRef> textures;
        std::vector<SpriteMaterial> spriteMaterials;
        SceneLighting lighting;
        std::array<ObjectTextureID, static_cast<int>(LitSurface::Count)> lightMaps;
        std::array<RenderMaterialInstanceID, SceneLighting::ShadeCount> spriteShades;
        std::vector<RenderMeshInstance> surfaceMeshes;
        std::array<std::array<RenderMeshInstance, Door::LastFrame + 1>, 4> doorMeshes;
        std::map<std::tuple<int, bool, LitSurface>, RenderMaterialID> surfaceMaterials;
        RenderMeshInstance billboard;
        std::vector<Object> objects;
        std::vector<RenderDrawCall> visible;
        RenderFrameSettings settings;
        UniformBufferID transformBuffer = -1;
        UniformBufferID movingTransformBuffer = -1;
        VertexAttributeBufferID mirroredTexCoords = -1;
        std::vector<Matrix4d> movingTransforms;

        void buildSurfaces(const Level &level);
        RenderMaterialID surfaceMaterial(int tile, bool cutout, LitSurface surface);
        RenderMaterialID spriteMaterial(int index, const Sprite &sprite);
        int drawDoors(const Level &level, const RenderCamera &camera);
    };
} // namespace Rampage
