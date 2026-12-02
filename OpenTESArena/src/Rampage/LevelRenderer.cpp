#include "LevelRenderer.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <stdexcept>

#include "../Rendering/RenderCamera.h"
#include "../Rendering/RenderDrawCommand.h"
#include "../Rendering/Renderer.h"
#include "../Rendering/RendererUtils.h"
#include "../UI/UiDrawCommand.h"
#include "../World/MeshUtils.h"

namespace
{
    using namespace Rampage;
    using Quad = std::array<Double3, MeshUtils::VERTICES_PER_QUAD>;

    void uploadMesh(Renderer &renderer, RenderMeshInstance &mesh, Span<const double> positions,
                    Span<const double> normals, Span<const double> texCoords, Span<const int32_t> indices)
    {
        const int count = positions.getCount() / MeshUtils::POSITION_COMPONENTS_PER_VERTEX;
        mesh.positionBufferID = renderer.createVertexPositionBuffer(count, MeshUtils::POSITION_COMPONENTS_PER_VERTEX);
        mesh.normalBufferID = renderer.createVertexAttributeBuffer(count, MeshUtils::NORMAL_COMPONENTS_PER_VERTEX);
        mesh.texCoordBufferID = renderer.createVertexAttributeBuffer(count, MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX);
        mesh.indexBufferID = renderer.createIndexBuffer(indices.getCount());
        if (mesh.positionBufferID < 0 || mesh.normalBufferID < 0 || mesh.texCoordBufferID < 0 ||
            mesh.indexBufferID < 0 || !renderer.populateVertexPositionBuffer(mesh.positionBufferID, positions) ||
            !renderer.populateVertexAttributeBuffer(mesh.normalBufferID, normals) ||
            !renderer.populateVertexAttributeBuffer(mesh.texCoordBufferID, texCoords) ||
            !renderer.populateIndexBuffer(mesh.indexBufferID, indices))
        {
            mesh.freeBuffers(renderer);
            throw std::runtime_error("Could not upload Rampage mesh buffers");
        }
    }

    int checked(int id)
    {
        if (id < 0)
        {
            throw std::runtime_error("Could not allocate a Rampage scene resource");
        }
        return id;
    }

    std::vector<std::vector<Quad>> makeSurfaces(const Level &level)
    {
        std::vector<std::vector<Quad>> faces(level.tiles.size());
        const auto wall = [&](int x, int y, double lx, double lz, double rx, double rz) {
            if (level.contains(x, y))
            {
                const int tile = level.wallTexture(x, y);
                if (tile >= 0)
                {
                    faces[tile].push_back(
                        {Double3(lx, 1, lz), Double3(rx, 1, rz), Double3(rx, 0, rz), Double3(lx, 0, lz)});
                }
            }
        };
        for (int y = 0; y < level.height; ++y)
        {
            for (int x = 0; x < level.width; ++x)
            {
                if (level.wallTexture(x, y) >= 0)
                {
                    continue;
                }
                const int floor = level.floors[y * level.width + x] >> 8;
                const double x1 = x + 1, z1 = y + 1;
                faces[floor].push_back({Double3(x, 0, y), Double3(x1, 0, y), Double3(x1, 0, z1), Double3(x, 0, z1)});
                faces[level.ceiling].push_back(
                    {Double3(x, 1, y), Double3(x1, 1, y), Double3(x1, 1, z1), Double3(x, 1, z1)});
                wall(x + 1, y, x1, z1, x1, y);
                wall(x - 1, y, x, y, x, z1);
                wall(x, y + 1, x, z1, x1, z1);
                wall(x, y - 1, x1, y, x, y);
            }
        }
        return faces;
    }

    RenderDrawCall makeCall(const RenderMeshInstance &mesh, int material, int instance, int buffer, int index)
    {
        RenderDrawCall call;
        call.positionBufferID = mesh.positionBufferID;
        call.normalBufferID = mesh.normalBufferID;
        call.texCoordBufferID = mesh.texCoordBufferID;
        call.indexBufferID = mesh.indexBufferID;
        call.materialID = material;
        call.materialInstID = instance;
        call.transformBufferID = buffer;
        call.transformIndex = index;
        return call;
    }

    Matrix4d billboardTransform(Double3 feet, const Sprite &sprite, const Double3 &origin, const Matrix4d &rotation)
    {
        const auto position = Matrix4d::translation(feet.x - origin.x, feet.y - origin.y, feet.z - origin.z);
        return position * (rotation * Matrix4d::scale(1.0, sprite.height / 128.0, sprite.width / 128.0));
    }
} // namespace

