// Shader model 3. The geometry is a conservative cover, not the edge of
// the visible arc. Evaluate the edge in its own plane after interpolation.
row_major float4x4 viewProjection : register(c0);
sampler2D portraits : register(s2);
#include "squad.hlsl"
sampler2D symbols : register(s0);
sampler2D miniatures : register(s1);

struct Varying {
    float4 position : POSITION;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float4 shape : TEXCOORD1;
    float2 dial : TEXCOORD4;
};

float coverage(float distance, float halfWidth, float footprint);
#include "hologram.hlsl"

Varying VS(float3 p : POSITION, float4 color : COLOR0, float2 uv : TEXCOORD0, float4 shape : TEXCOORD1) {
    Varying result;
    result.position = mul(viewProjection, float4(p,1));
    result.color = color;
    result.uv = uv;
    result.shape = shape;
    result.dial = dialCoords(p);
    return result;
}

float coverage(float distance, float halfWidth, float footprint) {
    float px = max(footprint, 1e-6);
    return min(saturate(.5 + (halfWidth - abs(distance)) / px), 2 * halfWidth / px);
}
float sampleMask(float2 uv, float slope) {
    return saturate(.5 + (tex2Dlod(symbols, float4(uv,0,0)).a - .5) * slope);
}

float wristAlpha(float2 uv, float4 shape) {
    float2 dx = ddx(uv), dy = ddy(uv);
    float2 mx = ddx(shape.yz), my = ddy(shape.yz);
    float alpha;
    [branch] if (shape.x > 0) {
        float r = length(uv);
        float blur = shape.x>4 ? .145 : 0;
        if (shape.x>4) shape.x -= 4;
        float2 normal = uv / max(1e-6,r);
        float footprint = length(float2(dot(normal,dx),dot(normal,dy))) + blur;
        alpha = coverage(r - shape.x, shape.y, footprint);
        // The +X axis bisects the sweep. The same two half rays also
        // describe sweeps larger than 180 degrees, including temporary HP.
        if (shape.z > -1.5) {
            float2 n = float2(shape.w, uv.y >= 0 ? -shape.z : shape.z);
            float width = length(float2(dot(n,dx),dot(n,dy))) + blur;
            alpha *= saturate(.5 + dot(n,uv) / max(width,1e-6));
        }
    } else if (shape.x < -1.5) {
        alpha = luminousMask(uv,shape,dx,dy);
    } else if (shape.x < 0) {
        float2 footprint = sqrt(dx*dx + dy*dy);
        alpha = coverage(uv.x,shape.y,footprint.x) * coverage(uv.y,shape.z,footprint.y);
    } else {
        // Four samples across a screen pixel, each reconstructed from a
        // signed distance stored over +/-8 texels. Crossfade to the original
        // mip chain when a pixel spans more than the useful distance range.
        float size = 2048 * sqrt(max(dot(dx,dx), dot(dy,dy)));
        [branch] if (shape.w>1.5)
            return smoothstep(.08,.54,tex2Dlod(symbols,float4(uv,0,0)).a);
        float k = saturate((size - 8) / 8);
        alpha = 0;
        [branch] if (k < 1) {
            float slope = 16 / max(.25, .58 * size + 10*max(0,shape.w));
            float2 a = .25 * (dx + dy), b = .25 * (dx - dy);
            alpha = .25 * (sampleMask(uv+a,slope) + sampleMask(uv-a,slope)
                         + sampleMask(uv+b,slope) + sampleMask(uv-b,slope));
        }
        [branch] if (k > 0)
            alpha = lerp(alpha,tex2Dgrad(miniatures,shape.yz,mx,my).a,k);
    }
    return alpha;
}
float4 PS(float4 color : COLOR0, float2 uv : TEXCOORD0, float4 shape : TEXCOORD1,
          float2 dial : TEXCOORD4) : COLOR {
    float px=max(.001,max(length(ddx(uv)),length(ddy(uv))));
    float4 ink;
    // The custom shapes use w for data. Hand the light pass an equivalent
    // detail sprite instead, preserving both the radius and the rescue pulse.
    [branch] if (shape.x < -11.5) {
        ink=teamInk(color,uv,shape,px);
        shape=teamLighting(shape);
    } else {
        ink=float4(color.rgb,color.a*wristAlpha(uv,shape));
    }
    return float4(illuminate(ink.rgb,dial,shape),ink.a);
}
