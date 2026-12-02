#include <algorithm>
#include <array>
#include <climits>
#include <string>
#include <vector>

#include "CFAFile.h"
#include "Compression.h"

#include "components/debug/Debug.h"
#include "components/utilities/Bytes.h"
#include "components/vfs/manager.hpp"

bool CFAFile::init(const char *filename, bool firstFrameOnly)
{
	Buffer<std::byte> src;
	if (!VFS::Manager::get().readCaseInsensitive(filename, &src))
	{
		DebugLogError("Could not read \"" + std::string(filename) + "\".");
		return false;
	}

	if (src.getCount() < 76) return false;
	const uint8_t *srcPtr = reinterpret_cast<const uint8_t*>(src.begin());

	// Read CFA header. Fortunately, all CFAs have headers, unlike IMGs and CIFs.
	const uint16_t widthUncompressed = Bytes::getLE16(srcPtr);
	const uint16_t height = Bytes::getLE16(srcPtr + 2);
	const uint16_t widthCompressed = Bytes::getLE16(srcPtr + 4);
	const uint16_t xOffset = Bytes::getLE16(srcPtr + 6);
	const uint16_t yOffset = Bytes::getLE16(srcPtr + 8);
	const uint8_t bitsPerPixel = *(srcPtr + 10); // Determines demuxing routine.
	const uint8_t frameCount = firstFrameOnly ? 1 : srcPtr[11];
	const uint16_t headerSize = Bytes::getLE16(srcPtr + 12);
	if (srcPtr[11] == 0 || bitsPerPixel < 1 || bitsPerPixel > 8 || widthUncompressed == 0 || height == 0 ||
		headerSize < 76 || headerSize > src.getCount() || widthCompressed != (widthUncompressed * bitsPerPixel + 7) / 8)
		return false;

	// Adapted from WinArena.

	// Pointer to the look-up conversion table. This is how the packed colors
	// are converted into useful palette indices.
	const uint8_t *lookUpTable = srcPtr + 76;

	// Line buffer (generously over-allocated for demuxing).
	Buffer<uint8_t> encoded(widthUncompressed + 16);
	encoded.fill(0);

	// Index values from demuxing are stored here each pass, and are
	// eventually translated into color indices.
	std::array<uint8_t, 8> translate;

	const int64_t packedSize = static_cast<int64_t>(widthCompressed) * height * frameCount;
	const int64_t pixels = static_cast<int64_t>(widthUncompressed) * height * frameCount;
	const int end = firstFrameOnly && srcPtr[11] > 1 ? Bytes::getLE16(srcPtr + 14) : src.getCount();
	if (pixels > INT_MAX || end < headerSize || end > src.getCount() || packedSize > (end - headerSize) * int64_t(128))
		return false;
	Buffer<uint8_t> decomp(static_cast<int>(packedSize));
	if (!Compression::decodeRLE({ srcPtr + headerSize, end - headerSize }, decomp)) return false;

	// Buffers for frame palette indices.
	this->images.init(frameCount);
	for (Buffer2D<uint8_t> &image : this->images)
	{
		image.init(widthUncompressed, height);
	}

	// Byte offset into bit-packed data. All frames are packed together,
	// so this value can simply be incremented by the compressed width.
	uint32_t offset = 0;

	for (Buffer2D<uint8_t> &dst : this->images)
	{
		uint8_t *dstPtr = dst.begin();

		// Destination buffer for the frame's decompressed palette indices.
		uint32_t dstOffset = 0;

		for (uint32_t y = 0; y < height; y++)
		{
			uint32_t count = widthUncompressed;

			// Copy the current line to the scratch buffer.
			const uint8_t *decompPtr = decomp.begin() + offset;
			std::copy(decompPtr, decompPtr + widthCompressed, encoded.begin());

			// Lambda for which demux routine to do, based on bits per pixel.
			bool validColors = true;
			auto runDemux = [dstOffset, &count, &encoded, &translate, lookUpTable, dstPtr, headerSize, &validColors](
				uint32_t end, void(*demux)(const uint8_t*, uint8_t*), uint32_t demuxMultiplier, uint32_t upToMin)
			{
				for (uint32_t x = 0; x < end; x++)
				{
					demux(encoded.begin() + (x * demuxMultiplier), translate.data());

					uint32_t upTo = std::min(upToMin, count);
					count -= upTo;

					for (uint32_t i = 0; i < upTo; i++)
					{
						const int dstIndex = (x * upToMin) + i + dstOffset;
						const uint8_t translateVal = translate[i];
						if (translateVal >= headerSize - 76) { validColors = false; return; }
						dstPtr[dstIndex] = lookUpTable[translateVal];
					}
				}
			};

			// Choose the demuxing routine.
			if (bitsPerPixel == 8)
			{
				// No demuxing needed.
				uint8_t *dstPtr = dst.begin();
				for (uint32_t x = 0; x < widthCompressed; x++)
				{
					const int dstIndex = x + dstOffset;
					dstPtr[dstIndex] = encoded[x];
				}
			}
			else if (bitsPerPixel == 7)
			{
				runDemux((widthCompressed + 6) / 7, CFAFile::demux7, 7, 8);
			}
			else if (bitsPerPixel == 6)
			{
				runDemux((widthCompressed + 2) / 3, CFAFile::demux6, 3, 4);
			}
			else if (bitsPerPixel == 5)
			{
				runDemux((widthCompressed + 4) / 5, CFAFile::demux5, 5, 8);
			}
			else if (bitsPerPixel == 4)
			{
				runDemux((widthCompressed + 1) / 2, CFAFile::demux4, 2, 4);
			}
			else if (bitsPerPixel == 3)
			{
				runDemux((widthCompressed + 2) / 3, CFAFile::demux3, 3, 8);
			}
			else if (bitsPerPixel == 2)
			{
				runDemux(widthCompressed, CFAFile::demux2, 1, 4);
			}
			else if (bitsPerPixel == 1)
			{
				runDemux(widthCompressed, CFAFile::demux1, 1, 8);
			}

			if (!validColors) return false;
			// Move offsets to the next compressed line of data.
			offset += widthCompressed;
			dstOffset += widthUncompressed;
		}
	}

	this->width = widthUncompressed;
	this->height = height;
	this->xOffset = xOffset;
	this->yOffset = yOffset;
	return true;
}

