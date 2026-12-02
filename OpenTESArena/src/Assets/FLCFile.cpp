#include <algorithm>
#include <array>
#include <limits>

#include "Compression.h"
#include "FLCFile.h"

#include "components/debug/Debug.h"
#include "components/utilities/Buffer.h"
#include "components/utilities/Bytes.h"
#include "components/utilities/String.h"
#include "components/vfs/manager.hpp"

enum class FileType : uint16_t
{
	FLC_TYPE = 0xAF12
};

enum class ChunkType : uint16_t
{
	COLOR_256 = 0x04, // 256 color palette.
	FLI_SS2 = 0x07, // DELTA_FLC.
	COLOR_64 = 0x0B, // 64 color palette.
	FLI_LC = 0x0C, // DELTA_FLI.
	BLACK = 0x0D, // Entire frame is color 0.
	FLI_BRUN = 0x0F, // BYTE_RUN.
	FLI_COPY = 0x10, // Uncompressed pixels.
	PSTAMP = 0x12 // A 64x32 icon for the first full frame.
};

enum class FrameType : uint16_t
{
	PREFIX_CHUNK = 0xF100,
	FRAME_TYPE = 0xF1FA
};

struct FLICHeader
{
	uint32_t size;          // Size of FLIC including this header.
	uint16_t type;          // File type 0xAF11, 0xAF12, 0xAF30, 0xAF44, ...
	uint16_t frames;        // Number of frames in first segment.
	uint16_t width;         // FLIC width in pixels.
	uint16_t height;        // FLIC height in pixels.
	uint16_t depth;         // Bits per pixel (usually 8).
	uint16_t flags;         // Set to zero or to three.
	uint32_t speed;         // Delay between frames (in milliseconds).
	uint16_t reserved1;     // Set to zero.
	uint32_t created;       // Date of FLIC creation (FLC only).
	uint32_t creator;       // Serial number or compiler id (FLC only).
	uint32_t updated;       // Date of FLIC update (FLC only).
	uint32_t updater;       // Serial number (FLC only), see creator.
	uint16_t aspect_dx;     // Width of square rectangle (FLC only).
	uint16_t aspect_dy;     // Height of square rectangle (FLC only).
	uint16_t ext_flags;     // EGI: flags for specific EGI extensions.
	uint16_t keyframes;     // EGI: key-image frequency.
	uint16_t totalframes;   // EGI: total number of frames (segments).
	uint32_t req_memory;    // EGI: maximum chunk size (uncompressed).
	uint16_t max_regions;   // EGI: max. number of regions in a CHK_REGION chunk.
	uint16_t transp_num;    // EGI: number of transparent levels.
	std::array<uint8_t, 20> reserved2; // Set to zero.
	uint32_t oframe1;       // Offset to frame 1 (FLC only).
	uint32_t oframe2;       // Offset to frame 2 (FLC only).
	std::array<uint8_t, 40> reserved3; // Set to zero.
};

struct FrameHeader
{
	uint32_t size; // Total size of frame.
	FrameType type; // Frame identifier.
	uint16_t chunkCount; // Number of chunks in this frame.
	std::array<uint8_t, 8> reserved; // Set to zero.

	FrameHeader(uint32_t size, uint16_t type, uint16_t chunkCount)
	{
		this->size = size;
		this->type = static_cast<FrameType>(type);
		this->chunkCount = chunkCount;
	}
};

struct ChunkHeader
{
	uint32_t size; // Total size of chunk.
	ChunkType type; // Chunk identifier.

	ChunkHeader(uint32_t chunkSize, uint16_t chunkType)
	{
		this->size = chunkSize;
		this->type = static_cast<ChunkType>(chunkType);
	}
};

