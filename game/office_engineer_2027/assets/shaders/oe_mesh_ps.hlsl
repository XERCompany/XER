// Office Engineer 2027 — base mesh pixel shader.

Texture2D baseColorTexture : register(t0);
SamplerState linearSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
};

float4 main(PSInput input) : SV_TARGET
{
    const float3 keyLightDirection = normalize(float3(-0.35, 0.8, 0.45));
    const float diffuse = saturate(dot(normalize(input.normal), keyLightDirection));
    const float ambient = 0.28;
    float4 baseColor = baseColorTexture.Sample(linearSampler, input.uv);
    return float4(baseColor.rgb * (ambient + diffuse * 0.72), baseColor.a);
}
