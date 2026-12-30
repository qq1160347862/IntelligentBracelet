#pragma once
#include "geometry.h"
#include <array>

namespace ib::holo {
// Follow the existing dial instead of starting a second animation clock.
// A reversal (including an interrupted lift) retraces the same transforms.
struct Reveal {
    float outer=1, bars=1, divider=1, status=1, ammo=1;
    static Reveal sample(const Frame& f,bool quality) {
        if(!quality || !f.settings.panelReveal || !f.checking || f.revealPhase>=1)
            return {};
        const float t=f.revealPhase;
        const float upper=ease((t-.53f)/.41f);
        return {ease(t/.50f),ease((t-.24f)/.53f),ease((t-.48f)/.36f),
                upper,f.settings.status?ease((t-.59f)/.41f):upper};
    }
    // Pin the two blocks to the same seam. Uniform scaling keeps the glyph
    // aspect ratios intact, even when a legacy INI scales only the ammo row.
    static Plane unfold(Plane p,float amount,float x,float y,bool line=false) {
        if(amount>=1) return p;
        const float k=line?.24f+.76f*amount:.76f+.24f*amount;
        p.o=p.at(line?0:x*(1-k),y*(1-k));
        if(!line) p.x=p.x*k;
        p.y=p.y*k;
        return p;
    }
};

// One fixed slot per trail. Prefixes are distributed around the whole dial,
// so changing density never teleports the particles that remain on screen.
constexpr int orbits=96, motes=48, transfers=24, limit=orbits+motes+transfers;
static_assert(limit<=256);
constexpr float tau=rad*360.f;
constexpr float particle=-2.f,wave=-3.f;
struct Seed {
    float angle, phase, speed, radius, height, size, light;
};
constexpr auto seeds() {
    std::array<Seed,limit> a{};
    unsigned rng=0x25316728u;
    auto value=[&] {rng=1664525u*rng+1013904223u;return (rng>>8)*(1.f/16777216.f);};
    for(int i=0;i<limit;++i)
        a[i]={i*2.39996323f+(value()-.5f)*.19f,value(),.65f+.7f*value(),
              value(),value()*2-1,.72f+.58f*value(),.6f+.4f*value()};
    return a;
}
inline constexpr auto pool=seeds();

// Conservative camera-space bounds of the actual panel, including its custom
// shift, tilt, zoom and ammo-only settings. Compute once, never read back depth.
struct Exclusion {
    float left=1e9f,top=1e9f,right=-1e9f,bottom=-1e9f;
    void box(const View& view,const Plane& p,float x0,float y0,float x1,float y1) {
        for(float x:{x0,x1}) for(float y:{y0,y1}) {
            Vec q=p.at(x,y)-view.eye;
            float z=q.dot(view.forward);
            if(z<=.01f) continue;
            float u=q.dot(view.right)/z,v=q.dot(view.up)/z;
            left=std::min(left,u); top=std::min(top,v);
            right=std::max(right,u); bottom=std::max(bottom,v);
        }
    }
    float visibility(const View& view,Vec pos,float pad) const {
        Vec q=pos-view.eye;
        float z=q.dot(view.forward);
        if(z<=.01f) return 0;
        float x=q.dot(view.right),y=q.dot(view.up);
        float dx=std::max(left*z-x,x-right*z),dy=std::max(top*z-y,y-bottom*z);
        return ease((std::max(dx,dy)-pad)/(2*pad));
    }
};

template<class Emit>
void field(const Frame& f,const Plane& p,float edge,const Exclusion& panel,Emit emit) {
    const auto& s=f.settings;
    if(!s.particlesVisible()) return;
    const auto& fx=f.fx;
    const auto& view=f.view;
    float scale=std::sqrt(p.x.len2());
    Vec normal=p.facing(view.eye)*(s.layered?scale:0);
    float focus=fx.focus;
    float density=s.particleDensity*(.34f+.66f*focus);
    float brightness=s.particleBrightness*(.72f+.28f*focus);
    float unit=.021f*scale*s.particleSize;
    const auto& base=s.particleColor;
    const DWORD original=D3DCOLOR_ARGB(0,base.r,base.g,base.b);
    const float alphaLimit=base.a*fx.decoration;
    auto group=[&](int first,int count) {
        float budget=count*.5f*density;
        for(int i=0;i<count && i<budget;++i) {
            const int id=first+i;
            const Seed& a=pool[id];
            bool transfer=first==orbits+motes,drift=first==orbits;
            // Only transfer paths wrap across the panel edge. Fade both ends
            // and change the history tag when a slot starts a new traversal.
            unsigned generation=0;
            float r=edge+.10f+.53f*a.radius;
            float z=a.height*.30f;
            float alpha=a.light*sat(budget-i);
            float direction=i%4==0?-1.f:1.f;
            double angle=a.angle+direction*fx.time*a.speed*(drift?.12:.34);
            if(transfer) {
                double cycle=fx.time*.62*a.speed+a.phase;
                generation=unsigned(cycle)&65535u;
                float t=float(cycle-std::floor(cycle));
                alpha*=ease(t*6)*ease((1-t)*5);
                r=edge+.32f-1.12f*t;
                z=.64f*t-.23f;
                angle+=.19f*t;
            } else if(drift) {
                float fall=float(std::sin(fx.time*.91*a.speed+tau*a.phase));
                r+=.12f+.46f*a.radius+.09f*fall;
                z=.75f*a.height+.42f*fall;
                alpha*=.65f+.22f*fall;
            } else {
                z+=.16f*float(std::sin(angle*2+tau*a.phase));
            }
            bool dash=!drift && (transfer || i%3==0);
            float x=float(std::cos(angle)),y=float(std::sin(angle));
            Vec center=p.at(x*r,y*r)+normal*z;
            float size=unit*a.size*(drift?.81f:1.f);
            float length=dash?(transfer?2.6f:2.15f):1;
            alpha*=panel.visibility(view,center,size*(length+2));
            int opacity=int(alphaLimit*sat(alpha*brightness));
            if(!opacity) continue;
            DWORD color=(DWORD(opacity)<<24) | original;
            Vec u=view.right,v=view.up;
            if(dash) {
                Vec tangent=transfer?p.x*x+p.y*y:p.y*x-p.x*y;
                float aX=tangent.dot(u),aY=tangent.dot(v);
                float n=aX*aX+aY*aY;
                if(n>.0001f) {
                    float k=1/std::sqrt(n);
                    u=(view.right*aX+view.up*aY)*k;
                    v=(view.up*aX-view.right*aY)*k;
                }
            }
            float tag=float(generation*256u+id);
            auto corner=[&](float a,float b)->Vertex {
                a*=length+2.6f; b*=3.6f;
                return {center+(u*a+v*b)*size,color,a,b,particle,length,drift?1.f:0.f,tag};
            };
            emit(corner(-1,-1),corner(1,-1),corner(1,1),corner(-1,1));
        }
    };
    group(0,orbits);
    group(orbits,motes);
    group(orbits+motes,transfers);
}
} // namespace ib::holo
