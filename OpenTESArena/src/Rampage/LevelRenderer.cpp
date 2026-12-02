#include "LevelRenderer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <stdexcept>

#include "../Rendering/RenderCamera.h"
#include "../Rendering/RenderDrawCommand.h"
#include "../Rendering/Renderer.h"
#include "../Rendering/RendererUtils.h"
#include "../UI/UiDrawCommand.h"
#include "../Voxels/VoxelDoorVisibilityInstance.h"
#include "../Voxels/VoxelUtils.h"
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
        const int tileCount = static_cast<int>(level.tiles.size());
        const double ceiling = level.ceilingUnits / 100.0;
        std::vector<std::vector<Quad>> faces(2 * tileCount); // Opaque batches followed by alpha-tested batches.
        const auto side = [&](int batch, double lx, double lz, double rx, double rz, double bottom, double top) {
            faces[batch].push_back(
                {Double3(lx, top, lz), Double3(rx, top, rz), Double3(rx, bottom, rz), Double3(lx, bottom, lz)});
        };
        const auto wall = [&](int x, int y, double lx, double lz, double rx, double rz) {
            if (!level.contains(x, y)) return;
            const auto type = level.wallType(x, y);
            const int tile = level.wallTexture(x, y);
            if (tile < 0 || type == ArenaVoxelType::Door || type == ArenaVoxelType::Edge) return;
            if (type == ArenaVoxelType::Raised)
            {
                const auto box = level.platform(x, y);
                side(tileCount + tile, lx, lz, rx, rz, box.bottom, std::min(box.top, ceiling));
            }
            else
            {
                side(type == ArenaVoxelType::TransparentWall ? tileCount + tile : tile, lx, lz, rx, rz, 0, ceiling);
            }
        };
        for (int y = 0; y < level.height; ++y)
        {
            for (int x = 0; x < level.width; ++x)
            {
                const auto type = level.wallType(x, y);
                if (type == ArenaVoxelType::Wall || type == ArenaVoxelType::Diagonal) continue;
                const int floor = level.floors[y * level.width + x] >> 8;
                const double x1 = x + 1, z1 = y + 1;
                const auto horizontal = [&](int tile, double h) {
                    faces[tile].push_back({Double3(x, h, y), Double3(x1, h, y), Double3(x1, h, z1), Double3(x, h, z1)});
                };
                if (type == ArenaVoxelType::Raised)
                {
                    const auto box = level.platform(x, y);
                    if (box.bottom > 0) horizontal(box.cap, box.bottom);
                    if (box.top < ceiling) horizontal(box.cap, box.top);
                }
                horizontal(floor, 0);
                horizontal(level.ceiling, ceiling);
                if (type == ArenaVoxelType::Edge)
                {
                    // DS:9742 gives the endpoints in north, east, south, west order.
                    const uint16_t word = level.walls[y * level.width + x];
                    const int dir = (word >> 6) & 3, tile = level.wallTexture(x, y);
                    const double x0 = x, z0 = y;
                    const Double2 corners[] = {{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}};
                    const Double2 a = corners[dir], b = corners[(dir + 1) % 4];
                    const double bottom = ((word >> 9) & 7) * 0.08;
                    if (tile >= 0) side(tileCount + tile, a.x, a.y, b.x, b.y, bottom, bottom + ceiling);
                }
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

    RenderMaterialID makeMaterial(Renderer &renderer, int texture, bool flat, bool cutout)
    {
        RenderMaterialKey key;
        key.init(flat ? VertexShaderType::Entity : VertexShaderType::Basic,
                 cutout ? FragmentShaderType::AlphaTested : FragmentShaderType::Opaque, {&texture, 1},
                 RenderLightingType::PerMesh, flat, true, true);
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

    Matrix4d billboardTransform(Double3 feet, const Sprite &sprite, const Double3 &origin, const Matrix4d &rotation, double scale = 1.0)
    {
        const auto position = Matrix4d::translation(feet.x - origin.x, feet.y - origin.y, feet.z - origin.z);
        return position * (rotation * Matrix4d::scale(1.0, sprite.height * scale / 128.0, sprite.width * scale / 128.0));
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
        return makeMaterial(renderer, id, flat, flat);
    };
    for (const Tile &tile : level.tiles)
    {
        materials.push_back(material(TileSize, TileSize, tile, false));
    }
    for (const Sprite &sprite : level.sprites)
    {
        materials.push_back(sprite.pixels.empty() ? -1 : material(sprite.width, sprite.height, sprite.pixels, true));
    }
    for (const auto &[cell, door] : level.doors)
    {
        cutoutMaterial(level.wallTexture(door.x, door.z));
        auto &frames = doorMeshes[static_cast<int>(door.type)];
        if (frames.front().positionBufferID < 0)
        {
            for (int i = 0; i <= Door::LastFrame; ++i) uploadDoorFrame(renderer, frames[i], door.type, i);
        }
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
    movingTransforms.resize(2 * level.actors.instances.size() + level.doors.size() * VoxelDoorVisibilityInstance::MAX_FACE_COUNT);
    if (!movingTransforms.empty())
    {
        movingTransformBuffer = checked(renderer.createUniformBufferMatrix4s(static_cast<int>(movingTransforms.size())));
    }
    if (!level.actors.instances.empty())
    {
        constexpr double mirrored[] = {1, 0, 1, 1, 0, 1, 0, 0};
        mirroredTexCoords = checked(renderer.createVertexAttributeBuffer(4, 2));
        if (!renderer.populateVertexAttributeBuffer(mirroredTexCoords, mirrored))
        {
            throw std::runtime_error("Could not upload mirrored actor texture coordinates");
        }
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

RenderMaterialID Rampage::LevelRenderer::cutoutMaterial(int tile)
{
    const auto [it, inserted] = cutoutMaterials.try_emplace(tile);
    if (inserted)
    {
        it->second = makeMaterial(renderer, textures[tile].get(), false, true);
        materials.push_back(it->second);
    }
    return it->second;
}

void Rampage::LevelRenderer::buildSurfaces(const Level &level)
{
    const auto surfaces = makeSurfaces(level);
    for (size_t tile = 0; tile < surfaces.size(); ++tile)
    {
        const auto &faces = surfaces[tile];
        if (faces.empty()) continue;
        const int material = tile < level.tiles.size() ? materials[tile]
                                                       : cutoutMaterial(static_cast<int>(tile - level.tiles.size()));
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
            objects.push_back({makeCall(mesh, material, fullBrightness, transformBuffer, 0), bounds});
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
        const auto call = makeCall(billboard, material, fullBrightness, transformBuffer, static_cast<int>(1 + i));
        objects.push_back({call, bounds, p.y * level.width + p.x});
    }
}

int Rampage::LevelRenderer::drawDoors(const Level &level, const RenderCamera &camera)
{
    int drawn = 0;
    const auto exposed = [&](int x, int z) {
        if (!level.contains(x, z)) return false;
        const auto type = level.wallType(x, z);
        return type == ArenaVoxelType::None || type == ArenaVoxelType::Door ||
               type == ArenaVoxelType::Edge || type == ArenaVoxelType::Raised;
    };
    for (const auto &[cell, door] : level.doors)
    {
        const int x = door.x, z = door.z;
        const Double3 center(x + 0.5, 0.0, z + 0.5);
        BoundingBox3D bounds;
        const double height = level.ceilingUnits / 100.0;
        bounds.init(center + Double3(0, height * 0.5, 0), 1.0, height, 1.0);
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(bounds, camera, &inside, &outside);
        if (outside) continue;

        VoxelDoorVisibilityInstance faces;
        faces.update(camera.worldPoint.x < x + 1, camera.worldPoint.z < z + 1,
                     exposed(x - 1, z), exposed(x, z - 1), exposed(x + 1, z), exposed(x, z + 1));
        const auto &mesh = doorMeshes[static_cast<int>(door.type)][door.frame()];
        const auto material = cutoutMaterials.at(level.wallTexture(x, z));
        for (int i = 0; i < faces.visibleFaceCount; ++i)
        {
            const Double3 normal = VoxelUtils::getNormal(faces.visibleFaces[i]);
            const Double3 along = normal.cross(Double3::UnitY);
            const Double3 hinge = center + (normal - along) * 0.5 - camera.floatingOriginPoint;
            movingTransforms[drawn] = Matrix4d(Double4(along, 0), Double4(0, height, 0, 0),
                                               Double4(-normal, 0), Double4(hinge, 1));
            visible.push_back(makeCall(mesh, material, fullBrightness, movingTransformBuffer, drawn++));
        }
    }
    return drawn;
}

void Rampage::LevelRenderer::draw(const Level &level, const RenderCamera &camera, double angle, const UiDrawCommandList &ui)
{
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
        if (object.cell >= 0 && level.walls[object.cell] == 0) continue;
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(object.bounds, camera, &inside, &outside);
        if (!outside)
        {
            visible.push_back(object.call);
        }
    }
    const Int2 viewer(static_cast<int>(camera.worldPoint.x * ActorSystem::Units),
                      static_cast<int>(camera.worldPoint.z * ActorSystem::Units));
    int drawn = drawDoors(level, camera);
    for (const Actor &actor : level.actors.instances)
    {
        if (actor.ammoDropCell >= 0)
        {
            const int sprite = level.itemFlats[actor.info().ammoDrop];
            const Double3 feet(actor.ammoDropCell % level.width + 0.5, 0.0, actor.ammoDropCell / level.width + 0.5);
            movingTransforms[drawn] = billboardTransform(feet, level.sprites[sprite], origin, rotation);
            visible.push_back(makeCall(billboard, materials[level.tiles.size() + sprite], fullBrightness, movingTransformBuffer, drawn++));
        }
        if (!actor.active) continue;
        const ActorView view = level.actors.view(actor, viewer);
        const Sprite &sprite = level.sprites[view.sprite];
        const Double3 feet(actor.position.x / 128.0, view.elevation / 128.0, actor.position.y / 128.0);
        const double w = sprite.width * view.scale / 128.0, h = sprite.height * view.scale / 128.0;
        BoundingBox3D bounds;
        bounds.init(feet + Double3(0, h * 0.5, 0), w, h, w);
        bool inside, outside;
        RendererUtils::getBBoxVisibilityInFrustum(bounds, camera, &inside, &outside);
        if (outside) continue;
        movingTransforms[drawn] = billboardTransform(feet, sprite, origin, rotation, view.scale);
        auto call = makeCall(billboard, materials[level.tiles.size() + view.sprite], fullBrightness, movingTransformBuffer, drawn++);
        if (view.mirrored) call.texCoordBufferID = mirroredTexCoords;
        visible.push_back(call);
    }
    if (drawn > 0 && !renderer.populateUniformBufferMatrix4s(movingTransformBuffer, movingTransforms))
    {
        throw std::runtime_error("Could not position Rampage doors and actors");
    }
    RenderDrawCommandList commands;
    commands.addDrawCalls(visible);
    renderer.submitFrame(commands, ui, camera, settings);
}
