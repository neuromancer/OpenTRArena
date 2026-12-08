#pragma once

#include <filesystem>
#include <vector>

namespace Rampage
{
    enum class Edition { Retail, Demo };

    struct GameData
    {
        std::filesystem::path directory;
        Edition edition;
    };

    // An empty path searches the working directory, local installations and mounted game discs.
    GameData findGameData(const std::filesystem::path &requested);

    // Lists supported installations in the default locations or under a folder chosen by the player.
    std::vector<GameData> discoverGameData(const std::filesystem::path &directory = {});
}