bool FLCFile::init(const char *filename)
{
	Buffer<std::byte> src;
	auto &vfs = VFS::Manager::get();
	const bool read = vfs.exists(filename) ? vfs.read(filename, &src) : vfs.readCaseInsensitive(filename, &src);
	if (!read || src.getCount() < 128)
	{
		DebugLogError("Could not read \"" + std::string(filename) + "\".");
		return false;
	}

	const uint8_t *srcPtr = reinterpret_cast<const uint8_t*>(src.begin());
	const uint32_t srcSize = static_cast<uint32_t>(src.getCount());

	// Get the header data. Some of it is just miscellaneous (last updated, etc.),
	// or only used in later versions with the EGI modifications.
	FLICHeader header;
	header.size = Bytes::getLE32(srcPtr);
	header.type = Bytes::getLE16(srcPtr + 4);
	header.frames = Bytes::getLE16(srcPtr + 6);
	header.width = Bytes::getLE16(srcPtr + 8);
	header.height = Bytes::getLE16(srcPtr + 10);
	header.depth = Bytes::getLE16(srcPtr + 12);
	header.flags = Bytes::getLE16(srcPtr + 14);
	header.speed = Bytes::getLE32(srcPtr + 16);

	// This class will only support the format used by Arena (0xAF12) for now.
	if (header.type != static_cast<int>(FileType::FLC_TYPE))
	{
		DebugLogError("Unsupported file type \"" + std::to_string(header.type) + "\".");
		return false;
	}

	if (!header.frames || !header.width || !header.height ||
		header.width > std::numeric_limits<int>::max() / header.height) return false;
	this->images.clear();
	this->palettes.clear();
	this->secondsPerFrame = static_cast<double>(header.speed) / 1000.0;
	this->width = header.width;
	this->height = header.height;

	// Current state of the frame's palette indices. Completely updated by byte runs
	// and partially updated by delta frames.
	Buffer2D<uint8_t> framePixels(this->width, this->height);
	framePixels.fill(0);

	// Start decoding frames. The data starts after the header.
	uint32_t dataOffset = sizeof(FLICHeader);
	while (this->getFrameCount() < header.frames)
	{
		if (srcSize - dataOffset < sizeof(FrameHeader)) return false;
		const uint8_t *framePtr = srcPtr + dataOffset;
		const FrameHeader frameHeader(Bytes::getLE32(framePtr),
			Bytes::getLE16(framePtr + 4), Bytes::getLE16(framePtr + 6));

		if (frameHeader.size < sizeof(FrameHeader) || frameHeader.size > srcSize - dataOffset) return false;
		if (frameHeader.type == FrameType::FRAME_TYPE)
		{
			// Check each chunk's type and decode its data if relevant.
			uint32_t chunkOffset = sizeof(FrameHeader);
			for (uint16_t i = 0; i < frameHeader.chunkCount; i++)
			{
				// Pointer to the chunk's header.
				if (frameHeader.size - chunkOffset < 6) return false;
				const uint8_t *chunkPtr = framePtr + chunkOffset;

				const ChunkHeader chunkHeader(Bytes::getLE32(chunkPtr),
					Bytes::getLE16(chunkPtr + 4));

				// The struct alignment of 8 means sizeof(ChunkHeader) wouldn't
				// be accurate here, so 6 is used instead.
				if (chunkHeader.size < 6 || chunkHeader.size > frameHeader.size - chunkOffset) return false;
				const uint8_t *chunkData = chunkPtr + 6;
				const int dataSize = static_cast<int>(chunkHeader.size - 6);

				// Just concerned with palettes, full frames, and delta frames.
				if (chunkHeader.type == ChunkType::COLOR_256)
				{
					// Palette.
					Palette palette;
					if (this->palettes.empty()) palette.fill(Colors::Black);
					else palette = this->palettes.back();
					if (!FLCFile::readPalette(chunkData, dataSize, &palette))
					{
						DebugLogError("Could not read .FLC palette.");
						return false;
					}

					this->palettes.emplace_back(std::move(palette));
				}
				else if (chunkHeader.type == ChunkType::FLI_BRUN)
				{
					// Full frame chunk.
					if (!this->decodeFullFrame(chunkData, dataSize, framePixels)) return false;
				}
				else if (chunkHeader.type == ChunkType::FLI_SS2)
				{
					// Delta frame chunk.
					if (!this->decodeDeltaFrame(chunkData, dataSize, framePixels)) return false;
				}
				else
				{
					// Ignoring other chunk types for now since they're not needed.
					/*DebugLog("Unrecognized chunk type \"" +
						std::to_string(static_cast<int>(chunkHeader.type)) + "\".");*/
				}

				chunkOffset += chunkHeader.size;
			}

			// A frame with no pixel chunks holds the previous image. Keep its display time.
			if (this->palettes.empty()) this->palettes.emplace_back().fill(Colors::Black);
			Buffer2D<uint8_t> image(this->width, this->height);
			std::copy(framePixels.begin(), framePixels.end(), image.begin());
			this->images.emplace_back(static_cast<int>(this->palettes.size()) - 1, std::move(image));
		}
		else if (frameHeader.type == FrameType::PREFIX_CHUNK)
		{
			// .CEL prefix chunk, can be skipped.
		}
		else
		{
			DebugLogError("Unrecognized frame type \"" +
				std::to_string(static_cast<int>(frameHeader.type)) + "\".");
			return false;
		}

		dataOffset += frameHeader.size;
	}

	// The declared frame count excludes the optional wraparound delta.
	return true;
}

