// Fallback full-screen upscale pass. DLSS 5 replaces this path when the
// licensed NVIDIA NGX SDK/runtime is detected; this shader keeps the game
// functional on systems without NVIDIA upscaling.

Texture2D inputColor : register(t0);
SamplerState linearSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

float4 main(PSInput input) : SV_TARGET
{
    return inputColor.Sample(linearSampler, input.uv);
}
