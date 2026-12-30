// Bracelet coordinates in wrist units, shared by all three layers.
// c0..c8 are reserved by the main and temporal pipelines.
float4 dialX : register(c9);
float4 dialY : register(c10);
float4 effects : register(c11); // raster amplitude, phase, wave radius, strength
float4 waveColor : register(c12);

float2 dialCoords(float3 p) {
    return float2(dot(dialX,float4(p,1)),dot(dialY,float4(p,1)));
}

float luminousMask(float2 uv, float4 shape, float2 dx, float2 dy) {
    if (shape.x < -2.5) {
        // A narrow annulus with a faint inward tail, bounded by a strip.
        float d = length(uv)-shape.y;
        float w = max(length(dx),length(dy));
        float trail = saturate(1-abs(d+.044)*9);
        return saturate(.86*coverage(d,.014,w)+.28*trail*trail);
    }
    float2 px = sqrt(dx*dx+dy*dy);
    float2 dist = float2(max(0,abs(uv.x)-(shape.y-1)),uv.y);
    float square = coverage(uv.x,shape.y,px.x)*coverage(uv.y,1,px.y);
    float radius = length(dist);
    float core = lerp(square,coverage(radius,1,max(px.x,px.y)),shape.z);
    float glow = saturate(1-radius/3.5);
    return saturate(core+.36*glow*glow);
}

float waveLight(float2 dial) {
    float d = saturate(1-abs(length(dial)-effects.z)*3.7);
    return d*d*effects.w;
}

// Arcs encode their end angle in w. Only sprites use negative softness
// to attenuate the raster (readouts) or opt out of lighting (tips).
float rasterWeight(float4 shape) {
    return shape.x>0 ? 1 : saturate(1+shape.w);
}

float3 illuminate(float3 rgb, float2 dial, float4 shape) {
    // Fade each octave before it can alias. A small projected dial uses
    // the coarser grid. At grazing incidence the raster disappears.
    float slope = length(float2(ddx(dial.y),ddy(dial.y)));
    float weight=rasterWeight(shape);
    [branch] if (shape.x >= -1 && weight>.01 && max(rgb.r,max(rgb.g,rgb.b))>.1) {
        [branch] if (effects.x>0) {
            float blend = saturate(2.25-slope*76);
            float2 bands = cos(6.2831853*(dial.y*float2(7,14)+effects.y));
            float darken = .5+.5*lerp(bands.x,bands.y,blend);
            rgb *= 1-effects.x*weight*darken*saturate(2.25-slope*38);
        }
        [branch] if (effects.w>0) {
            float light = waveLight(dial);
            rgb = saturate(rgb*(1+.19*light)+waveColor.rgb*light);
        }
    }
    return rgb;
}