bool FLCFile::readPalette(const uint8_t *chunkData, int chunkSize, Palette *dst)
{
	DebugAssert(chunkData != nullptr);
	DebugAssert(dst != nullptr);

	if (chunkSize < 2) return false;
	const int packets = Bytes::getLE16(chunkData);
	int offset = 2, index = 0;
	for (int i = 0; i < packets; ++i)
	{
		if (chunkSize - offset < 2) return false;
		index += chunkData[offset++];
		const int encoded = chunkData[offset++];
		const int count = encoded == 0 ? 256 : encoded;
		if (index + count > static_cast<int>(dst->size()) || chunkSize - offset < count * 3) return false;
		for (int j = 0; j < count; ++j)
		{
			(*dst)[index++] = Color(chunkData[offset], chunkData[offset + 1], chunkData[offset + 2], 255);
			offset += 3;
		}
	}

	return true;
}

bool FLCFile::decodeFullFrame(const uint8_t *chunkData,
	int chunkSize, Buffer2D<uint8_t> &initialFrame)
{
	// Decode a fullscreen image chunk. Most likely the first image in the FLIC.
	uint8_t *decomp = initialFrame.begin();

	// The chunk data is organized in rows, and each row has packets of compressed
	// pixels. The number of lines is the height of the FLIC.
	const int lineCount = this->height;

	int offset = 0;
	for (int rowsDone = 0; rowsDone < lineCount; rowsDone++)
	{
		// The first byte of each line is the ignored packet count. The total width 
		// of the line after decoding pixels is used instead.
		offset++;

		// Read and process packets until the pixel count for the row is equal to 
		// the width.
		int rowPixelsDone = 0;
		while (rowPixelsDone < this->width)
		{
			// The meaning of "type" depends on its sign.
			if (chunkSize - offset < 2) return false;
			const int type = static_cast<int8_t>(chunkData[offset]);
			if (std::abs(type) > this->width - rowPixelsDone) return false;

			if (type > 0)
			{
				// The packet contains one pixel that is repeated by the absolute 
				// value of "type". This is probably used frequently for black pixels.
				const uint8_t pixel = *(chunkData + offset + 1);

				for (int i = 0; i < type; i++)
				{
					decomp[(rowPixelsDone + i) + (rowsDone * this->width)] = pixel;
				}

				rowPixelsDone += type;
				offset += 2;
			}
			else if (type < 0)
			{
				// "Type" is a pixel count for how many to copy from the packet 
				// to the output.
				const int pixelCount = -type;
				if (pixelCount > chunkSize - offset - 1) return false;

				for (int i = 0; i < pixelCount; i++)
				{
					const uint8_t pixel = *(chunkData + offset + 1 + i);
					decomp[(rowPixelsDone + i) + (rowsDone * this->width)] = pixel;
				}

				rowPixelsDone += pixelCount;
				offset += 1 + pixelCount;
			}
			else
			{
				return false;
			}
		}
	}

	return true;
}

