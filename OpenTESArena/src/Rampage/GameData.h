#pragma once

#include <filesystem>

namespace Rampage
{
    // An empty path searches the local installation and mounted game discs.
    std::filesystem::path findGameData(const std::filesystem::path &requested);
}
