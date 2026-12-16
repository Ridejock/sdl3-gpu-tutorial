// Palette.frag.hlsl
// The sprite is an R8 index texture. The palette is a tiny RGBA texture,
// one texel per color, one row per palette.
// SDL GPU rule: fragment textures and samplers live in (t[n]/s[n], space2),
// fragment uniform buffers live in (b[n], space3).
Texture2D<float4> Indexes : register(t0, space2);
SamplerState IndexSampler : register(s0, space2);
Texture2D<float4> Palette : register(t1, space2);
SamplerState PaletteSampler : register(s1, space2);

cbuffer PaletteChoice : register(b0, space3)
{
    float PaletteRow; // which row of the palette texture this draw uses
    float Pad0;       // three floats, not a float3: a float3 would start at offset 4
    float Pad1;
    float Pad2;
};

float4 main(float2 texCoord : TEXCOORD0) : SV_Target0
{
    // An R8_UNORM texel holding the byte n reads back as n / 255.
    float index = round(Indexes.Sample(IndexSampler, texCoord).r * 255.0);

    uint width, height;
    Palette.GetDimensions(width, height);
    float2 uv = float2((index + 0.5) / width, (PaletteRow + 0.5) / height);
    return Palette.Sample(PaletteSampler, uv);
}
