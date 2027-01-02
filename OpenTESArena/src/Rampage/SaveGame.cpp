#include "SaveGame.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <numbers>
#include <sstream>
#include <stdexcept>

namespace
{
    namespace fs = std::filesystem;
    using namespace Rampage;

    constexpr std::string_view Magic = "OpenTRArena save\n";

    void require(bool valid)
    {
        if (!valid) throw std::runtime_error("Damaged save file");
    }

    bool printable(const std::string &text)
    {
        return std::all_of(text.begin(), text.end(), [](char c) { return c >= ' ' && c <= '~'; });
    }

    bool validDescription(const std::string &text)
    {
        return text.size() <= SaveDescriptionLength && text.find_first_not_of(' ') != std::string::npos && printable(text);
    }

    uint32_t checksum(std::string_view bytes)
    {
        uint32_t value = 2166136261u;
        for (unsigned char byte : bytes) value = (value ^ byte) * 16777619u;
        return value;
    }

    struct Output
    {
        std::ostringstream stream;
        Output()
        {
            stream.imbue(std::locale::classic());
            stream.precision(std::numeric_limits<double>::max_digits10);
        }

        template<typename... T> void fields(const T &...values)
        {
            ((stream << values << ' '), ...);
            stream << '\n';
        }
    };

    struct Input
    {
        std::istringstream stream;
        explicit Input(const fs::path &file)
        {
            std::ifstream in(file, std::ios::binary | std::ios::ate);
            if (!in) throw std::runtime_error("Cannot open save file");
            const std::streamoff size = in.tellg();
            require(size > 0 && size <= 1024 * 1024);
            std::string bytes(static_cast<size_t>(size), '\0');
            in.seekg(0);
            require(bool(in.read(bytes.data(), size)));
            if (!bytes.starts_with(Magic)) throw std::runtime_error("Unknown save format");
            const size_t end = bytes.find('\n', Magic.size());
            require(end != std::string::npos);
            uint32_t hash;
            const auto result = std::from_chars(bytes.data() + Magic.size(), bytes.data() + end, hash);
            require(result.ec == std::errc{} && result.ptr == bytes.data() + end);
            bytes.erase(0, end + 1);
            require(checksum(bytes) == hash);
            stream.imbue(std::locale::classic());
            stream.str(std::move(bytes));
        }

        template<typename... T> void fields(T &&...values)
        {
            require(bool((stream >> ... >> values)));
        }

        SaveSlot header(const fs::path &file)
        {
            SaveSlot slot{file};
            fields(std::quoted(slot.description), slot.floor, slot.score);
            require(validDescription(slot.description) && slot.floor >= 1 && slot.floor <= 255 && slot.score >= 0);
            return slot;
        }
    };

    template<typename Archive, typename Session>
    void playerFields(Archive &io, Session &g)
    {
        auto &c = g.camera;
        auto &h = g.hud;
        auto &stats = g.level->actors.stats;
        io.fields(g.difficulty, g.touchingStair, c.x, c.y, c.angle, c.pitch, c.elevation);
        io.fields(stats.health, stats.ammo[0], stats.ammo[1], stats.ammo[2], stats.ammo[3], stats.ammo[4], stats.accessThrough);
        for (auto &part : stats.armor) io.fields(part);
        io.fields(h.target, h.bobPhase, h.walking, h.showMap, h.showTarget, h.noticeSeconds,
                  h.notice.color, std::quoted(h.notice.text));
    }

    template<typename Archive, typename Enemy>
    void actorFields(Archive &io, Enemy &a)
    {
        io.fields(a.position.x, a.position.y, a.health, a.elevation, a.heading, a.cooldown, a.hoverPhase,
                  a.hoverPattern, a.active, a.seesPlayer, a.announced, a.firing);
    }

