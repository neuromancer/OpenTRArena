#include "Compression.h"

#include "components/debug/Debug.h"
#include "components/utilities/Bytes.h"

bool Compression::decodeRLE(Span<const uint8_t> encoded, Span<uint8_t> dst)
{
	auto out = dst.begin();
	const uint8_t *src = encoded.begin();
	const uint8_t *end = encoded.end();
	while (out != dst.end())
	{
		if (src == end) return false;
		const uint8_t control = *src++;
		const int count = (control & 0x7F) + 1;
		if (dst.end() - out < count) return false;
		if ((control & 0x80) != 0)
		{
			if (src == end) return false;
			out = std::fill_n(out, count, *src++);
		}
		else
		{
			if (end - src < count) return false;
			out = std::copy_n(src, count, out);
			src += count;
		}
	}
	return true;
}

void Compression::decodeRLEWords(const uint8_t *src, int stopCount, Span<uint8_t> out)
{
	int i = 0;
	int o = 0;

	while (o < stopCount)
	{
		const int16_t sample = Bytes::getLE16(src + i);
		i += 2;

		// If "sample" is positive, then "sample" literal words follow. Otherwise,
		// repeat the next word "sample" times.
		if (sample > 0)
		{
			for (int16_t j = 0; j < sample; j++)
			{
				const uint16_t value = Bytes::getLE16(src + i);
				i += 2;

				out[o * 2] = value & 0x00FF;
				out[(o * 2) + 1] = (value & 0xFF00) >> 8;
				o++;
			}
		}
		else
		{
			const uint16_t value = Bytes::getLE16(src + i);
			i += 2;

			const uint16_t count = -sample;

			for (uint16_t j = 0; j < count; j++)
			{
				out[o * 2] = value & 0x00FF;
				out[(o * 2) + 1] = (value & 0xFF00) >> 8;
				o++;
			}
		}
	}
}
