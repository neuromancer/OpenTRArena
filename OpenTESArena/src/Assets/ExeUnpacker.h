#pragma once

#include <cstdint>

#include "components/utilities/Buffer.h"
#include "components/utilities/Span.h"

// For decompressing DOS executables compressed with PKLITE.
class ExeUnpacker
{
private:
	Buffer<uint8_t> exeData;
public:
	// Reads in a compressed EXE file and decompresses it.
	bool init(const char *filename);

	// Decodes up to dst's length from a PKLITE large-model stream. Returns bytes written, or -1 on invalid input.
	static int decode(Span<const uint8_t> src, Span<uint8_t> dst, bool encryptedLiterals);

	// Gets the decompressed executable data.
	Span<const uint8_t> getData() const;
};
