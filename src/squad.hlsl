// Analytic cards. UV here is the offset from the card/portrait centre
// in dial units, including when a row is partially scrolled out of view.
float inside(float distance, float pixel) {
    return saturate(.5-distance/pixel);
}

float4 roundedCard(float4 color, float2 local, float4 shape, float pixel) {
    float2 corner=abs(local)-shape.yz+shape.w;
    float dist=length(max(corner,0))+min(0,max(corner.x,corner.y))-shape.w;
    float top=saturate(.5-.5*local.y/shape.z);
    float rim=saturate(1.25+dist/pixel);
    float transmission=.80+.32*top+rim*(.50+.55*top);
    return float4(color.rgb,color.a*transmission*inside(dist,pixel));
}

// Antialiased clockwise coverage from twelve o'clock. The seam disappears
// entirely for a full ring. Both spans share the EXACT same end sample.
float progressMask(float phase, float amount, float pixel) {
    float x=abs(frac(phase-.5*amount+.5)-.5);
    float mask=inside((x-.5*amount)*124.09,pixel);
    return amount>=.99999?1:amount<=.00001?0:mask;
}

float4 portraitCard(float4 color,float2 v,float4 shape,float pixel) {
    // D3D9 interpolates the packed index across the triangle. Round to a
    // whole slot before frac/floor so column zero never wraps to the edge.
    float slot=floor(-shape.x-19.5);
    float2 tile=slot<8?float2(slot*.125,0):float2(.5,.5);
    const float faceDiameter=32.5;
    // Keep the bilinear footprint inside this tile even at mip 2.
    // Neighbouring rows can change independently when the player scrolls.
    float2 localUV=clamp(.5+v/faceDiameter,.016,.984)*float2(.125,.25);
    float2 faceUV=tile+localUV;
    float level=clamp(log2(128.0*pixel/faceDiameter),0,2);
    float3 face=tex2Dlod(portraits,float4(faceUV,0,level)).rgb;
    float r=length(v);
    float status=shape.w;
    [branch] if(status!=0) {
        // Immutable masks keep mod portraits independent of life-state changes.
        bool dead=status<0;
        float2 iconUV=localUV+float2(736./1024.,dead?.75:.5);
        float mark=tex2Dlod(portraits,float4(iconUV,0,level)).a;
        face=dead ? face*.24+float3(.03,.04,.052)
                  : lerp(face,float3(.43,.014,.032),.12+.7*status);
        face=lerp(face,dead?float3(.97,.98,1):float3(1,.99,.97),mark*abs(status));
    }
    float phase=frac(atan2(v.x, -v.y+1e-5)*.159154943+1);
    float hp=progressMask(phase,shape.y,pixel);
    float total=progressMask(phase,shape.y+shape.z,pixel);
    float3 track=float3(.20,.24,.28);
    float3 temp=status>0?float3(1,.17,.18):float3(1,1,1);
    float3 ring=track*(1-total)+color.rgb*hp+temp*max(0,total-hp);
    // Independent, antialiased circular cutouts. The space between the
    // portrait and the ring shows the actual moving panel beneath it.
    float faceMask=inside(r-15.75,pixel);
    float ringMask=inside(r-21.30,pixel)-inside(r-18.45,pixel);
    float alpha=faceMask+ringMask;
    return float4((face*faceMask+ring*ringMask)/max(alpha,.0001),color.a*alpha);
}

float4 teamInk(float4 color,float2 uv,float4 shape,float pixel) {
    [branch] if(shape.x < -19.5) return portraitCard(color,uv,shape,pixel);
    [branch] if(shape.x < -13.5)
        return float4(color.rgb,color.a*tex2Dlod(portraits,float4(uv,0,log2(pixel*512))).a);
    return roundedCard(color,uv,shape,pixel);
}
float4 teamLighting(float4 shape) {
    return float4(0,0,0,shape.x < -13.5 ? -.65 : -.86);
}
