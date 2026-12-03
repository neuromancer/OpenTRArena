#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string_view>
#include <vector>

#include "manager.hpp"
#include "../archives/bsaarchive.hpp"
#include "../debug/Debug.h"
#include "../utilities/Span.h"
#include "../utilities/String.h"

namespace
{
	namespace fs = std::filesystem;
	std::vector<fs::path> gRootPaths;
	Archives::BsaArchive gGlobalBsa;
}

std::filesystem::path VFS::findDosFile(const fs::path &path)
{
	std::error_code ec;
	if (fs::is_regular_file(path, ec)) return path;

	const auto filename = path.filename().native();
	const auto lower = [](fs::path::value_type c) { return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c; };
	for (fs::directory_iterator it(path.has_parent_path() ? path.parent_path() : ".", ec), end; it != end; it.increment(ec))
	{
		const auto name = it->path().filename().native();
		std::basic_string_view<fs::path::value_type> candidate(name);
		if (candidate.size() >= 2 && candidate[candidate.size() - 2] == ';' && candidate.back() == '1')
			candidate.remove_suffix(2);
		if (std::ranges::equal(candidate, filename, {}, lower, lower) && it->is_regular_file(ec))
			return it->path();
	}
	return {};
}

VFS::Manager::Manager()
{
}

void VFS::Manager::initialize(fs::path rootPath)
{
	if (rootPath.empty()) rootPath = ".";
	const fs::path archive = findDosFile(rootPath / "GLOBAL.BSA");
	gGlobalBsa.load(archive.empty() ? rootPath / "GLOBAL.BSA" : archive);
	this->addDataPath(std::move(rootPath));
}

void VFS::Manager::addDataPath(fs::path path)
{
	if (path.empty()) path = ".";
	gRootPaths.push_back(std::move(path));
}

VFS::IStreamPtr VFS::Manager::open(const char *name, bool *inGlobalBSA)
{
	DebugAssert(name != nullptr);
	DebugAssert(inGlobalBSA != nullptr);

	// Look for a root directory that contains the file, preferring newest roots.
	for (int i = static_cast<int>(gRootPaths.size()) - 1; i >= 0; i--)
	{
		const fs::path filePath = gRootPaths[i] / name;

		std::error_code errorCode;
		if (std::filesystem::is_regular_file(filePath, errorCode))
		{
			auto stream = std::make_shared<std::ifstream>(filePath, std::ios::binary);
			if (*stream)
			{
				*inGlobalBSA = false;
				return stream;
			}
		}
	}

	// Not a loose file, try GLOBAL.BSA instead.
	Archives::IStreamPtr bsaStream = gGlobalBsa.open(name);
	*inGlobalBSA = bsaStream != nullptr;
	return bsaStream;
}

VFS::IStreamPtr VFS::Manager::open(const char *name)
{
	bool dummy;
	return this->open(name, &dummy);
}

VFS::IStreamPtr VFS::Manager::openCaseInsensitive(const char *name, bool *inGlobalBSA)
{
	// Since the given filename is assumed to be unique in its directory, we only need to
	// worry about filenames just like it but with different casing.
	std::string newName = name;

	// Case 1: upper first character, lower rest.
	newName.front() = std::toupper(newName.front());
	std::for_each(newName.begin() + 1, newName.end(),
		[](char &c) { c = std::tolower(c); });

	IStreamPtr stream = this->open(newName.c_str(), inGlobalBSA);

	if (stream != nullptr)
	{
		return stream;
	}
	else
	{
		// Case 2: all uppercase.
		for (char &c : newName)
		{
			c = std::toupper(c);
		}

		stream = this->open(newName.c_str(), inGlobalBSA);

		if (stream != nullptr) return stream;
	}

	for (auto it = gRootPaths.rbegin(); it != gRootPaths.rend(); ++it)
	{
		const fs::path file = findDosFile(*it / name);
		if (file.empty()) continue;
		auto loose = std::make_shared<std::ifstream>(file, std::ios::binary);
		if (*loose)
		{
			*inGlobalBSA = false;
			return loose;
		}
	}
	return nullptr;
}

