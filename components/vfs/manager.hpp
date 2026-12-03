#pragma once

#include <cstddef>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "../utilities/Buffer.h"

namespace VFS
{

using IStreamPtr = std::shared_ptr<std::istream>;

// Finds a loose DOS file, including case variants and ISO 9660's optional ";1" suffix.
std::filesystem::path findDosFile(const std::filesystem::path &path);

class Manager
{
	Manager(const Manager&) = delete;
	Manager& operator=(const Manager&) = delete;

	static std::vector<std::string> getFilesWithExtensionRecursively(const std::filesystem::path &directoryPath, const char *extension);

	Manager();
public:
	void initialize(std::filesystem::path rootPath = {});
	void addDataPath(std::filesystem::path path);

	IStreamPtr open(const char *name, bool *inGlobalBSA);
	IStreamPtr open(const char *name);

	// Opens a DOS filename across the different casing used on floppy and CD installations.
	IStreamPtr openCaseInsensitive(const char *name, bool *inGlobalBSA);
	IStreamPtr openCaseInsensitive(const char *name);

	// Convenience functions for opening and reading a file into the output parameters.
	bool read(const char *name, Buffer<std::byte> *dst, bool *inGlobalBSA);
	bool read(const char *name, Buffer<std::byte> *dst);
	bool readCaseInsensitive(const char *name, Buffer<std::byte> *dst, bool *inGlobalBSA);
	bool readCaseInsensitive(const char *name, Buffer<std::byte> *dst);

	bool exists(const char *name);
	std::vector<std::string> listFilesWithExtension(const char *extension) const;

	static Manager &get()
	{
		static Manager manager;
		return manager;
	}
};

} // namespace VFS
