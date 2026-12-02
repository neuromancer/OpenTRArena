#pragma once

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
        LevelRenderer(Renderer &renderer, const Level &level);
        ~LevelRenderer();
        void draw(const Level &level, const RenderCamera &camera, double angle, const UiDrawCommandList &ui);

      private:
        struct Object
        {
            RenderDrawCall call;
            BoundingBox3D bounds;
            int cell = -1; // MAP1 flat, cleared on pickup.
        };
        Renderer &renderer;
        std::vector<ScopedObjectTextureRef> textures;
        std::vector<RenderMaterialID> materials;
        std::vector<RenderMeshInstance> surfaceMeshes;
        std::array<std::array<RenderMeshInstance, Door::LastFrame + 1>, 4> doorMeshes;
        std::unordered_map<int, RenderMaterialID> cutoutMaterials;
        RenderMeshInstance billboard;
        std::vector<Object> objects;
        std::vector<Matrix4d> transforms;
        std::vector<RenderDrawCall> visible;
        RenderFrameSettings settings;
        UniformBufferID transformBuffer = -1;
        UniformBufferID movingTransformBuffer = -1;
        VertexAttributeBufferID mirroredTexCoords = -1;
        std::vector<Matrix4d> movingTransforms;
        RenderMaterialInstanceID fullBrightness = -1;
        double lastAngle;
        Double3 lastOrigin;

        void buildSurfaces(const Level &level);
        RenderMaterialID cutoutMaterial(int tile);
        int drawDoors(const Level &level, const RenderCamera &camera);
    };
} // namespace Rampage
