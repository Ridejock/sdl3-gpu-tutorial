// Color.frag.hlsl - step 4 only: draw an RGBA texture as it is.
// SDL GPU rule: fragment textures and samplers live in (t[n]/s[n], space2).
Texture2D<float4> Colors : register(t0, space2);
SamplerState ColorSampler : register(s0, space2);

float4 main(float2 texCoord : TEXCOORD0) : SV_Target0
{
    return Colors.Sample(ColorSampler, texCoord);
}
