// Opaque and cutout materials can bind a square, repeating light map in the second texture slot.
// Its palette row samples span 128 world units in X/Z, aligned with the scene's floating origin.
layout(set = 3, binding = 1) uniform usampler2D lightMapSampler;

uint getSurfaceLightLevel(vec3 point, float meshLightPercent, uvec2 framebufferDims)
{
    ivec2 size = textureSize(lightMapSampler, 0);
    if (size.x == 1)
    {
        if (lightingMode.isPerPixel != 0)
            return getLightLevel(point, meshLightPercent, framebufferDims);
        int rows = textureSize(lightTableSampler, 0).y;
        return uint(rows - 1 - clamp(int(meshLightPercent * rows), 0, rows - 1));
    }

    vec2 grid = point.xz * (vec2(size) / 128.0);
    ivec2 base = ivec2(floor(grid));
    ivec2 mask = size - 1;
    vec2 f = fract(grid);
    float a = texelFetch(lightMapSampler, base & mask, 0).r;
    float b = texelFetch(lightMapSampler, (base + ivec2(1, 0)) & mask, 0).r;
    float c = texelFetch(lightMapSampler, (base + ivec2(0, 1)) & mask, 0).r;
    float d = texelFetch(lightMapSampler, (base + ivec2(1, 1)) & mask, 0).r;
    float shade = mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
    int parity = (int(gl_FragCoord.x) ^ int(gl_FragCoord.y)) & 1;
    return uint(shade + 0.5 * float(parity));
}
