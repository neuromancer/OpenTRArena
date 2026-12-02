#pragma once

#include <filesystem>
#include <string>

class Surface;

namespace Rampage
{
    // Returns the UTF-8 filename. An empty directory selects the platform's screenshot location.
    std::string saveScreenshot(const Surface &frame, const std::filesystem::path &directory = {});
}
