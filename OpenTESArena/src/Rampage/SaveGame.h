#pragma once

#include <filesystem>

#include "GameplayHud.h"

namespace Rampage
{
    struct GameSession
    {
        std::optional<Level> level;
        std::unordered_map<int, ActorSystem::Defeated> defeatedOnFloor;
        std::unordered_map<int, std::vector<int>> destroyedOnFloor;
        Camera camera{};
        HudState hud;
        int difficulty = 1; // Easy, normal, hard.
        bool touchingStair = false;
    };

    struct SaveSlot
    {
        std::filesystem::path file;
        std::string description;
        int floor = 0, score = 0;
    };

    constexpr int SaveDescriptionLength = 24;
    std::vector<SaveSlot> listSaves(const std::filesystem::path &directory);
    // An empty destination creates a new slot. Replacements are published only after the file is closed.
    void saveGame(const std::filesystem::path &directory, const std::filesystem::path &destination,
                  const std::string &description, const GameSession &game);
    GameSession loadGame(const std::filesystem::path &file);
}