int CFAFile::getImageCount() const
{
	return this->images.getCount();
}

int CFAFile::getWidth() const
{
	return this->width;
}

int CFAFile::getHeight() const
{
	return this->height;
}

int CFAFile::getXOffset() const
{
	return this->xOffset;
}

int CFAFile::getYOffset() const
{
	return this->yOffset;
}

const uint8_t *CFAFile::getPixels(int index) const
{
	DebugAssert(index >= 0);
	DebugAssert(index < this->images.getCount());
	const Buffer2D<uint8_t> &image = this->images.get(index);
	return image.begin();
}

void CFAFile::demux1(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0x80) >> 7;
	dst[1] = (src[0] & 0x40) >> 6;
	dst[2] = (src[0] & 0x20) >> 5;
	dst[3] = (src[0] & 0x10) >> 4;
	dst[4] = (src[0] & 0x08) >> 3;
	dst[5] = (src[0] & 0x04) >> 2;
	dst[6] = (src[0] & 0x02) >> 1;
	dst[7] = src[0] & 0x01;
}

void CFAFile::demux2(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0xC0) >> 6;
	dst[1] = (src[0] & 0x30) >> 4;
	dst[2] = (src[0] & 0x0C) >> 2;
	dst[3] = src[0] & 0x03;
}

void CFAFile::demux3(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0xE0) >> 5;
	dst[1] = (src[0] & 0x1C) >> 2;
	dst[2] = ((src[0] & 0x03) << 1) | ((src[1] & 0x80) >> 7);
	dst[3] = (src[1] & 0x70) >> 4;
	dst[4] = (src[1] & 0x0E) >> 1;
	dst[5] = ((src[1] & 0x01) << 2) | ((src[2] & 0xC0) >> 6);
	dst[6] = (src[2] & 0x38) >> 3;
	dst[7] = src[2] & 0x07;
}

void CFAFile::demux4(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0xF0) >> 4;
	dst[1] = src[0] & 0x0F;
	dst[2] = (src[1] & 0xF0) >> 4;
	dst[3] = src[1] & 0x0F;
}

void CFAFile::demux5(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0xF8) >> 3;
	dst[1] = ((src[0] & 0x07) << 2) | ((src[1] & 0xC0) >> 6);
	dst[2] = (src[1] & 0x3E) >> 1;
	dst[3] = ((src[1] & 0x01) << 4) | ((src[2] & 0xF0) >> 4);
	dst[4] = ((src[2] & 0x0F) << 1) | ((src[3] & 0x80) >> 7);
	dst[5] = (src[3] & 0x7C) >> 2;
	dst[6] = ((src[3] & 0x03) << 3) | ((src[4] & 0xE0) >> 5);
	dst[7] = src[4] & 0x1F;
}

void CFAFile::demux6(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0xFC) >> 2;
	dst[1] = ((src[0] & 0x03) << 4) | ((src[1] & 0xF0) >> 4);
	dst[2] = ((src[1] & 0x0F) << 2) | ((src[2] & 0xC0) >> 6);
	dst[3] = src[2] & 0x3F;
}

void CFAFile::demux7(const uint8_t *src, uint8_t *dst)
{
	dst[0] = (src[0] & 0xFE) >> 1;
	dst[1] = ((src[0] & 0x01) << 6) | ((src[1] & 0xFC) >> 2);
	dst[2] = ((src[1] & 0x03) << 5) | ((src[2] & 0xF8) >> 3);
	dst[3] = ((src[2] & 0x07) << 4) | ((src[3] & 0xF0) >> 4);
	dst[4] = ((src[3] & 0x0F) << 3) | ((src[4] & 0xE0) >> 5);
	dst[5] = ((src[4] & 0x1F) << 2) | ((src[5] & 0xC0) >> 6);
	dst[6] = ((src[5] & 0x3F) << 1) | ((src[6] & 0x80) >> 7);
	dst[7] = src[6] & 0x7F;
}
