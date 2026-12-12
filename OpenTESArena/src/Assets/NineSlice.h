#pragma once

#include <array>

namespace TextureUtils
{
	// Tiles are in row-major order. Draw the borders last to cover partial repeats of the body.
	template<typename Tile, typename DrawTile>
	constexpr void draw9SlicedTiles(const std::array<Tile, 9> &tiles, int width, int height, DrawTile drawTile)
	{
		const auto &[topLeft, top, topRight, left, body, right, bottomLeft, bottom, bottomRight] = tiles;

		for (int y = topLeft.getHeight(); y < height - topRight.getHeight(); y += body.getHeight())
		{
			for (int x = topLeft.getWidth(); x < width - topRight.getWidth(); x += body.getWidth())
			{
				drawTile(body, x, y);
			}
		}

		for (int y = topLeft.getHeight(); y < height - bottomLeft.getHeight(); y += left.getHeight())
		{
			drawTile(left, 0, y);
			drawTile(right, width - right.getWidth(), y);
		}

		for (int x = topLeft.getWidth(); x < width - topRight.getWidth(); x += top.getWidth())
		{
			drawTile(top, x, 0);
			drawTile(bottom, x, height - bottom.getHeight());
		}

		drawTile(topLeft, 0, 0);
		drawTile(topRight, width - topRight.getWidth(), 0);
		drawTile(bottomLeft, 0, height - bottomLeft.getHeight());
		drawTile(bottomRight, width - bottomRight.getWidth(), height - bottomRight.getHeight());
	}
}