Rampage::LevelRenderer::LevelRenderer(Renderer &renderer, const Level &level)
    : renderer(renderer), lastAngle(std::numeric_limits<double>::quiet_NaN())
{
    const auto texture = [&](int w, int h, int stride) {
        const int id = checked(renderer.createObjectTexture(w, h, stride));
        textures.emplace_back(id, renderer);
        return id;
    };
    const auto material = [&](int w, int h, Span<const uint8_t> pixels, bool flat) {
        const int id = texture(w, h, 1);
        if (!renderer.populateObjectTexture8Bit(id, pixels))
        {
            throw std::runtime_error("Could not upload a retail texture");
        }
        RenderMaterialKey key;
        key.init(flat ? VertexShaderType::Entity : VertexShaderType::Basic,
                 flat ? FragmentShaderType::AlphaTested : FragmentShaderType::Opaque, {&id, 1},
                 RenderLightingType::PerMesh, flat, true, true);
        return checked(renderer.createMaterial(key));
    };
    for (const Tile &tile : level.tiles)
    {
        materials.push_back(material(TileSize, TileSize, tile, false));
    }
    for (const Sprite &sprite : level.sprites)
    {
        materials.push_back(sprite.pixels.empty() ? -1 : material(sprite.width, sprite.height, sprite.pixels, true));
    }

    // A fully lit identity row preserves the retail palette until Rampage's light tables are decoded.
    std::array<uint32_t, PaletteLength> palette;
    std::transform(level.palette.begin(), level.palette.end(), palette.begin(), [](Color c) {
        c.a = 255;
        return c.toRGBA();
    });
    const int paletteID = texture(PaletteLength, 1, sizeof(uint32_t));
    const int lightTable = texture(PaletteLength, 1, 1);
    std::array<uint8_t, PaletteLength> indices;
    std::iota(indices.begin(), indices.end(), 0);
    if (!renderer.populateObjectTexture(paletteID,
                                        {reinterpret_cast<const std::byte *>(palette.data()), sizeof(palette)}) ||
        !renderer.populateObjectTexture8Bit(lightTable, indices))
    {
        throw std::runtime_error("Could not upload the retail palette");
    }
    const int dither = checked(RendererUtils::allocDitherTexture(DitheringMode::None, renderer));
    textures.emplace_back(dither, renderer);
    const int lights = checked(renderer.createUniformBufferLights(1));
    settings.init(Colors::Black, 1.0, lights, 0, 0.0, paletteID, lightTable, dither, dither, 1, DitheringMode::None);
    fullBrightness = checked(renderer.createMaterialInstance());
    renderer.setMaterialInstanceMeshLightPercent(fullBrightness, 1.0);
    transforms.resize(1 + level.placements.size());
    transformBuffer = checked(renderer.createUniformBufferMatrix4s(static_cast<int>(transforms.size())));
    constexpr double corners[] = {0, 1, -0.5, 0, 0, -0.5, 0, 0, 0.5, 0, 1, 0.5};
    constexpr double normals[12] = {};
    constexpr double uvs[] = {0, 0, 0, 1, 1, 1, 1, 0};
    uploadMesh(renderer, billboard, corners, normals, uvs, MeshUtils::DefaultQuadVertexIndices);
    if (!level.actors.instances.empty())
    {
        actorTransforms.resize(level.actors.instances.size());
        actorTransformBuffer = checked(renderer.createUniformBufferMatrix4s(static_cast<int>(actorTransforms.size())));
        constexpr double mirrored[] = {1, 0, 1, 1, 0, 1, 0, 0};
        mirroredTexCoords = checked(renderer.createVertexAttributeBuffer(4, 2));
        if (!renderer.populateVertexAttributeBuffer(mirroredTexCoords, mirrored))
        {
            throw std::runtime_error("Could not upload mirrored actor texture coordinates");
        }
    }
    rebuild(level);
}

Rampage::LevelRenderer::~LevelRenderer()
{
    for (auto &mesh : surfaceMeshes)
    {
        mesh.freeBuffers(renderer);
    }
    billboard.freeBuffers(renderer);
    if (mirroredTexCoords >= 0) renderer.freeVertexAttributeBuffer(mirroredTexCoords);
    if (actorTransformBuffer >= 0) renderer.freeUniformBuffer(actorTransformBuffer);
    for (int material : materials)
    {
        if (material >= 0)
        {
            renderer.freeMaterial(material);
        }
    }
    renderer.freeMaterialInstance(fullBrightness);
    renderer.freeUniformBuffer(transformBuffer);
    renderer.freeUniformBuffer(settings.visibleLightsBufferID);
}

