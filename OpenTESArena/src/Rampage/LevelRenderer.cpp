#include "LevelRenderer.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "../Math/MathUtils.h"
#include "../Rendering/RenderCamera.h"
#include "../Rendering/RenderDrawCommand.h"
#include "../Rendering/Renderer.h"
#include "../Rendering/RendererUtils.h"
#include "../UI/UiDrawCommand.h"
#include "../Voxels/VoxelUtils.h"
#include "../World/MeshUtils.h"

namespace
{
    using namespace Rampage;
    struct Quad
    {
        std::array<Double3, MeshUtils::VERTICES_PER_QUAD> vertices;
        double vTop = 0.0, vBottom = 1.0;
    };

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

    ScopedObjectTextureRef uploadIndexedTexture(Renderer &renderer, int width, int height, Span<const uint8_t> pixels)
    {
        const ObjectTextureID id = checked(renderer.createObjectTexture(width, height, 1));
        ScopedObjectTextureRef texture(id, renderer);
        if (!renderer.populateObjectTexture8Bit(id, pixels)) throw std::runtime_error("Could not upload a retail texture");
        return texture;
    }

    auto makeSurfaces(const Level &level, double canopyTop)
    {
        const int tileCount = static_cast<int>(level.tiles.size());
        const double ceiling = level.ceilingUnits / 100.0;
        std::map<std::tuple<int, LitSurface, bool>, std::vector<Quad>> faces;
        const auto side = [&](int batch, double lx, double ly, double rx, double ry, double bottom, double top,
                              LitSurface surface = LitSurface::TwoSided, double vTop = 0.0, double vBottom = 1.0) {
            const auto face = [&](int tile, double low, double high, double v0, double v1) {
                faces[{tile, surface, false}].push_back({{mapToWorld(lx, ly, high), mapToWorld(lx, ly, low),
                                                          mapToWorld(rx, ry, low), mapToWorld(rx, ry, high)}, v0, v1});
            };
            face(batch, bottom, top, vTop, vBottom);
            // A room divider also hides foliage in the next room. The ceiling paints over this extension.
            if (top >= ceiling && top < canopyTop) face(batch % tileCount, top, canopyTop, 0.0, 1.0);
        };
        const auto wall = [&](int x, int y, double lx, double ly, double rx, double ry, LitSurface surface) {
            if (!level.contains(x, y)) return;
            const auto type = level.wallType(x, y);
            const int tile = level.wallTexture(x, y);
            if (tile < 0 || type == ArenaVoxelType::Door || type == ArenaVoxelType::Edge || type == ArenaVoxelType::Diagonal) return;
            if (type == ArenaVoxelType::Raised)
            {
                const auto box = level.platform(x, y);
                const double top = std::min(box.top, ceiling);
                if (top <= box.bottom) return;
                const double fraction = (top - box.bottom) / (box.top - box.bottom);
                side(tileCount + tile, lx, ly, rx, ry, box.bottom, top, surface,
                     std::lerp(box.vBottom, box.vTop, fraction), box.vBottom);
            }
            else
            {
                side(type == ArenaVoxelType::TransparentWall ? tileCount + tile : tile, lx, ly, rx, ry, 0, ceiling, surface);
            }
        };
        for (int y = 0; y < level.height; ++y)
        {
            for (int x = 0; x < level.width; ++x)
            {
                const auto type = level.wallType(x, y);
                if (type == ArenaVoxelType::Wall) continue;
                const int floor = level.floors[y * level.width + x] >> 8;
                const double x1 = x + 1, y1 = y + 1;
                const auto horizontal = [&](int tile, double h, bool ceilingBackdrop = false) {
                    faces[{tile, LitSurface::Horizontal, ceilingBackdrop}].push_back({{
                        mapToWorld(x, y, h), mapToWorld(x, y1, h), mapToWorld(x1, y1, h), mapToWorld(x1, y, h)}});
                };
                if (type == ArenaVoxelType::Raised)
                {
                    const auto box = level.platform(x, y);
                    if (box.bottom > 0) horizontal(box.cap, box.bottom);
                    if (box.top < ceiling) horizontal(box.cap, box.top);
                }
                horizontal(floor, 0);
                horizontal(level.ceiling, ceiling, canopyTop > ceiling);
                if (type == ArenaVoxelType::Diagonal)
                {
                    const auto [a, b] = level.diagonalEndpoints(x, y);
                    const int tile = level.wallTexture(x, y);
                    if (tile >= 0) side(tile, a.x, a.y, b.x, b.y, 0, ceiling);
                }
                else if (type == ArenaVoxelType::Edge)
                {
                    const uint16_t word = level.walls[y * level.width + x];
                    const int tile = level.wallTexture(x, y);
                    const auto [a, b] = level.edgeEndpoints(x, y, (word >> 6) & 3);
                    const double bottom = ((word >> 9) & 7) * 0.08;
                    if (tile >= 0) side(tileCount + tile, a.x, a.y, b.x, b.y, bottom, bottom + ceiling);
                }
                wall(x + 1, y, x1, y1, x1, y, LitSurface::West);
                wall(x - 1, y, x, y, x, y1, LitSurface::East);
                wall(x, y + 1, x, y1, x1, y1, LitSurface::North);
                wall(x, y - 1, x1, y, x, y, LitSurface::South);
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

    RenderMaterialID makeMaterial(Renderer &renderer, Span<const int> textures, bool flat, bool cutout, bool depthWrite = true)
    {
        RenderMaterialKey key;
        key.init(flat ? VertexShaderType::Entity : VertexShaderType::Basic,
                 cutout ? FragmentShaderType::AlphaTested : FragmentShaderType::Opaque, textures,
                 RenderLightingType::PerMesh, flat, true, depthWrite);
        return checked(renderer.createMaterial(key));
    }

    void uploadDoorFrame(Renderer &renderer, RenderMeshInstance &mesh, ArenaDoorType type, int frame)
    {
        // Retail d3c0 swings about the left edge. Keep the fully swung leaf just clear of the jamb.
        const double angle = type == ArenaDoorType::Swinging && frame > 0 ?
            std::min((frame + 1) * std::numbers::pi / 16.0, std::numbers::pi / 2.0 - 0.005) : 0.0;
        const double dx = std::cos(angle), dz = std::sin(angle);
        std::vector<double> positions, normals, uvs;
        std::vector<int32_t> indices;
        const auto panel = [&](double left, double right, double bottom, double u0, double u1) {
            const int first = static_cast<int>(positions.size()) / 3;
            positions.insert(positions.end(), {left * dx, 1, left * dz, right * dx, 1, right * dz,
                                               right * dx, bottom, right * dz, left * dx, bottom, left * dz});
            for (int i = 0; i < 4; ++i) normals.insert(normals.end(), {dz, 0, -dx});
            uvs.insert(uvs.end(), {u0, bottom, u1, bottom, u1, 1, u0, 1});
            for (int i : MeshUtils::DefaultQuadVertexIndices) indices.push_back(first + i);
        };
        // bb6f scrolls eight texels per frame, or four per leaf for a splitting door.
        const double shift = frame / 8.0;
        if (type == ArenaDoorType::Splitting)
        {
            panel(0, 0.5 - shift / 2, 0, shift / 2, 0.5);
            panel(0.5 + shift / 2, 1, 0, 0.5, 1 - shift / 2);
        }
        else
        {
            const double u = type == ArenaDoorType::Sliding ? shift : 0.0;
            panel(0, 1 - u, type == ArenaDoorType::Raising ? shift : 0.0, u, 1);
        }
        uploadMesh(renderer, mesh, positions, normals, uvs, indices);
    }

    Matrix4d billboardTransform(Double3 feet, const RenderCamera &camera, double width, double height)
    {
        return Matrix4d(Double4(camera.horizonDir, 0), Double4(0, height, 0, 0),
                        Double4(camera.right * width, 0), Double4(feet - camera.floatingOriginPoint, 1));
    }
} // namespace

Rampage::LevelRenderer::LevelRenderer(Renderer &renderer, const Level &level, int renderThreadsMode)
    : renderer(renderer), spriteMaterials(level.sprites.size()), canopyTop(level.ceilingUnits / 100.0)
{
    for (const auto &p : level.placements)
    {
        const auto &flat = level.flats[p.flat];
        if (!flat.enlarged()) continue;
        for (int frame = 0; frame < flat.frameCount; ++frame)
        {
            const Sprite &sprite = level.sprites[flat.firstSprite + frame];
            canopyTop = std::max(canopyTop, p.elevation + sprite.height * p.scale / ActorSystem::Units);
        }
    }
    const auto texture = [&](int w, int h, int stride) {
        const int id = checked(renderer.createObjectTexture(w, h, stride));
        textures.emplace_back(id, renderer);
        return id;
    };
    const auto image = [&](int w, int h, Span<const uint8_t> pixels) {
        return textures.emplace_back(uploadIndexedTexture(renderer, w, h, pixels)).get();
    };
    for (const Tile &tile : level.tiles) image(TileSize, TileSize, tile);
    for (int i = 0; i < static_cast<int>(lightMaps.size()); ++i)
    {
        const int size = lighting.mapSize(static_cast<LitSurface>(i));
        lightMaps[i] = texture(size, size, 1);
    }
    for (const auto &[cell, door] : level.doors)
    {
        surfaceMaterial(level.wallTexture(door.x, door.z), true, LitSurface::TwoSided);
        auto &frames = doorMeshes[static_cast<int>(door.type)];
        if (frames.front().positionBufferID < 0)
        {
            for (int i = 0; i <= Door::LastFrame; ++i) uploadDoorFrame(renderer, frames[i], door.type, i);
        }
    }

    std::array<uint32_t, PaletteLength> palette;
    std::transform(level.palette.begin(), level.palette.end(), palette.begin(), [](Color c) {
        c.a = 255;
        return c.toRGBA();
    });
    const int paletteID = texture(PaletteLength, 1, sizeof(uint32_t));
    const int lightTable = image(PaletteLength, lighting.ShadeCount + 1, lighting.makeShadeTable(level.palette));
    if (!renderer.populateObjectTexture(paletteID,
                                        {reinterpret_cast<const std::byte *>(palette.data()), sizeof(palette)}))
    {
        throw std::runtime_error("Could not upload the retail palette");
    }
    const int dither = checked(RendererUtils::allocDitherTexture(DitheringMode::None, renderer));
    textures.emplace_back(dither, renderer);
    const int lights = checked(renderer.createUniformBufferLights(1));
    settings.init(Colors::Black, 1.0, lights, 0, 0.0, paletteID, lightTable, dither, dither, renderThreadsMode,
                  DitheringMode::None);
    for (int i = 0; i < static_cast<int>(spriteShades.size()); ++i)
    {
        spriteShades[i] = checked(renderer.createMaterialInstance());
        renderer.setMaterialInstanceMeshLightPercent(spriteShades[i], (lighting.ShadeCount - i + 0.5) / (lighting.ShadeCount + 1));
    }
    transformBuffer = checked(renderer.createUniformBufferMatrix4s(1));
    constexpr double corners[] = {0, 1, -0.5, 0, 0, -0.5, 0, 0, 0.5, 0, 1, 0.5};
    constexpr double normals[12] = {};
    constexpr double uvs[] = {0, 0, 0, 1, 1, 1, 1, 0};
    uploadMesh(renderer, billboard, corners, normals, uvs, MeshUtils::DefaultQuadVertexIndices);
    const size_t doorTransforms = level.doors.size() * (canopyTop > level.ceilingUnits / 100.0 ? 2 : 1);
    movingTransforms.resize(level.placements.size() + 2 * level.actors.instances.size() + doorTransforms + Level::MaxImpacts);
    movingTransformBuffer = checked(renderer.createUniformBufferMatrix4s(static_cast<int>(movingTransforms.size())));
    constexpr double mirrored[] = {1, 0, 1, 1, 0, 1, 0, 0};
    mirroredTexCoords = checked(renderer.createVertexAttributeBuffer(4, 2));
    if (!renderer.populateVertexAttributeBuffer(mirroredTexCoords, mirrored))
    {
        throw std::runtime_error("Could not upload mirrored sprite texture coordinates");
    }
    buildSurfaces(level);
}

Rampage::LevelRenderer::~LevelRenderer()
{
    for (auto &mesh : surfaceMeshes)
    {
        mesh.freeBuffers(renderer);
    }
    billboard.freeBuffers(renderer);
    for (auto &frames : doorMeshes)
    {
        for (auto &mesh : frames) mesh.freeBuffers(renderer);
    }
    if (mirroredTexCoords >= 0) renderer.freeVertexAttributeBuffer(mirroredTexCoords);
    if (movingTransformBuffer >= 0) renderer.freeUniformBuffer(movingTransformBuffer);
    for (const SpriteMaterial &material : spriteMaterials)
    {
        if (material.id >= 0) renderer.freeMaterial(material.id);
    }
    for (const auto &[key, id] : surfaceMaterials) renderer.freeMaterial(id);
    for (int id : spriteShades) renderer.freeMaterialInstance(id);
    renderer.freeUniformBuffer(transformBuffer);
    renderer.freeUniformBuffer(settings.visibleLightsBufferID);
}

RenderMaterialID Rampage::LevelRenderer::surfaceMaterial(int tile, bool cutout, LitSurface surface, bool depthWrite)
{
    const auto [it, inserted] = surfaceMaterials.try_emplace({tile, cutout, surface, depthWrite});
    if (inserted)
    {
        const int ids[] = {textures[tile].get(), lightMaps[static_cast<int>(surface)]};
        it->second = makeMaterial(renderer, ids, false, cutout, depthWrite);
    }
    return it->second;
}

RenderMaterialID Rampage::LevelRenderer::spriteMaterial(int index, const Sprite &sprite)
{
    SpriteMaterial &material = spriteMaterials[index];
    if (material.id < 0)
    {
        auto texture = uploadIndexedTexture(renderer, sprite.width, sprite.height, sprite.pixels);
        const ObjectTextureID textureID = texture.get();
        material.id = makeMaterial(renderer, {&textureID, 1}, true, true);
        material.texture = std::move(texture);
    }
    return material.id;
}

void Rampage::LevelRenderer::buildSurfaces(const Level &level)
{
    const int tileCount = static_cast<int>(level.tiles.size());
    for (const auto &[key, faces] : makeSurfaces(level, canopyTop))
    {
        const auto [tile, surface, ceilingBackdrop] = key;
        const int material = surfaceMaterial(tile % tileCount, tile >= tileCount, surface, !ceilingBackdrop);
        // The engine software vertex shader handles up to 1024 triangles per draw.
        constexpr size_t quadsPerMesh = 256;
        for (size_t start = 0; start < faces.size(); start += quadsPerMesh)
        {
            std::vector<double> positions, normals, uvs;
            std::vector<int32_t> indices;
            BoundingBox3D bounds;
            bounds.init(faces[start].vertices[0], faces[start].vertices[0]);
            for (size_t i = start; i < std::min(start + quadsPerMesh, faces.size()); ++i)
            {
                const Quad &quad = faces[i];
                const auto &vertices = quad.vertices;
                const auto normal = (vertices[1] - vertices[0]).cross(vertices[2] - vertices[0]).normalized();
                for (const auto &p : vertices)
                {
                    positions.insert(positions.end(), {p.x, p.y, p.z});
                    normals.insert(normals.end(), {normal.x, normal.y, normal.z});
                    bounds.expandToInclude(p);
                }
                uvs.insert(uvs.end(), {0, quad.vTop, 0, quad.vBottom, 1, quad.vBottom, 1, quad.vTop});
                for (auto index : MeshUtils::DefaultQuadVertexIndices)
                {
                    indices.push_back(static_cast<int32_t>((i - start) * vertices.size()) + index);
                }
            }
            auto &mesh = surfaceMeshes.emplace_back();
            uploadMesh(renderer, mesh, positions, normals, uvs, indices);
            objects.push_back({makeCall(mesh, material, -1, transformBuffer, 0), bounds, ceilingBackdrop});
        }
    }
}

int Rampage::LevelRenderer::drawDoors(const Level &level, const RenderCamera &camera)
{
    int drawn = 0;
    const double height = level.ceilingUnits / 100.0;
    for (const auto &[cell, door] : level.doors)
    {
        const int x = door.x, y = door.z;
        const Double3 center = mapToWorld(x + 0.5, y + 0.5, 0.0);
        const Double3 mapNormal = VoxelUtils::getNormal(door.facing);
        const Double3 normal = mapToWorld(mapNormal.x, mapNormal.z, 0.0);
        BoundingBox3D bounds;
        bounds.init(center + Double3(0, canopyTop * 0.5, 0), 1.0, canopyTop, 1.0);
        if (door.type == ArenaDoorType::Swinging) bounds.expandToInclude(center - normal);
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(bounds, camera, &inside, &outside);
        if (outside) continue;

        const Double3 along = Double3::UnitY.cross(normal);
        const Double3 hinge = center - along * 0.5 - camera.floatingOriginPoint;
        const auto &frames = doorMeshes[static_cast<int>(door.type)];
        const int tile = level.wallTexture(x, y);
        const auto leaf = [&](int frame, double bottom, double top, bool cutout) {
            movingTransforms[drawn] = Matrix4d(Double4(along, 0), Double4(0, top - bottom, 0, 0),
                                               Double4(-normal, 0), Double4(hinge + Double3(0, bottom, 0), 1));
            const auto material = surfaceMaterial(tile, cutout, LitSurface::TwoSided);
            visible.push_back(makeCall(frames[frame], material, -1, movingTransformBuffer, drawn++));
        };
        leaf(door.frame(), 0.0, height, true);
        if (canopyTop > height)
        {
            // Only the horizontal span of the leaf casts a mask above the ceiling.
            leaf(door.type == ArenaDoorType::Raising ? 0 : door.frame(), height, canopyTop, false);
        }
    }
    return drawn;
}

void Rampage::LevelRenderer::draw(const Level &level, const RenderCamera &camera, const UiDrawCommandList &ui)
{
    const Double3 origin = camera.floatingOriginPoint;
    const Matrix4d transform = Matrix4d::translation(-origin.x, -origin.y, -origin.z);
    if (!renderer.populateUniformBufferMatrix4s(transformBuffer, {&transform, 1}))
        throw std::runtime_error("Could not position Rampage geometry");
    visible.clear();
    visibleCeilings.clear();
    visibleCanopies.clear();
    for (const Object &object : objects)
    {
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(object.bounds, camera, &inside, &outside);
        if (!outside)
        {
            (object.ceilingBackdrop ? visibleCeilings : visible).push_back(object.call);
        }
    }
    const Int2 viewer(static_cast<int>(camera.worldPoint.z * ActorSystem::Units),
                      static_cast<int>(camera.worldPoint.x * ActorSystem::Units));
    if (lighting.update(level, viewer, {static_cast<int>(origin.z), static_cast<int>(origin.x)}))
    {
        for (size_t i = 0; i < lightMaps.size(); ++i)
            if (!renderer.populateObjectTexture8Bit(lightMaps[i], lighting.maps[i]))
                throw std::runtime_error("Could not upload Rampage scene lighting");
    }
    int drawn = drawDoors(level, camera);
    const auto drawSprite = [&](std::vector<RenderDrawCall> &calls, int id, Double3 feet, Double2 scale = {1.0, 1.0},
                                bool mirrored = false, bool fullBright = false) {
        const Sprite &sprite = level.sprites[id];
        if (sprite.pixels.empty()) return;
        const double w = sprite.width * scale.x / ActorSystem::Units, h = sprite.height * scale.y / ActorSystem::Units;
        BoundingBox3D bounds;
        bounds.init(feet + Double3(0, h * 0.5, 0), w, h, w);
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(bounds, camera, &inside, &outside);
        if (outside) return;
        movingTransforms[drawn] = billboardTransform(feet, camera, w, h);
        const Int2 position(MathUtils::roundToInt(feet.z * 128), MathUtils::roundToInt(feet.x * 128));
        const int shade = fullBright ? 0 : lighting.spriteShade(position);
        const RenderMaterialID material = spriteMaterial(id, sprite);
        auto call = makeCall(billboard, material, spriteShades[shade], movingTransformBuffer, drawn++);
        if (mirrored) call.texCoordBufferID = mirroredTexCoords;
        calls.push_back(call);
    };
    for (const auto &p : level.placements)
    {
        if (p.floorLayer || level.walls[p.y * level.width + p.x] != 0)
        {
            const auto &flat = level.flats[p.flat];
            auto &calls = flat.enlarged() && canopyTop > level.ceilingUnits / 100.0 ? visibleCanopies : visible;
            drawSprite(calls, level.scenerySprite(p.flat), mapToWorld(p.x + 0.5, p.y + 0.5, p.elevation),
                       {p.scale, p.scale}, false, (flat.flags & 8) != 0);
        }
    }
    for (const Actor &actor : level.actors.instances)
    {
        if (actor.ammoDropCell >= 0)
        {
            const int sprite = level.scenerySprite(level.itemFlats[actor.info().ammoDrop]);
            const Double3 feet = mapToWorld(actor.ammoDropCell % level.width + 0.5, actor.ammoDropCell / level.width + 0.5, 0.0);
            drawSprite(visible, sprite, feet);
        }
        if (!actor.active) continue;
        const ActorView view = level.actors.view(actor, viewer);
        const Double3 feet = mapToWorld(actor.position.x / 128.0, actor.position.y / 128.0, view.elevation / 128.0);
        drawSprite(visible, view.sprite, feet, view.scale, view.mirrored);
    }
    // Impacts share their target's billboard plane. Keep their opaque pixels in front of the wreck or actor.
    const Double3 towardsViewer = -camera.horizonDir / 1024.0;
    for (const auto &impact : level.impacts)
    {
        const Double3 feet = mapToWorld(impact.position.x / 128.0, impact.position.y / 128.0, impact.elevation);
        const int node = level.itemFlats[18];
        const double scale = (node >= 0 && (impact.flat == node + 3 || impact.flat == node + 4)) ? 1.5 : 1.0;
        drawSprite(visible, level.flats[impact.flat].firstSprite + impact.frame,
                   feet + towardsViewer, {scale, scale}, impact.mirrored, (level.flats[impact.flat].flags & 8) != 0);
    }
    if (drawn > 0 && !renderer.populateUniformBufferMatrix4s(movingTransformBuffer, movingTransforms))
    {
        throw std::runtime_error("Could not position Rampage doors and actors");
    }
    RenderDrawCommandList commands;
    commands.addDrawCalls(visible);
    // DOS paints enlarged trees over the ceiling. Keep the depth of room dividers and foreground objects.
    commands.addDrawCalls(visibleCeilings);
    commands.addDrawCalls(visibleCanopies);
    renderer.submitFrame(commands, ui, camera, settings);
}
