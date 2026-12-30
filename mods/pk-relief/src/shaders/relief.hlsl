// Relief (parallax occlusion mapping) for the blocks of the terrain.
//
// This is not a whole shader: the plugin compiles it (ps_4_0) and inserts it at the start of the game's own
// terrain shader, which then reads the color, the normal map and the specular map at "place.xy".
// Where there is no relief nothing changes: the game's instructions run as they are.
// Save this file while the game runs to see the change. Keep one single "return", at the end.
//
// Rules of the insertion: constants only in b0 (the game's) and b10, textures t12 and t13, sampler s12, no arrays.

cbuffer Game : register(b0)
{
    float4 game[8];          // [4].xyz = camera
};
cbuffer Relief : register(b10)
{
    float4 general;          // strength, distance where the relief starts to fade, distance where it is gone, 1 = relief on
    float4 quality;          // fewest layers, most layers, refinement steps, width of the atlas in pixels
    float4 view;             // x: 0 = normal, 1 = height, 2 = blocks with relief in red, 3 = number of the texture (for the plugin)
};
Texture2D<float> heightMap : register(t12);     // same places as the game's atlas. 1 = surface of the block, 0 = bottom
Texture2D<float4> places : register(t13);       // for each cell of 128 pixels of the atlas. Rows 0-31: left, top, width of its texture.
                                                // Rows 32-63: depth in blocks, blocks per texture, number
SamplerState smooth : register(s12);

struct Result
{
    float4 place : SV_Target0;   // xy: where to read the textures. z: 1 = use it
    float4 slope : SV_Target1;   // change of the original position per pixel, for the choice of the mip
    float4 debug : SV_Target2;   // color shown instead of the picture when w = 1
};

// The world direction of a texture axis: blocks are aligned with the world, so the nearest axis is the exact one.
float3 Axis(float3 v)
{
    const float3 a = abs(v);
    const float m = max(a.x, max(a.y, a.z));
    return a.x == m ? float3(sign(v.x), 0, 0) : a.y == m ? float3(0, sign(v.y), 0) : float3(0, 0, sign(v.z));
}

Result main(float4 screen : SV_Position, float4 world : TEXCOORD0, float4 uv : TEXCOORD1)
{
    Result r;
    r.place = float4(uv.xy, 0, 0);
    r.slope = float4(ddx(uv.xy), ddy(uv.xy));
    r.debug = 0;
    const float3 worldX = ddx(world.xyz), worldY = ddy(world.xyz);

    const int2 cell = clamp((int2)floor(uv.xy * 32), 0, 31);
    const float4 rect = places.Load(int3(cell, 0));                     // left, top, width in the atlas (width 0 = unknown texture)
    const float4 kind = places.Load(int3(cell + int2(0, 32), 0));       // depth, blocks per texture, number
    const float3 look = world.xyz - game[4].xyz;
    const float distance = length(look);
    const float fade = saturate((general.z - distance) / max(general.z - general.y, 0.01));
    const float depth = kind.x * general.x * general.w * fade;

    [branch] if (rect.z > 0 && (depth > 0 || view.x > 0))
    {
        const float2 start = (uv.xy - rect.xy) / rect.z;                // 0 to 1 inside the texture

        // Directions of the texture in the world, found from the picture itself.
        const float turn = sign(r.slope.x * r.slope.w - r.slope.y * r.slope.z);
        const float3 alongU = (worldX * r.slope.w - worldY * r.slope.y) * turn;
        const float3 alongV = (worldY * r.slope.x - worldX * r.slope.z) * turn;
        const float3 u = Axis(alongU), v = Axis(alongV);

        // The look direction in the texture: x and y along the face, z into it.
        const float facing = max(abs(dot(look, cross(u, v))) / distance, 0.18);     // limit: grazing views would smear
        const float2 side = float2(dot(look, u), dot(look, v)) / (distance * facing);
        const float2 travel = side * (depth / kind.y);                              // from the surface to the bottom

        const float2 dx = r.slope.xy, dy = r.slope.zw;
        const float mip = clamp(0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-12)) + log2(quality.w), 0, 4);

        float2 at = start;
        [branch] if (depth > 0)
        {
            // Enough layers for the length of the way, in pixels of the height map. Fewer where the picture is small.
            const float way = length(travel) * rect.z * quality.w * exp2(-mip);
            const float layers = ceil(clamp(way * 0.7 + 5, quality.x, quality.y));
            const float down = 1 / layers;
            float height = heightMap.SampleLevel(smooth, rect.xy + frac(start) * rect.z, mip), deep = 0;
            // Go down layer by layer until the ray is under the surface...
            [loop] for (float i = 0; i < layers; ++i)
            {
                if (deep >= 1 - height) break;
                deep += down;
                height = heightMap.SampleLevel(smooth, rect.xy + frac(start + travel * deep) * rect.z, mip);
            }
            // ...then cut the last layer in two again and again to find the exact place.
            float above = max(deep - down, 0), below = deep;
            [loop] for (float k = 0; k < quality.z; ++k)
            {
                const float middle = (above + below) * 0.5;
                height = heightMap.SampleLevel(smooth, rect.xy + frac(start + travel * middle) * rect.z, mip);
                if (middle >= 1 - height) below = middle; else above = middle;
            }
            at = start + travel * below;
            // The texture repeats: past an edge, come back by the other side. Never into its neighbors in the atlas.
            r.place = float4(rect.xy + frac(at) * rect.z, 1, 0);
        }

        if (view.x == 1)
        {
            const float height = kind.x > 0 ? heightMap.SampleLevel(smooth, rect.xy + frac(at) * rect.z, mip) : 0.35;
            r.debug = float4(height, height, height, 1);
            // Check of the scale: the texture must cover the expected number of blocks. Purple = the game uses another size.
            const float size = length(alongU) / max(abs(r.slope.x * r.slope.w - r.slope.y * r.slope.z), 1e-12) * rect.z;
            if (abs(size / kind.y - 1) > 0.3) r.debug.rgb = float3(0.8, 0, 0.9);
        }
        else if (view.x == 2)
            r.debug = float4((kind.x > 0 ? float3(0.95, 0.04, 0.04) : float3(0.1, 0.2, 0.9)) * (0.65 + 0.35 * abs(cross(u, v).y)), 1);
        else if (view.x == 3)
            r.debug = float4(kind.z, kind.x, 0, 1);
    }
    return r;
}