void Rampage::LevelRenderer::rebuild(const Level &level)
{
    for (auto &mesh : surfaceMeshes)
    {
        mesh.freeBuffers(renderer);
    }
    surfaceMeshes.clear();
    objects.clear();
    const auto surfaces = makeSurfaces(level);
    for (size_t tile = 0; tile < surfaces.size(); ++tile)
    {
        const auto &faces = surfaces[tile];
        // The engine software vertex shader handles up to 1024 triangles per draw.
        constexpr size_t quadsPerMesh = 256;
        for (size_t start = 0; start < faces.size(); start += quadsPerMesh)
        {
            std::vector<double> positions, normals, uvs;
            std::vector<int32_t> indices;
            BoundingBox3D bounds;
            bounds.init(faces[start][0], faces[start][0]);
            for (size_t i = start; i < std::min(start + quadsPerMesh, faces.size()); ++i)
            {
                const Quad &quad = faces[i];
                const auto normal = (quad[1] - quad[0]).cross(quad[2] - quad[0]).normalized();
                for (const auto &p : quad)
                {
                    positions.insert(positions.end(), {p.x, p.y, p.z});
                    normals.insert(normals.end(), {normal.x, normal.y, normal.z});
                    bounds.expandToInclude(p);
                }
                uvs.insert(uvs.end(), {0, 0, 1, 0, 1, 1, 0, 1});
                for (auto index : MeshUtils::DefaultQuadVertexIndices)
                {
                    indices.push_back(static_cast<int32_t>((i - start) * quad.size()) + index);
                }
            }
            auto &mesh = surfaceMeshes.emplace_back();
            uploadMesh(renderer, mesh, positions, normals, uvs, indices);
            objects.push_back({makeCall(mesh, materials[tile], fullBrightness, transformBuffer, 0), bounds});
        }
    }
    for (size_t i = 0; i < level.placements.size(); ++i)
    {
        const auto &p = level.placements[i];
        const auto &s = level.sprites[p.sprite];
        const double w = s.width / 128.0, h = s.height / 128.0;
        BoundingBox3D bounds;
        bounds.init(Double3(p.x + 0.5, h * 0.5, p.y + 0.5), w, h, w);
        const int material = materials[level.tiles.size() + p.sprite];
        objects.push_back(
            {makeCall(billboard, material, fullBrightness, transformBuffer, static_cast<int>(1 + i)), bounds});
    }
    wallRevision = level.wallRevision;
}

void Rampage::LevelRenderer::draw(const Level &level, const RenderCamera &camera, double angle, const UiDrawCommandList &ui)
{
    if (wallRevision != level.wallRevision)
    {
        rebuild(level);
    }
    const Double3 origin = camera.floatingOriginPoint;
    const Matrix4d rotation = Matrix4d::yRotation(angle);
    if (angle != lastAngle || origin != lastOrigin)
    {
        transforms[0] = Matrix4d::translation(-origin.x, -origin.y, -origin.z);
        for (size_t i = 0; i < level.placements.size(); ++i)
        {
            const auto &p = level.placements[i];
            const auto &s = level.sprites[p.sprite];
            transforms[1 + i] = billboardTransform({p.x + 0.5, 0.0, p.y + 0.5}, s, origin, rotation);
        }
        if (!renderer.populateUniformBufferMatrix4s(transformBuffer, transforms))
        {
            throw std::runtime_error("Could not position Rampage geometry");
        }
        lastAngle = angle;
        lastOrigin = origin;
    }
    visible.clear();
    for (const Object &object : objects)
    {
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(object.bounds, camera, &inside, &outside);
        if (!outside)
        {
            visible.push_back(object.call);
        }
    }
    const Int2 viewer(static_cast<int>(camera.worldPoint.x * ActorSystem::Units),
                      static_cast<int>(camera.worldPoint.z * ActorSystem::Units));
    int drawn = 0;
    for (const Actor &actor : level.actors.instances)
    {
        if (!actor.active) continue;
        const ActorView view = level.actors.view(actor, viewer);
        const Sprite &sprite = level.sprites[view.sprite];
        const Double3 feet(actor.position.x / 128.0, actor.elevation / 128.0, actor.position.y / 128.0);
        const double w = sprite.width / 128.0, h = sprite.height / 128.0;
        BoundingBox3D bounds;
        bounds.init(feet + Double3(0, h * 0.5, 0), w, h, w);
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(bounds, camera, &inside, &outside);
        if (outside) continue;
        actorTransforms[drawn] = billboardTransform(feet, sprite, origin, rotation);
        auto call = makeCall(billboard, materials[level.tiles.size() + view.sprite], fullBrightness, actorTransformBuffer, drawn++);
        if (view.mirrored) call.texCoordBufferID = mirroredTexCoords;
        visible.push_back(call);
    }
    if (drawn > 0 && !renderer.populateUniformBufferMatrix4s(actorTransformBuffer, actorTransforms))
    {
        throw std::runtime_error("Could not position Rampage actors");
    }
    RenderDrawCommandList commands;
    commands.addDrawCalls(visible);
    renderer.submitFrame(commands, ui, camera, settings);
}
