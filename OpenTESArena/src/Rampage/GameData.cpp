#include "GameData.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#elif defined(__linux__)
#include <mntent.h>
#endif

#include "../Utilities/Platform.h"
#include "components/archives/bsaarchive.hpp"
#include "components/vfs/manager.hpp"

namespace
{
    namespace fs = std::filesystem;

#ifdef _WIN32
    // Probing an empty optical drive should return a file error without opening an Insert Disc dialog.
    struct QuietMediaErrors
    {
        DWORD previous = GetThreadErrorMode();
        QuietMediaErrors() { SetThreadErrorMode(previous | SEM_FAILCRITICALERRORS, nullptr); }
        ~QuietMediaErrors() { SetThreadErrorMode(previous, nullptr); }
    };
#endif

    std::optional<Rampage::GameData> detect(const fs::path &path)
    {
        if (path.empty()) return std::nullopt;
        const auto archiveFile = VFS::findDosFile(path / "GLOBAL.BSA");
        if (archiveFile.empty()) return std::nullopt;
        Archives::BsaArchive archive;
        archive.load(archiveFile);
        if (!archive.exists("LEVEL4.INF")) return std::nullopt;
        // Both editions call their archive GLOBAL.BSA. Only retail contains the ground floor.
        const bool demo = !archive.exists("LEVEL1.INF");
        const auto map = VFS::findDosFile(path / (demo ? "DEMO.MIF" : "GAME.MIF"));
        if (map.empty() || !std::ifstream(map, std::ios::binary)) return std::nullopt;
        return Rampage::GameData{path, demo ? Rampage::Edition::Demo : Rampage::Edition::Retail};
    }

    std::vector<fs::path> mountedMedia()
    {
        std::vector<fs::path> paths;
#ifdef _WIN32
        const DWORD drives = GetLogicalDrives();
        wchar_t root[] = L"A:\\";
        for (int i = 0; i < 26; ++i)
        {
            root[0] = static_cast<wchar_t>(L'A' + i);
            if ((drives & (1UL << i)) && GetDriveTypeW(root) == DRIVE_CDROM)
                paths.emplace_back(root);
        }

        // A volume GUID also reaches a CD mounted in a folder without a drive letter.
        wchar_t volume[MAX_PATH];
        const HANDLE search = FindFirstVolumeW(volume, MAX_PATH);
        if (search != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (GetDriveTypeW(volume) == DRIVE_CDROM) paths.emplace_back(volume);
            } while (FindNextVolumeW(search, volume, MAX_PATH));
            FindVolumeClose(search);
        }
#elif defined(__APPLE__)
        struct statfs *mounts = nullptr;
        const int count = getmntinfo(&mounts, MNT_NOWAIT);
        for (int i = 0; i < count; ++i)
        {
            const fs::path path = mounts[i].f_mntonname;
            const std::string_view type = mounts[i].f_fstypename;
            if (type == "cd9660" || type == "udf" || ((mounts[i].f_flags & MNT_LOCAL) && path.parent_path() == "/Volumes"))
                paths.push_back(path);
        }
#elif defined(__linux__)
        // The mount table includes both desktop automounts and ISOs mounted at a custom path.
        FILE *mounts = setmntent("/proc/self/mounts", "r");
        if (!mounts) mounts = setmntent("/etc/mtab", "r");
        if (mounts)
        {
            while (const mntent *mount = getmntent(mounts))
            {
                const std::string_view type = mount->mnt_type, path = mount->mnt_dir;
                if (type == "iso9660" || type == "udf" || type == "fuseiso" || type == "fuse.fuseiso" ||
                    path.starts_with("/run/media/") || path.starts_with("/media/"))
                    paths.emplace_back(path);
            }
            endmntent(mounts);
        }
#endif
        std::sort(paths.begin(), paths.end());
        return paths;
    }
}

Rampage::GameData Rampage::findGameData(const fs::path &requested)
{
    const std::string files = "GLOBAL.BSA and its matching GAME.MIF (retail) or DEMO.MIF (demo)";
    if (!requested.empty())
    {
        if (auto data = detect(requested)) return *data;
        const auto label = requested.u8string();
        throw std::runtime_error("Expected " + files + " in " + std::string(label.begin(), label.end()));
    }

    const std::string base = Platform::getBasePath();
    const fs::path exeDir = std::u8string(base.begin(), base.end());
    std::error_code ec;
    const fs::path cwd = fs::current_path(ec);
    if (auto data = detect(cwd)) return *data;
    std::optional<GameData> demo;
    const auto probe = [&](const fs::path &path) -> std::optional<GameData> {
        auto data = detect(path);
        if (data && data->edition == Edition::Retail) return data;
        if (data && !demo) demo = data;
        return std::nullopt;
    };
    for (const auto &path : {exeDir / "gamedata/full", exeDir, cwd / "gamedata/full",
                             (exeDir / "../gamedata/full").lexically_normal(),
                             exeDir / "gamedata/demo", cwd / "gamedata/demo", (exeDir / "../gamedata/demo").lexically_normal()})
        if (auto data = probe(path)) return *data;
#ifdef _WIN32
    const QuietMediaErrors quietMediaErrors;
#endif
    for (const auto &path : mountedMedia())
        if (auto data = probe(path)) return *data;
    if (demo) return *demo;
    throw std::runtime_error("Could not find " + files + ". Pass the directory containing the game files to rampage.");
}
