#pragma once
#include "layout.h"
#include "outputs.h"
#include <algorithm>
#include <charconv>
#include <cstring>

namespace ib::ui {
struct Sprite {
    float u,v,s,t,w,h,left,top,advance;
    float qu,qv,qs,qt;
};
#include "atlas.inc"
// The three underlay zeroes must span the widest three-digit readout.
static_assert([] {
    if(charset[0]!='0') return false;
    for(int i=1;i<10;++i)
        if(charset[i]!='0'+i || glyphs[i].advance>glyphs[0].advance) return false;
    return true;
}());

inline DWORD tint(Rgba c,float intensity=1) {
    return D3DCOLOR_ARGB(int(c.a*sat(intensity)),c.r,c.g,c.b);
}
constexpr DWORD dim=0x96000000;
constexpr DWORD emblem=0x64000000;
constexpr DWORD red=0xffff3030;

// Single fixed-capacity packet shared by all planes and passes. Only the
// backend owns one of these. Components receive lightweight Canvas views.
struct HologramInputs {
    float basis[2][4]{},effects[8]{};
};
struct DrawList {
    DrawList()=default;
    DrawList(const DrawList&)=delete;
    DrawList& operator=(const DrawList&)=delete;
    static constexpr int resolution=256;
    // Full decoration, two temporary arcs, four <=140 degree sectors,
    // independent arrows, compass, text and alert sprites. Shader strips
    // use only 48 segments each, leaving room for their depth shadows.
    static constexpr unsigned capacity=6*(5*resolution+384+TipLayer::limit*66);
    Vertex vertices[capacity];
    unsigned used=0;
    HologramInputs hologram{};
};

// A view cannot change the layout, glitch state or output target of another
// layer. All views append to the same vertex range in painter's order.
class Canvas {
    DrawList& list;
    const Layout& panel;
    OutputGeometry* const tracking;
    const unsigned glitch;
    ShadowFilter shadowFilter;
    static constexpr unsigned capacity=DrawList::capacity;
public:
    static constexpr int resolution=DrawList::resolution;
    const bool quality;
    Canvas(DrawList& output,const Layout& boxes,bool shader,OutputGeometry* track,unsigned tear=0)
        : list(output),panel(boxes),tracking(track),glitch(tear),quality(shader) {}
    Canvas withTear(unsigned tear) const {return {list,panel,quality,tracking,tear};}
    unsigned mark() const {return list.used;}
    Box box(Part part) const {return panel[part];}
    bool tracked() const {return tracking!=nullptr;}
    void surface(SurfacePart part,const Plane& p,unsigned first) {
        if(tracking) tracking->start(part,p,first);
    }
    void surface(SurfacePart part,const Plane& p) {surface(part,p,mark());}
    void softenScanlines(unsigned first) {
        for(unsigned i=first;i<list.used;++i)
            if(list.vertices[i].shape>=-1) list.vertices[i].h=-.65f;
    }
    void protectText(unsigned first) {
        if(quality) for(unsigned i=first;i<list.used;++i) list.vertices[i].h=-1;
    }
    void quad(Vertex a,Vertex b,Vertex c,Vertex d) {
        if(list.used+6>capacity) return;
        list.vertices[list.used++]=a; list.vertices[list.used++]=b; list.vertices[list.used++]=c;
        list.vertices[list.used++]=c; list.vertices[list.used++]=d; list.vertices[list.used++]=a;
    }
    void skipShadowSince(unsigned first) {shadowFilter={first,mark()};}
    void castShadow(unsigned first,Vec delta,unsigned teamEnd=0) {
        // Insert a soft, displaced copy below the layer in the same draw.
        // Do not change the black tracks, 000 ghosts, dividers or emblems.
        unsigned end=list.used;
        for(unsigned i=first;i<end;i+=6) {
            const auto& v=list.vertices[i];
            if(!shadowFilter.casts(i,v)) continue;
            if(list.used+6>capacity) {
                if(tracking) tracking->invalid=true;
                return;
            }
            for(int j=0;j<6;++j) {
                Vertex copy=list.vertices[i+j];
                copy.p=copy.p+delta;
                copy.c=(((copy.c>>24)*(v.shape>0?3:2))/8)<<24;
                if(copy.shape>0) copy.shape+=4;
                else if(i<teamEnd && (v.c&0xffffff)>0x222222) {
                    // A short contact shadow keeps white glyphs readable
                    // on the pale wrist without darkening the whole card.
                    copy.p=list.vertices[i+j].p+delta*.32f;
                    copy.c=(((v.c>>24)*5)/8)<<24;
                    copy.h=2;
                } else copy.h=1;
                list.vertices[list.used++]=copy;
            }
        }
        if(tracking) tracking->shadows(first,end,list.vertices,delta,shadowFilter);
        std::rotate(list.vertices+first,list.vertices+end,list.vertices+list.used);
    }
    Vertex symbol(Vec p,const Sprite& s,float x,float y,DWORD color) const {
        float u=s.u+x*(s.s-s.u),v=s.v+y*(s.t-s.v);
        if(!quality) return {p,color,u,v};
        return {p,color,s.qu+x*(s.qs-s.qu),s.qv+y*(s.qt-s.qv),0,u,v};
    }
    // Slice only active detail frames in panel space, before projection and
    // shadow generation. Every glyph, icon and its underlay uses the same
    // horizontal bands. Keep the original UVs and SDF padding at each cut.
    template<class Draw> void bands(float top,float bottom,Draw strip) {
        if(!glitch) {strip(top,bottom,0); return;}
        constexpr float pitch=23.f;
        constexpr float phases[]={3,15,7,20}, offsets[]={1.55f,-2.25f,1.85f,-1.25f};
        const unsigned frame=(glitch-1)&3u;
        const float amount=glitch>4?3.4f:1.f;
        int i=int(std::floor((top-phases[frame])/pitch));
        float cursor=top;
        for(float row=i*pitch+phases[frame];row<bottom;row+=pitch,++i) {
            const float end=std::min(bottom,row+((i&1)?3.f:4.f));
            if(end<=cursor) continue;
            strip(cursor,row,0);
            strip(std::max(cursor,row),end,amount*((i&1)?offsets[frame]:-offsets[frame]));
            cursor=end;
        }
        strip(cursor,bottom,0);
    }
private:
    void tornRect(const Plane& p,const Sprite& s,float x,float y,float w,float h,DWORD color) {
        const bool bar=quality && &s==&solid;
        const float a=!quality?0:bar?3.f/w:3.f/(2048*(s.qs-s.qu));
        const float b=!quality?0:bar?3.f/h:3.f/(2048*(s.qt-s.qv));
        const float top=y-b*h, bottom=y+(1+b)*h;
        auto strip=[&](float from,float to,float shift) {
            if(to<=from) return;
            auto corner=[&](float u,float row)->Vertex {
                const Vec pos=p.at(x+w*u+shift,row);
                if(bar) return {pos,color,(u-.5f)*w,row-y-.5f*h,-1,.5f*w,.5f*h};
                return symbol(pos,s,u,(row-y)/h,color);
            };
            quad(corner(-a,from),corner(1+a,from),corner(1+a,to),corner(-a,to));
        };
        bands(top,bottom,strip);
    }
public:
    void rect(const Plane& p,const Sprite& s,float x,float y,float w,float h,DWORD color) {
        if(!(color>>24)) return;
        if(glitch) return tornRect(p,s,x,y,w,h,color);
        if(quality && &s==&solid) {
            auto corner=[&](float a,float b)->Vertex {
                float u=(w*.5f+3)*a,v=(h*.5f+3)*b;
                return {p.at(x+w*.5f+u,y+h*.5f+v),color,u,v,-1,w*.5f,h*.5f};
            };
            quad(corner(-1,-1),corner(1,-1),corner(1,1),corner(-1,1));
            return;
        }
        // Expand into this symbol's clear gutter so the original crop
        // doesn't cut off antialiasing at the glyph bounding box.
        const float a=quality?3.f/(2048*(s.qs-s.qu)):0;
        const float b=quality?3.f/(2048*(s.qt-s.qv)):0;
        auto corner=[&](float i,float j){return symbol(p.at(x+i*w,y+j*h),s,i,j,color);};
        quad(corner(-a,-b),corner(1+a,-b),corner(1+a,1+b),corner(-a,1+b));
    }
    void rect(const Plane& p,const Sprite& s,Box b,DWORD color) {
        rect(p,s,b.x,b.y,b.w,b.h,color);
    }
    void arc(Plane p,float radius,float width,float angle,float span,DWORD color) {
        if(span<.01f || !(color>>24)) return;
        if(quality) {
            // A coarse conservative strip bounds pixel work. Never overlap
            // the two ends of a nearly closed ring, even for fractional HP.
            float half=span*.5f;
            p.turn(angle+half);
            float cover=std::min(180.f,half+5);
            int count=int(std::ceil(cover/3.75f));
            float cosHalf=span>=360?-2.f:std::cos(half*rad);
            float sinHalf=std::sin(half*rad);
            Vertex a{},b{};
            for(int i=0;i<=count;++i) {
                float t=rad*cover*(2.f*i/count-1);
                float x=std::cos(t),y=(cover==180 && (i==0 || i==count))?0:std::sin(t);
                auto edge=[&](float r)->Vertex {
                    return {p.at(x*r,y*r),color,x*r,y*r,radius+width*.5f,width*.5f,cosHalf,sinHalf};
                };
                auto c=edge(radius-.14f),d=edge(radius+width+.14f);
                if(i) quad(a,b,d,c);
                a=c; b=d;
            }
            return;
        }
        const int count=static_cast<int>(std::ceil(resolution*span/360.f));
        // Lua's DrawArc radius is the INNER edge. The atlas adds 16 blank
        // texels on either side of the 96-texel core for bilinear sampling.
        const float pad=width/6,inner=radius-pad,outer=radius+width+pad;
        float u=(band.u+band.s)*.5f;
        const float c=std::cos(span*rad/count),s=std::sin(span*rad/count);
        float x=std::cos(angle*rad),y=std::sin(angle*rad);
        Vec dir=p.x*x+p.y*y;
        Vertex a{p.o+dir*inner,color,u,band.v},b{p.o+dir*outer,color,u,band.t};
        for(int i=0;i<count;i++) {
            float xx=x*c-y*s;
            y=y*c+x*s; x=xx;
            dir=p.x*x+p.y*y;
            Vertex na{p.o+dir*inner,color,u,band.v},nb{p.o+dir*outer,color,u,band.t};
            quad(a,b,nb,na);
            a=na; b=nb;
        }
    }
    // Coordinates use a right-aligned baseline, in the original 3D2D pixel units.
    void text(const Plane& p,const char* str,float x,float y,float size,DWORD color) {
        float k=size/64;
        for(auto q=str+std::strlen(str);q>str;) {
            auto j=std::strchr(charset,*--q);
            if(!j) continue;
            auto& g=glyphs[j-charset];
            x-=g.advance*k;
            rect(p,g,x+g.left*k,y+g.top*k,g.w*k,g.h*k,color);
        }
    }
    void text(const Plane& p,const char* str,Part part,DWORD color) {
        const Box b=box(part);
        text(p,str,b.right(),b.bottom(),b.h,color);
    }
    void reading(const Plane& p,int n,Part part,DWORD color,bool ghost=true) {
        if(ghost) {
            const auto& g=glyphs[0];
            const Box b=box(part);
            const float k=b.h/64;
            float x=b.right();
            for(int i=0;i<3;++i) {
                x-=g.advance*k;
                Box cell{x+g.left*k,b.bottom()+g.top*k,g.w*k,g.h*k};
                rect(p,g,cell,dim);
            }
        }
        if(n<0) return;
        char str[16]{};
        std::to_chars(str,str+15,n);
        text(p,str,part,color);
    }
    void fade(unsigned first,float amount) {
        if(amount>=1) return;
        for(unsigned i=first;i<list.used;i+=6) {
            const DWORD c=list.vertices[i].c;
            const DWORD faded=(c&0xffffff)|(DWORD((c>>24)*amount+.5f)<<24);
            for(unsigned j=0;j<6;++j) list.vertices[i+j].c=faded;
        }
    }
    // Clip the three visible rows in panel space, including the UVs of
    // torn glyphs and the local coordinates of partly visible portraits.
    void cropRows(unsigned start,Plane p,float top,float bottom) {
        const float r=1/p.y.len2();
        auto row=[&](Vec a){return (a-p.o).dot(p.y)*r;};
        auto lerp=[](Vertex a,Vertex b,float t){
            Vertex z=a; z.p=a.p+(b.p-a.p)*t;
            z.u+=(b.u-a.u)*t; z.v+=(b.v-a.v)*t;
            z.a+=(b.a-a.a)*t; z.b+=(b.b-a.b)*t;
            return z;
        };
        unsigned end=list.used; list.used=start;
        for(unsigned j=start;j<end;j+=6) {
            auto a=list.vertices[j],b=list.vertices[j+1],c=list.vertices[j+2],d=list.vertices[j+4];
            float y=row(a.p),y2=row(d.p);
            if(y>=bottom || y2<=top || y2-y<.001f) continue;
            float t0=sat((top-y)/(y2-y)),t1=sat((bottom-y)/(y2-y));
            quad(lerp(a,d,t0),lerp(b,c,t0),lerp(b,c,t1),lerp(a,d,t1));
        }
    }
};
} // namespace ib::ui