VFS::IStreamPtr VFS::Manager::openCaseInsensitive(const char *name)
{
	bool dummy;
	return this->openCaseInsensitive(name, &dummy);
}

bool VFS::Manager::read(const char *name, Buffer<std::byte> *dst, bool *inGlobalBSA)
{
	DebugAssert(name != nullptr);
	DebugAssert(dst != nullptr);

	VFS::IStreamPtr stream = this->open(name, inGlobalBSA);
	if (stream == nullptr)
	{
		DebugLogErrorFormat("Could not open \"%s\".", name);
		return false;
	}

	stream->seekg(0, std::ios::end);
	dst->init(static_cast<int>(stream->tellg()));
	stream->seekg(0, std::ios::beg);
	stream->read(reinterpret_cast<char*>(dst->begin()), dst->getCount());
	return true;
}

bool VFS::Manager::read(const char *name, Buffer<std::byte> *dst)
{
	bool dummy;
	return this->read(name, dst, &dummy);
}

bool VFS::Manager::readCaseInsensitive(const char *name, Buffer<std::byte> *dst, bool *inGlobalBSA)
{
	DebugAssert(name != nullptr);
	DebugAssert(dst != nullptr);

	VFS::IStreamPtr stream = this->openCaseInsensitive(name, inGlobalBSA);
	if (stream == nullptr)
	{
		DebugLogErrorFormat("Could not open \"%s\".", name);
		return false;
	}

	stream->seekg(0, std::ios::end);
	dst->init(static_cast<int>(stream->tellg()));
	stream->seekg(0, std::ios::beg);
	stream->read(reinterpret_cast<char*>(dst->begin()), dst->getCount());
	return true;
}

bool VFS::Manager::readCaseInsensitive(const char *name, Buffer<std::byte> *dst)
{
	bool dummy;
	return this->readCaseInsensitive(name, dst, &dummy);
}

bool VFS::Manager::exists(const char *name)
{
	for (int i = static_cast<int>(gRootPaths.size()) - 1; i >= 0; i--)
	{
		const fs::path filePath = gRootPaths[i] / name;
		
		std::error_code errorCode;
		if (std::filesystem::exists(filePath, errorCode))
		{
			return true;
		}
	}

	return gGlobalBsa.exists(name);
}

std::vector<std::string> VFS::Manager::getFilesWithExtensionRecursively(const fs::path &directoryPath, const char *extension)
{
	std::vector<std::string> filenames;
	std::error_code ec;
	for (fs::recursive_directory_iterator it(directoryPath, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec))
	{
		const auto &dirEntry = *it;
		std::error_code errorCode;
		if (!dirEntry.is_regular_file(errorCode))
		{
			continue;
		}

		const std::filesystem::path filePath = dirEntry.path();
		const std::string fileExtension = filePath.extension().string();
		if (!StringView::caseInsensitiveEquals(StringView::getExtension(fileExtension), extension))
		{
			continue;
		}

		const std::filesystem::path fileRelativePath = std::filesystem::relative(filePath, directoryPath);
		filenames.emplace_back(fileRelativePath.generic_string());
	}

	std::sort(filenames.begin(), filenames.end());
	return filenames;
}

std::vector<std::string> VFS::Manager::listFilesWithExtension(const char *extension) const
{
	std::vector<std::string> filenames;
	for (int i = static_cast<int>(gRootPaths.size()) - 1; i >= 0; i--)
	{
		const fs::path &rootPath = gRootPaths[i];
		std::vector<std::string> filenamesInRootPath = VFS::Manager::getFilesWithExtensionRecursively(rootPath, extension);
		if (!filenamesInRootPath.empty())
		{
			filenames.insert(filenames.end(), filenamesInRootPath.begin(), filenamesInRootPath.end());
		}
	}

	Span<const std::string> bsaList = gGlobalBsa.list();
	for (const std::string &bsaEntryFilename : bsaList)
	{
		const std::string_view bsaEntryFileExtension = StringView::getExtension(bsaEntryFilename);
		if (!StringView::caseInsensitiveEquals(bsaEntryFileExtension, extension))
		{
			continue;
		}

		filenames.emplace_back(bsaEntryFilename);
	}

	return filenames;
}