    bool validPose(const Actor &actor, int pose)
    {
        if (actor.type <= ActorType::Seeker) return pose == Actor::Walk && actor.frame == 2;
        if (actor.type == ActorType::MetaNode)
            return (pose == Actor::Walk || pose == Actor::Attack) && actor.frame >= 0 && actor.frame <= 5;
        switch (pose)
        {
        case Actor::Walk: return actor.frame >= 2 && actor.frame <= 10;
        case Actor::Attack: return actor.frame >= 6 && actor.frame <= 9;
        case Actor::Reveal: return actor.type == ActorType::Infiltrator && !actor.exposed && actor.frame >= 0 && actor.frame < 6;
        case Actor::Falling: return actor.frame >= 0 && actor.frame < 2;
        case Actor::Down: return actor.frame == 2;
        case Actor::Rising: return actor.frame == 2 || actor.frame == 3;
        case Actor::Crouch: return actor.frame == 0 || actor.frame == 2;
        case Actor::Dodge: return actor.frame == 1 || actor.frame == 2;
        default: return false;
        }
    }

    void writeAnimation(Output &out, const auto &anim)
    {
        out.fields(anim.currentStateIndex, anim.currentSeconds, anim.progressPercent);
    }

    void readAnimation(Input &in, auto &anim)
    {
        int state;
        double seconds, progress;
        in.fields(state, seconds, progress);
        require(state >= 0 && state < anim.stateCount && seconds >= 0.0 && seconds <= anim.targetSecondsList[state] &&
                progress >= 0.0 && progress <= 1.0);
        anim.setStateIndex(state);
        anim.currentSeconds = seconds;
        anim.progressPercent = progress;
    }

    std::string encode(const std::string &description, const GameSession &game)
    {
        const auto &level = *game.level;
        const auto &actors = level.actors;
        Output out;
        out.fields(std::quoted(description), level.number, actors.stats.score);
        out.fields(level.info, level.width, level.height, level.floorCount, actors.instances.size(), level.doors.size());
        playerFields(out, game);
        out.fields(level.elapsed, actors.ticks, actors.random.getSeed(), actors.combatMusic);
        out.fields(actors.victoryTicks);
        for (const auto &a : actors.stats.accuracy) out.fields(a.shots, a.hits);
        for (const auto kills : actors.stats.kills) out.fields(kills);
        out.fields(actors.stats.weapons, actors.stats.vtecParts, static_cast<int>(actors.weapon.type),
                   static_cast<int>(actors.weapon.next));
        const auto &s = actors.stats;
        out.fields(s.cheats.enabled, s.cheats.fullMap, s.cheats.unlimitedAmmo, s.cheats.noDamage,
                   s.ammo[PlayerStats::Charge], s.watts, s.grenade, s.singleFire);
        writeAnimation(out, actors.weapon.animation);
        out.fields(actors.weapon.animation.nextStateIndex);
        for (int floor = 1; floor <= level.floorCount; ++floor)
        {
            const auto it = game.defeatedOnFloor.find(floor);
            const auto bits = floor == level.number ? actors.defeated :
                (it == game.defeatedOnFloor.end() ? ActorSystem::Defeated{} : it->second);
            // Retail save slots store one bit for each of the 100 retail spawns.
            out.fields(bits.to_string().substr(bits.size() - ActorSystem::RetailSpawnLimit));
        }

        // Cards may already be absent on floor entry. Save the pickups still present on this visit.
        for (int cell = 0; cell < static_cast<int>(level.walls.size()); ++cell)
        {
            if (level.pickupAt(cell) != Pickup::None) out.fields(cell);
        }
        out.fields(-1);
        for (int cell = 0; cell < static_cast<int>(level.walls.size()); ++cell)
        {
            const auto door = level.doors.find(cell);
            if (door != level.doors.end())
                out.fields(cell, static_cast<int>(door->second.stateType), door->second.percentOpen);
        }
        for (const Actor &actor : actors.instances)
        {
            const Int2 waypoint = actor.waypoint.value_or(Int2(-1, -1));
            out.fields(static_cast<int>(actor.type), waypoint.x, waypoint.y);
            actorFields(out, actor);
            out.fields(static_cast<int>(actor.pose), actor.frame, actor.regenTicks, actor.exposed, actor.dropped, actor.ammoDropCell);
            writeAnimation(out, actor.animation);
        }
        for (int floor = 1; floor <= level.floorCount; ++floor)
        {
            const auto it = game.destroyedOnFloor.find(floor);
            if (floor != level.number && it == game.destroyedOnFloor.end()) continue;
            const auto &keys = floor == level.number ? level.destroyedScenery : it->second;
            for (const int key : keys) out.fields(floor, key);
        }
        out.fields(0, level.impacts.size());
        for (const auto &e : level.impacts)
            out.fields(e.flat, e.frame, e.position.x, e.position.y, e.elevation, e.mirrored);
        out.fields(actors.muzzleFlash, game.hud.hitFlashSeconds);
        return out.stream.str();
    }

