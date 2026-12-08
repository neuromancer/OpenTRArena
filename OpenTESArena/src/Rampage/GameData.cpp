#include "GameData.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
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
        if (!archive.exists("LEVEL4.INF") || !archive.exists("MAINMENU.MNU")) return std::nullopt;
        const bool demo = !archive.exists("LEVEL1.INF");
        if (!demo)
        {
            // The CD and installed floppy share GAME.MIF and the same BSA filenames.
            // UPHK95.CFA is 25,711 bytes on CD and 25,619 on floppy.
            const auto weapon = archive.open("UPHK95.CFA");
            if (!weapon || weapon->seekg(0, std::ios::end).tellg() != 25711) return std::nullopt;
        }
        const auto map = VFS::findDosFile(path / (demo ? "DEMO.MIF" : "GAME.MIF"));
        if (map.empty()) return std::nullopt;
        std::ifstream input(map, std::ios::binary);
        std::array<char, 25> header;
        // MHDR's starting floor is zero-based. The demo starts on floor four, the CD on floor one.
        if (!input.read(header.data(), header.size()) || std::string_view(header.data(), 4) != "MHDR" ||
            header[24] != (demo ? 3 : 0)) return std::nullopt;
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

    std::string folderName(const fs::path &path)
    {
        std::string name;
        for (const auto c : path.filename().u8string())
        {
            if (c >= 'A' && c <= 'Z') name += static_cast<char>(c - 'A' + 'a');
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) name += static_cast<char>(c);
        }
        return name;
    }

    bool gameFolder(std::string_view name)
    {
        return name == "rampage" || name == "rampagedemo" || name == "rampagecd" || name == "rampagecdrom" ||
            name == "termramp" || name == "ramdem" || name == "opentrarena" ||
            name.starts_with("theterminatorrampage") || name.starts_with("terminatorrampage") ||
            name.starts_with("terminatortherampage");
    }

    bool layoutFolder(std::string_view name)
    {
        return gameFolder(name) || name == "games" || name == "gamedata" || name == "full" || name == "demo" ||
            name == "cd" || name == "cdrom" || name == "ramdata" || name == "dos";
    }

    struct InstallationSearch
    {
        std::vector<Rampage::GameData> found;
        std::map<fs::path, int> visited;

        void children(const fs::path &parent, int depth, bool (*matches)(std::string_view))
        {
            std::vector<fs::path> paths;
            std::error_code ec;
            for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec))
            {
                if (matches(folderName(it->path())))
                    paths.push_back(it->path());
            }
            std::sort(paths.begin(), paths.end());
            for (const auto &path : paths) folder(path, depth);
        }

        void folder(const fs::path &directory, int depth = 0)
        {
            if (directory.empty()) return;
            std::error_code ec;
            const auto path = fs::canonical(directory, ec);
            if (ec || !fs::is_directory(path, ec)) return;
            auto [it, fresh] = visited.try_emplace(path, depth);
            if (!fresh && it->second <= depth) return;
            it->second = depth;
            if (fresh)
            {
                const auto sameFolder = [&](const auto &other) { return fs::equivalent(path, other.directory, ec); };
                if (auto data = detect(path); data && std::none_of(found.begin(), found.end(), sameFolder))
                    found.push_back(std::move(*data));
            }
            if (depth < 3) children(path, depth + 1, layoutFolder);
        }
    };
}

std::vector<Rampage::GameData> Rampage::discoverGameData(const fs::path &directory)
{
#ifdef _WIN32
    const QuietMediaErrors quietMediaErrors;
#endif
    std::error_code ec;
    const auto rootDirectory = directory.empty() ? fs::current_path(ec) : directory;
    const auto preferred = fs::canonical(rootDirectory, ec);
    InstallationSearch search;
    if (!ec) search.folder(preferred);
    if (directory.empty())
    {
        const auto base = Platform::getBasePath();
        const fs::path exe = std::u8string(base.begin(), base.end());
        search.folder(exe);
        search.folder(exe / ".." / "gamedata");
        for (const auto &mount : mountedMedia()) search.folder(mount);
#ifdef _WIN32
        const wchar_t *home = _wgetenv(L"USERPROFILE");
        if (const wchar_t *drive = _wgetenv(L"SystemDrive"))
        {
            const fs::path root = fs::path(drive) / L"\\";
            for (const auto &library : {root, root / "Games", root / "GOG Games"})
                search.children(library, 0, gameFolder);
        }
        for (const auto *variable : {L"ProgramFiles", L"ProgramFiles(x86)"})
        {
            if (const auto *value = _wgetenv(variable))
            {
                const fs::path root(value);
                for (const auto &library : {root, root / "GOG Games", root / "GOG Galaxy" / "Games"})
                    search.children(library, 0, gameFolder);
            }
        }
#else
        const char *home = std::getenv("HOME");
#endif
        if (home && *home)
        {
            const fs::path root(home);
            for (const auto &library : {root / "Games", root / "Games" / "Heroic", root / "GOG Games"})
                search.children(library, 0, gameFolder);
        }
        for (const auto &library : Platform::getSteamLibraryPaths())
            search.children(fs::path(std::u8string(library.begin(), library.end())) / "steamapps" / "common", 0, gameFolder);
    }
    else if (!preferred.empty()) search.children(preferred / "steamapps" / "common", 0, gameFolder);
    auto first = search.found.begin();
    if (first != search.found.end() && first->directory == preferred) ++first;
    std::stable_partition(first, search.found.end(), [](const auto &data) { return data.edition == Edition::Retail; });
    return std::move(search.found);
}

Rampage::GameData Rampage::findGameData(const fs::path &requested)
{
#ifdef _WIN32
    const QuietMediaErrors quietMediaErrors;
#endif
    std::error_code ec;
    const auto direct = requested.empty() ? fs::current_path(ec) : requested;
    if (auto data = detect(direct)) return *data;
    const std::string files = "GLOBAL.BSA and its matching GAME.MIF (CD-ROM) or DEMO.MIF (demo)";
    if (!requested.empty())
    {
        const auto label = requested.u8string();
        throw std::runtime_error("Expected " + files + " in " + std::string(label.begin(), label.end()));
    }
    const auto installations = discoverGameData();
    if (!installations.empty()) return installations.front();
    throw std::runtime_error("Could not find " + files + ". Pass the directory containing the game files to rampage.");
}