bool FLCFile::decodeDeltaFrame(const uint8_t *chunkData,
	int chunkSize, Buffer2D<uint8_t> &initialFrame)
{
	// Decode a delta frame chunk. The majority of FLIC frames are this format.

	// The line count is the number of rows with encoded packets.
	if (chunkSize < 2) return false;
	const uint16_t lineCount = Bytes::getLE16(chunkData);

	// Current row.
	int y = 0;

	// Byte offset in chunkData.
	int offset = 2;

	for (int linesDone = 0; linesDone < lineCount; y++, linesDone++)
	{
		// The packet count is obtained from a packet whose two most significant 
		// bits are zero.
		int packetCount = 0;

		// Walk through the data until a non-negative packet is found.
		uint8_t *initialFramePtr = initialFrame.begin();
		for (;;)
		{
			if (chunkSize - offset < 2 || y >= this->height) return false;
			const int16_t packet = Bytes::getLE16(chunkData + offset);
			offset += 2;

			// Check if the two most significant bits are set.
			const bool bit15 = (packet & 0x8000) != 0;
			const bool bit14 = (packet & 0x4000) != 0;

			if (bit15)
			{
				if (bit14)
				{
					// Bit 15 and 14 are set. Skip some rows.
					const int skipCount = -packet;
					y += skipCount;
				}
				else
				{
					// Bit 15 (the sign bit) is set. Set the last pixel in the row using
					// the lower byte of the packet.
					const uint8_t pixel = packet & 0x00FF;
					const int dstIndex = (this->width - 1) + (y * this->width);
					initialFramePtr[dstIndex] = pixel;
				}
			}
			else
			{
				// Bit 15 and 14 are both zero. Use the packet's value as the count.
				packetCount = packet;
				break;
			}
		}

		// Current column in the row.
		int x = 0;

		// A packet with a non-negative value was found. Decode the following bytes
		// and write their values to the output buffer.
		for (int i = 0; i < packetCount; i++)
		{
			// The first byte is the column skip count.
			if (chunkSize - offset < 2) return false;
			x += *(chunkData + offset);

			// The second byte is the type (or count).
			const int count = static_cast<int8_t>(chunkData[offset + 1]);
			offset += 2;
			if (2 * std::abs(count) > this->width - x || (count < 0 ? 2 : 2 * count) > chunkSize - offset) return false;

			// The sign of "count" determines how the next few bytes are interpreted.
			if (count > 0)
			{
				// Read "count" * 2 colors and write them to the output frame.
				for (int j = 0; (j < count) && (x < this->width); j++)
				{
					const uint8_t color1 = *(chunkData + offset);
					const uint8_t color2 = *(chunkData + offset + 1);

					initialFramePtr[x + (y * this->width)] = color1;
					x++;

					if (x < this->width)
					{
						initialFramePtr[x + (y * this->width)] = color2;
						x++;
					}

					offset += 2;
				}
			}
			else if (count < 0)
			{
				// Read two colors and duplicate them "count" times.
				const uint8_t color1 = *(chunkData + offset);
				const uint8_t color2 = *(chunkData + offset + 1);

				// Reverse the sign of count so it's positive.
				const int positiveCount = -count;

				for (int j = 0; (j < positiveCount) && (x < this->width); j++)
				{
					initialFramePtr[x + (y * this->width)] = color1;
					x++;

					if (x < this->width)
					{
						initialFramePtr[x + (y * this->width)] = color2;
						x++;
					}
				}

				offset += 2;
			}
		}
	}

	return true;
}

int FLCFile::getFrameCount() const
{
	return static_cast<int>(this->images.size());
}

double FLCFile::getSecondsPerFrame() const
{
	return this->secondsPerFrame;
}

int FLCFile::getWidth() const
{
	return this->width;
}

int FLCFile::getHeight() const
{
	return this->height;
}

const Palette &FLCFile::getFramePalette(int index) const
{
	DebugAssertIndex(this->images, index);
	const int paletteIndex = this->images[index].first;

	DebugAssertIndex(this->palettes, paletteIndex);
	return this->palettes[paletteIndex];
}

const uint8_t *FLCFile::getPixels(int index) const
{
	DebugAssertIndex(this->images, index);
	const Buffer2D<uint8_t> &image = this->images[index].second;
	return image.begin();
}