    // Reserve in the save directory so publishing a completed file is a single rename.
    struct PendingSave
    {
        fs::path temporary, newSlot;
        explicit PendingSave(const fs::path &directory)
        {
            fs::create_directories(directory);
            auto id = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            for (;; ++id)
            {
                const auto base = directory / ("GAME" + std::to_string(id));
                newSlot = fs::path(base).concat(".rsg");
                temporary = fs::path(base).concat(".tmp");
                if (!fs::create_directory(temporary)) continue;
                if (!fs::exists(newSlot)) break;
                fs::remove(temporary);
            }
        }
        ~PendingSave()
        {
            std::error_code ec;
            fs::remove(temporary / "state", ec);
            fs::remove(temporary, ec);
        }
    };
}

std::vector<Rampage::SaveSlot> Rampage::listSaves(const fs::path &directory)
{
    std::vector<SaveSlot> slots;
    if (!fs::exists(directory)) return slots;
    for (const auto &entry : fs::directory_iterator(directory))
    {
        const auto &file = entry.path();
        const std::string stem = file.stem().string();
        if (file.extension() != ".rsg" || !stem.starts_with("GAME") || stem.size() == 4 ||
            stem.find_first_not_of("0123456789", 4) != std::string::npos || !entry.is_regular_file()) continue;
        try
        {
            slots.push_back(Input(file).header(file));
        }
        catch (const std::runtime_error &)
        {
            slots.push_back({file, "<UNREADABLE FILE>"});
        }
    }
    std::sort(slots.begin(), slots.end(), [](const auto &a, const auto &b) { return a.file < b.file; });
    return slots;
}

void Rampage::saveGame(const fs::path &directory, const fs::path &destination, const std::string &description,
                       const GameSession &game)
{
    if (!game.level || game.level->actors.stats.health <= 0) throw std::runtime_error("Start a game before saving");
    if (!validDescription(description)) throw std::runtime_error("Enter a file description");
    const std::string payload = encode(description, game);
    PendingSave pending(directory);
    const auto file = pending.temporary / "state";
    std::ofstream out(file, std::ios::binary);
    out.imbue(std::locale::classic());
    out << Magic << checksum(payload) << '\n' << payload;
    out.close();
    if (!out) throw std::runtime_error("Could not write save file");
    fs::rename(file, destination.empty() ? pending.newSlot : destination);
}

