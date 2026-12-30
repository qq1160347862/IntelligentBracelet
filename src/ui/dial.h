#pragma once
#include "canvas.h"
#include <array>

namespace ib::ui {
inline void decoration(Canvas& c,Plane p,float angle,DWORD color) {
    p.turn(angle-120);
    c.surface(SurfacePart::Ornament,p);
    float outer=c.box(Part::Ornament).w*.0005f;
    // Reproject the source's two fine circular details onto a narrow
    // annulus. Stay within its own 352x352 UV bounds on both atlases.
    // Only the plane and radius change. Cache the original sample
    // directions once, including the exact UV seam at zero degrees.
    struct Direction { float x,y; };
    static const auto directions=[] {
        std::array<Direction,Canvas::resolution> table{};
        for(int i=0;i<Canvas::resolution;++i) {
            const float t=i*(360*rad/Canvas::resolution);
            table[i]={std::cos(t),std::sin(t)};
        }
        return table;
    }();
    Vertex a{},b{};
    for(int i=0;i<=Canvas::resolution;++i) {
        const auto& dir=directions[i%Canvas::resolution];
        const float x=dir.x,y=dir.y;
        auto edge=[&](float r) {
            float target=outer-(187-r)*.0061f;
            return c.symbol(p.at(x*target,y*target),tex_circle,.5f+x*r/352,.5f+y*r/352,color);
        };
        auto inner=edge(137),outerEdge=edge(176);
        if(i) c.quad(a,b,outerEdge,inner);
        a=inner; b=outerEdge;
    }
}

inline void drawOuter(Canvas& c,Plane base,const Frame& f,float angle,Rgba hp,float amount) {
    const auto& s=f.settings;
    const auto& v=f.view;
    const unsigned first=c.mark();
    const float idle=c.quality?f.fx.decoration:1.f;
    const float opacity=s.layered?.35f:.43f;
    decoration(c,base,angle,tint(hp,opacity*idle));
    if(f.checking && s.compass) {
        if(s.layered) base.scale(1.055f);
        base.turn(std::atan2(v.forward.y,v.forward.x)/rad-180);
        c.surface(SurfacePart::Compass,base);
        const Box b=c.box(Part::Compass);
        c.rect(base,tex_compass,b.x*.001f,b.y*.001f,b.w*.001f,b.h*.001f,tint(hp,s.layered?.72f:.88f));
    }
    c.fade(first,amount);
}

inline void drawVitals(Canvas& c,const Plane& ring,const Frame& f,float angle,Rgba hp,
                       float fraction,bool reverse,float amount) {
    const auto& s=f.settings;
    const auto& v=f.view;
    const unsigned first=c.mark();
    constexpr float thin=.098f,thick=.280f;
    const float tempR=c.box(Part::Temporary).w*.0005f-thin;
    const float hpR=c.box(Part::Permanent).w*.0005f-thick;
    const float tempSpan=360*sat(f.temporary/std::max(1,f.player.maxHealth));
    c.surface(SurfacePart::Temporary,ring);
    if(tempSpan<360 || s.temp.a<255)
        c.arc(ring,tempR,thin,0,360,tint({0,0,0,s.temp.a},.58f));
    c.arc(ring,tempR,thin,0,tempSpan,tint(s.temp));
    if(c.tracked()) {
        Plane rotating=ring;
        rotating.turn(angle);
        c.surface(SurfacePart::Health,rotating);
    }
    for(int i=0;i<2;++i) {
        float start=angle+180*i-(reverse?10:0);
        float span=reverse?140.f:125.f;
        float portion=sat(fraction*2-i);
        if(portion<1 || hp.a<255)
            c.arc(ring,hpR,thick,start,span,tint({0,0,0,hp.a},.58f));
        c.arc(ring,hpR,thick,start,portion*span,tint(hp));
    }
    const Box b=c.box(Part::Arrow);
    Sprite tip=tex_arrow;
    tip.t=(tip.v+tip.t)*.5f;
    tip.qt=(tip.qv+tip.qt)*.5f;
    for(int i=0;i<2;++i) {
        Plane arrow=ring;
        arrow.turn(angle-120.f+180.f*i);
        c.rect(arrow,tip,b.x*.001f,b.y*.001f,b.w*.001f,b.h*.001f,tint(hp));
    }
    c.fade(first,amount);
    if(c.quality && s.layered)
        c.castShadow(first,(v.right*.035f-v.up*.070f)*std::sqrt(ring.x.len2()));
}
} // namespace ib::ui
