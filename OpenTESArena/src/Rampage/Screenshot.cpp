#include "Screenshot.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#elif defined(__APPLE__)
#include <sys/param.h>
#include <sysdir.h>
#else
#include <fstream>
#include <iomanip>
#include <sstream>
#endif

#include <png.h>
#include "SDL.h"
#include "../UI/Surface.h"

namespace
{
    namespace fs = std::filesystem;

    fs::path screenshotDirectory()
    {
#ifdef _WIN32
        wchar_t pictures[MAX_PATH];
        if (SHGetFolderPathW(nullptr, CSIDL_MYPICTURES | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, pictures) == S_OK)
            return fs::path(pictures) / "OpenTRArena Screenshots";
#elif defined(__APPLE__)
        char desktop[MAXPATHLEN];
        const auto search = sysdir_start_search_path_enumeration(SYSDIR_DIRECTORY_DESKTOP, SYSDIR_DOMAIN_MASK_USER);
        if (sysdir_get_next_search_path_enumeration(search, desktop))
        {
            if (fs::path(desktop).is_absolute()) return desktop;
            const char *home = std::getenv("HOME");
            if (home && fs::path(home).is_absolute() && std::string_view(desktop).starts_with("~/"))
                return fs::path(home) / (desktop + 2);
        }
#else
        const char *home = std::getenv("HOME");
        const char *config = std::getenv("XDG_CONFIG_HOME");
        fs::path configDir = config ? config : "";
        if (!configDir.is_absolute() && home) configDir = fs::path(home) / ".config";
        if (configDir.is_absolute())
        {
            std::ifstream dirs(configDir / "user-dirs.dirs");
            constexpr std::string_view key = "XDG_PICTURES_DIR=";
            for (std::string line; std::getline(dirs, line);)
            {
                const auto start = line.find_first_not_of(" \t");
                if (start == std::string::npos || line.compare(start, key.size(), key) != 0) continue;
                const std::string raw = line.substr(start + key.size());
                std::istringstream input(raw);
                std::string pictures;
                if (!raw.starts_with('"') || !(input >> std::quoted(pictures))) break;
                if (raw.starts_with("\"$HOME/") && home && *home) pictures.replace(0, 5, home);
                if (fs::path(pictures).is_absolute()) return fs::path(pictures) / "OpenTRArena Screenshots";
                break;
            }
        }
#endif
        return fs::current_path();
    }
}

fs::path Rampage::saveScreenshot(const Surface &frame, const fs::path &directory)
{
    if (!frame.get()) throw std::runtime_error("Could not read the renderer's framebuffer");
    Surface rgb;
    rgb.init(SDL_ConvertSurfaceFormat(frame.get(), SDL_PIXELFORMAT_RGB24, 0));
    if (!rgb.get()) throw std::runtime_error(SDL_GetError());

    const fs::path folder = directory.empty() ? screenshotDirectory() : directory;
    fs::create_directories(folder);
    for (unsigned index = 0;; ++index)
    {
        char name[40];
        std::snprintf(name, sizeof(name), "OpenTRArena-%05u.png", index);
        const fs::path file = folder / name;
        // Write through the exclusively opened file so concurrent game instances keep distinct captures.
#ifdef _WIN32
        std::FILE *reserved = _wfopen(file.c_str(), L"wbx");
#else
        std::FILE *reserved = std::fopen(file.c_str(), "wbx");
#endif
        if (!reserved)
        {
            if (errno == EEXIST) continue;
            throw fs::filesystem_error("Could not create screenshot", file, std::error_code(errno, std::generic_category()));
        }
        png_image png{};
        png.version = PNG_IMAGE_VERSION;
        png.width = rgb.getWidth();
        png.height = rgb.getHeight();
        png.format = PNG_FORMAT_RGB;
        const bool written = png_image_write_to_stdio(&png, reserved, 0, rgb.get()->pixels, rgb.get()->pitch, nullptr) != 0;
        const int closed = std::fclose(reserved);
        if (written && closed == 0) return file;
        const std::error_code error(written ? errno : EIO, std::generic_category());
        std::error_code ignored;
        fs::remove(file, ignored);
        throw fs::filesystem_error(written ? "Could not close screenshot" : png.message, file, error);
    }
}