Rampage::GameSession Rampage::loadGame(const fs::path &file)
{
    Input in(file);
    const auto slot = in.header(file);
    GameSession game;
    Level &level = game.level.emplace(loadLevel(Edition::Retail, slot.floor));
    auto &actors = level.actors;
    std::string info;
    int width, height, floorCount, count, doors;
    in.fields(info, width, height, floorCount, count, doors);
    if (info != level.info || width != level.width || height != level.height || floorCount != level.floorCount ||
        count != static_cast<int>(actors.instances.size()) || doors != static_cast<int>(level.doors.size()))
        throw std::runtime_error("Save uses different level data");

    actors.stats.score = slot.score;
    playerFields(in, game);
    auto &s = actors.stats;
    const auto &c = game.camera;
    const auto &h = game.hud;
    require(game.difficulty >= 0 && game.difficulty < 3 && c.x >= 0 && c.x < width && c.y >= 0 && c.y < height &&
            std::isfinite(c.angle) && std::abs(c.pitch) <= std::numbers::pi / 2 && c.elevation >= 0 && c.elevation <= 128 &&
            s.health > 0 && s.health <= 100 && s.accessThrough >= 0 && s.accessThrough <= floorCount &&
            std::all_of(s.ammo.begin(), s.ammo.end(), [](int n) { return n >= 0; }) &&
            h.target >= -1 && h.target < count && h.bobPhase >= 0 && h.bobPhase < 16 &&
            h.notice.color >= 0 && h.notice.color < 256 && printable(h.notice.text) && h.notice.text.size() <= 43 &&
            std::isfinite(h.noticeSeconds));
    for (size_t i = 0; i < s.armor.size(); ++i) require(s.armor[i] >= 0 && s.armor[i] <= PlayerStats::MaxArmor[i]);
    actors.difficulty = game.difficulty;

    uint32_t seed;
    in.fields(level.elapsed, actors.ticks, seed, actors.combatMusic);
    require(level.elapsed >= 0 && level.elapsed < ActorSystem::Tick && actors.combatMusic >= 0 && actors.combatMusic <= 4);
    actors.random.srand(seed);
    in.fields(actors.victoryTicks);
    require(actors.victoryTicks >= -1 && actors.victoryTicks <= 7);
    for (auto &a : s.accuracy)
    {
        in.fields(a.shots, a.hits);
        require(a.hits <= a.shots);
    }
    for (auto &kills : s.kills) in.fields(kills);
    int current, next;
    in.fields(s.weapons, s.vtecParts, current, next);
    const auto owned = [&](int type) {
        return type >= 0 && type < static_cast<int>(Weapons.size()) && s.weapons.test(type);
    };
    require(owned(static_cast<int>(WeaponType::Beretta)) && owned(current) && owned(next));
    actors.weapon = EquippedWeapon(static_cast<WeaponType>(current));
    actors.weapon.next = static_cast<WeaponType>(next);
    in.fields(s.cheats.enabled, s.cheats.fullMap, s.cheats.unlimitedAmmo, s.cheats.noDamage,
              s.ammo[PlayerStats::Charge], s.watts, s.grenade, s.singleFire);
    require(s.ammo[PlayerStats::Charge] >= 0 && s.ammo[PlayerStats::Charge] <= 1000 &&
            s.watts >= 50 && s.watts <= 200 && s.watts % 50 == 0 && s.grenade >= 0 && s.grenade < 3 &&
            (s.cheats.enabled || !(s.cheats.fullMap || s.cheats.noDamage || s.cheats.unlimitedAmmo)));
    auto &weapon = actors.weapon.animation;
    readAnimation(in, weapon);
    in.fields(weapon.nextStateIndex);
    const int afterFiring = actors.weapon.info().reloadFrames > 0 ? EquippedWeapon::Reloading : EquippedWeapon::Ready;
    const int nextStates[] = {EquippedWeapon::Ready, -1, afterFiring, EquippedWeapon::Raising, EquippedWeapon::Ready};
    require(weapon.nextStateIndex == nextStates[weapon.currentStateIndex]);
    require((weapon.currentStateIndex == EquippedWeapon::Lowering) == (actors.weapon.type != actors.weapon.next));
    for (int floor = 1; floor <= floorCount; ++floor)
    {
        ActorSystem::Defeated bits;
        in.fields(bits);
        if (floor == level.number) actors.defeated = bits;
        else if (bits.any()) game.defeatedOnFloor.emplace(floor, bits);
    }

    int nextPickup;
    in.fields(nextPickup);
    for (int cell = 0; cell < static_cast<int>(level.walls.size()); ++cell)
    {
        if (level.pickupAt(cell) == Pickup::None) continue;
        if (cell == nextPickup) in.fields(nextPickup);
        else level.walls[cell] = 0;
    }
    require(nextPickup == -1);
    int previousDoor = -1;
    for (int i = 0; i < doors; ++i)
    {
        int cell, state;
        double open;
        in.fields(cell, state, open);
        const auto it = level.doors.find(cell);
        require(cell > previousDoor && it != level.doors.end() && state >= 0 && state <= 3 &&
                open >= 0 && open <= 1 && (state != 0 || open == 0) && (state != 2 || open == 1));
        previousDoor = cell;
        it->second.setStateType(static_cast<VoxelDoorAnimationStateType>(state));
        it->second.percentOpen = open;
    }

    const auto inMap = [&](Int2 p) { return p.x >= 0 && p.x < width * ActorSystem::Units &&
                                           p.y >= 0 && p.y < height * ActorSystem::Units; };
    for (int i = 0; i < count; ++i)
    {
        Actor &actor = actors.instances[i];
        int type;
        Int2 waypoint;
        in.fields(type, waypoint.x, waypoint.y);
        require(type == static_cast<int>(actor.type));
        if (waypoint != Int2(-1, -1))
        {
            require(inMap(waypoint));
            actor.waypoint = waypoint;
        }
        actorFields(in, actor);
        int pose;
        in.fields(pose, actor.frame, actor.regenTicks, actor.exposed, actor.dropped, actor.ammoDropCell);
        require(validPose(actor, pose) &&
                (!actor.exposed || actor.type == ActorType::Infiltrator) &&
                actor.regenTicks >= 0 && actor.regenTicks <= actor.info().regeneration &&
                (actor.ammoDropCell == -1 || (actor.dropped && actor.info().ammoDrop &&
                 level.itemFlats[actor.info().ammoDrop] >= 0 && actor.ammoDropCell >= 0 && actor.ammoDropCell < width * height)));
        actor.pose = static_cast<Actor::Pose>(pose);
        require(inMap(actor.position) && actor.heading >= 0 && actor.heading < 512 &&
                actor.hoverPhase >= 0 && actor.hoverPhase < (actor.type == ActorType::Seeker ? 64 : 17) &&
                actor.hoverPattern >= 0 && actor.hoverPattern < 8 && actor.cooldown >= 0 &&
                (actor.health >= actor.info().deathThreshold || actors.defeated.test(i)) && actor.health <= actor.maxHealth() &&
                std::abs(double(actor.elevation)) <= 32768);
        readAnimation(in, actor.animation);
    }
    // Released slots end immediately after the actors. Scenery and active impacts follow when present.
    in.stream >> std::ws;
    if (!in.stream.eof())
    {
        int floor, value;
        in.fields(floor, value);
        while (floor != 0)
        {
            require(floor > 0 && floor <= floorCount && value >= 0 && value < 2 * 128 * 128);
            if (floor == level.number) require(level.destroyScenery(value));
            else
            {
                auto &keys = game.destroyedOnFloor[floor];
                require(std::find(keys.begin(), keys.end(), value) == keys.end());
                keys.push_back(value);
            }
            in.fields(floor, value);
        }
        require(value >= 0 && static_cast<size_t>(value) <= Level::MaxImpacts);
        for (int i = 0; i < value; ++i)
        {
            Impact e{};
            in.fields(e.flat, e.frame, e.position.x, e.position.y, e.elevation, e.mirrored);
            require(e.flat >= 0 && e.flat < static_cast<int>(level.flats.size()) &&
                    e.frame >= 0 && e.frame < level.flats[e.flat].frameCount && inMap(e.position) &&
                    std::isfinite(e.elevation) && std::abs(e.elevation) <= 256.0);
            level.impacts.push_back(e);
        }
        in.stream >> std::ws;
        if (!in.stream.eof()) in.fields(actors.muzzleFlash);
        in.stream >> std::ws;
        if (!in.stream.eof())
        {
            in.fields(game.hud.hitFlashSeconds);
            require(game.hud.hitFlashSeconds >= 0.0 && game.hud.hitFlashSeconds <= ActorSystem::Tick);
        }
    }
    in.stream >> std::ws;
    require(in.stream.eof());
    moveCamera(level, game.camera, 0.0, 0.0);
    actors.restoreWallClearance(level);
    return game;
}
