// Optional outputs share the exact analytic and SDF coverage of wrist.hlsl.
// They never replace the colour shader or write to its render target.
#include "wrist.hlsl"
row_major float4x4 previousView : register(c4);
float4 outputParams : register(c8); // reactive weight select, NDC to target UV

struct Temporal {
    float4 position : POSITION;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float4 shape : TEXCOORD1;
    float3 current : TEXCOORD2;
    float3 prior : TEXCOORD3;
    float2 dial : TEXCOORD4;
};
Temporal TrackVS(float3 p : POSITION, float4 color : COLOR0, float2 uv : TEXCOORD0,
                 float4 shape : TEXCOORD1, float4 history : TEXCOORD2) {
    Temporal result;
    result.position = mul(viewProjection, float4(p,1));
    result.current = result.position.xyw;
    result.prior = history.w < 0 ? result.current : mul(previousView,float4(history.xyz,1)).xyw;
    result.dial = dialCoords(p);
    result.color = float4(abs(history.w),max(color.r,max(color.g,color.b)),0,color.a);
    result.uv = uv;
    result.shape = shape;
    return result;
}
float outputAlpha(float4 color, float2 uv, inout float4 shape) {
    float px=max(.001,max(length(ddx(uv)),length(ddy(uv))));
    [branch] if(shape.x < -11.5) {
        float a=teamInk(color,uv,shape,px).a;
        shape=teamLighting(shape);
        return a;
    }
    return color.a*wristAlpha(uv,shape);
}
float4 MaskPS(float4 color : COLOR0, float2 uv : TEXCOORD0, float4 shape : TEXCOORD1,
              float2 dial : TEXCOORD4) : COLOR {
    float a = outputAlpha(color,uv,shape);
    float weight = color.r;
    float raster=rasterWeight(shape);
    if (outputParams.x && shape.x>=-1 && color.g>.1 && raster>.01)
        weight = max(weight,saturate(.125+effects.x*raster+waveLight(dial)*.8));
    return float4(1,0,0,a*lerp(1,weight,outputParams.x));
}
float4 MotionPS(float4 color : COLOR0, float2 uv : TEXCOORD0, float4 shape : TEXCOORD1,
                float3 current : TEXCOORD2, float3 prior : TEXCOORD3) : COLOR {
    float a = outputAlpha(color,uv,shape);
    clip(a-1.0/255.0);
    float2 velocity = (prior.xy/max(prior.z,1e-5) - current.xy/max(current.z,1e-5)) * outputParams.yz;
    // Disocclusions have no usable history.
    bool valid = prior.z > 1e-5 && current.z > 1e-5 && all(abs(prior.xy) <= prior.z);
    return float4(valid ? velocity : float2(0,0),0,1);
}
