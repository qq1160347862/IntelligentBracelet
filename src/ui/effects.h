#pragma once
#include "panels.h"

namespace ib::ui {
inline void drawHologram(Canvas& c,HologramInputs& inputs,const holo::Reveal& reveal,
                         const Frame& f,const Plane& ring,const Plane& label,bool visible) {
    const auto& s=f.settings;
    auto& basis=inputs.basis;
    auto& effects=inputs.effects;
    auto axis=[&](float* out,Vec v) {
        v=v*(1.f/std::max(1e-12f,v.len2()));
        out[0]=v.x;out[1]=v.y;out[2]=v.z;out[3]=-v.dot(ring.o);
    };
    axis(basis[0],ring.x); axis(basis[1],ring.y);
    // Multiples of the original 4.9% raster used for the difference preview.
    effects[0]=s.scanlines?sat(s.scanlineStrength*.049f):0;
    effects[1]=f.fx.lines;
    effects[2]=f.fx.radius();
    effects[3]=visible && s.scanWave?f.fx.strength():0;
    effects[4]=.075f; effects[5]=.14f; effects[6]=.16f;
    if(!visible) return;
    // Draw under the original dial in its own depth-tested 3D space.
    // The wave lights the centre first. Only the perimeter gets a halo.
    const unsigned start=c.mark();
    float radius=effects[2];
    auto opacity=effects[3]*ease((radius-1.52f)*2.6f)*f.fx.decoration;
    if(opacity>.02f) {
        DWORD color=tint(Rgba{173,237,255,112},opacity);
        Vertex a{},b{};
        for(int i=0;i<=48;i++) {
            float angle=holo::tau*(i%48)/48;
            float x=std::cos(angle),y=std::sin(angle);
            auto edge=[&](float r)->Vertex {
                return {ring.at(x*r,y*r),color,x*r,y*r,holo::wave,radius};
            };
            auto inner=edge(radius-.17f),outer=edge(radius+.13f);
            if(i) c.quad(a,b,outer,inner);
            a=inner;b=outer;
        }
    }
    if(s.particlesVisible()) {
        holo::Exclusion reserved;
        if(s.details.scale>0 && (!f.checking || f.detail>0)) {
            if(f.checking && s.status) {
                Plane p=label;
                p.scale(.014f*f.scale);
                reserved.box(f.view,p,-122,-128,52,-22);
            }
            if(s.ammo && s.ammoScale>0) {
                Plane p=ammoPlane(label,f);
                if(f.checking && s.status)
                    p.o=p.at(0,c.box(Part::Throwable).y*(1-s.ammoScale));
                p.scale(s.ammoScale);
                reserved.box(f.view,p,-158,-30,f.checking?18.f:52.f,106);
            }
        }
        if(s.details.scale>0 && f.checking && f.team>0) {
            Plane cards=rosterPlane(label,f,f.team*reveal.status);
            reserved.box(f.view,cards,-96,-97,98,77);
        }
        holo::field(f,ring,c.box(Part::Permanent).w*.0005f,reserved,
                    [&](Vertex a,Vertex b,Vertex third,Vertex d){c.quad(a,b,third,d);});
    }
    if(c.mark()!=start) c.surface(SurfacePart::Effects,ring,start);
}
} // namespace ib::ui
