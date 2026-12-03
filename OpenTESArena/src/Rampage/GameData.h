#pragma once

#include <filesystem>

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
}
