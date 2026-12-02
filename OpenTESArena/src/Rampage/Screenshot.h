#pragma once

#include <filesystem>

class Surface;

namespace Rampage
{
    // An empty directory selects the platform's screenshot location.
    std::filesystem::path saveScreenshot(const Surface &frame, const std::filesystem::path &directory = {});
}
