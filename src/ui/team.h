#pragma once
#include "panels.h"
#include "roster_atlas.h"
#include <cstdio>

namespace ib::ui {
inline void drawTeam(Canvas& c,RosterAtlas* atlas,Plane p,const Frame& f,const holo::Reveal& reveal) {
    const float k=f.team*reveal.status;
    if(k<=0) return;
    const unsigned begin=c.mark();
    p=rosterPlane(p,f,k);
    auto surface=[&](float x,float y,float rx,float ry,DWORD color,
                     float type,float a,float b,float w) {
        c.bands(y-ry,y+ry,[&](float top,float bottom,float shift) {
            if(bottom<=top) return;
            auto edge=[&](float u,float row)->Vertex {
                return {p.at(x+u+shift,row),color,u,row-y,type,a,b,w};
            };
            c.quad(edge(-rx,top),edge(rx,top),edge(rx,bottom),edge(-rx,bottom));
        });
    };
    c.surface(SurfacePart::Squad,p);
    // Shape -14 uses the roster atlas, both for UTF-8 labels in shader
    // mode and for the fixed-function equivalents of analytic surfaces.
    auto image=[&](float x,float y,float w,float h,int u,int v,int tw,int th,DWORD ink) {
        c.bands(y,y+h,[&](float top,float bottom,float shift) {
            if(bottom<=top) return;
            auto edge=[&](float t,float row)->Vertex {
                // Inset by half a texel at the smallest mip. Keep adjacent
                // name slots and portraits isolated at any display scale.
                return {p.at(x+w*t+shift,row),ink,(u+2+(tw-4)*t)/1024,
                        (v+2+(th-4)*(row-y)/h)/512,-14};
            };
            c.quad(edge(0,top),edge(1,top),edge(1,bottom),edge(0,bottom));
        });
    };
    auto plate=[&](float x,float y,float w,float h) {
        if(c.quality) surface(x,y,w*.5f+1.5f,h*.5f+1.5f,0x2bffffff,-12,w*.5f,h*.5f,h<23?9.f:16.5f);
        else if(atlas) image(x-w/2,y-h/2,w,h,512,h<23?392:128,int(w*2),int(h*2),0x2bffffff);
        else c.rect(p,solid,x-w/2,y-h/2,w,h,0x2bffffff);
    };
    constexpr DWORD paper=0xfff4f9fc,white=0xffffffff;
    const int count=std::clamp(f.roster.count,0,Roster::capacity);
    const float scroll=std::clamp(f.scroll,0.f,float(std::max(0,count-3)));
    char str[16]{};
    std::snprintf(str,sizeof(str),"%02d",count);
    plate(0,-87,96,19);
    c.text(p,"SQUAD",10,-81.6f,15.6f,paper);
    c.rect(p,solid,16,-92,.85f,10,0x89ffffff);
    c.text(p,str,39,-81.6f,15.6f,0xffc3e80f);
    c.rect(p,solid,-69,-87,17,1,0xacffffff);
    c.rect(p,solid,52,-87,17,1,0xacffffff);
    if(count>3) {
        const float h=std::max(10.f,411.f/count);
        const float thumb=-68+(137-h)*scroll/(count-3);
        c.rect(p,solid,94,-68,1.25f,137,0xaa171d22);
        c.rect(p,solid,94.4f,-68,.65f,137,0x73ffffff);
        c.rect(p,solid,93.1f,thumb,3,h,paper);
        c.rect(p,solid,92.4f,-74,4.5f,4.5f,white);
        c.rect(p,solid,92.4f,70,4.5f,4.5f,white);
    }
    if(!count) {
        // Two fading radio lobes surround a broken link. Use the same
        // primitives, light pulse and typeface as the rest of the dial.
        Plane radio=p;
        radio.o=p.at(0,-14);
        for(int side : {-1,1}) {
            Plane half=radio;
            half.x=half.x*float(side);
            for(int i=0;i<3;++i) {
                const float radius=21.f+13.f*i, rise=radius*.4f;
                const DWORD ink=tint({244,249,252},(.92f-.26f*i)*(.72f+.28f*f.pulse));
                c.rect(half,solid,radius-1.5f,-rise,3,2*rise,ink);
                for(int end : {-1,1}) {
                    Plane tip=half;
                    tip.o=half.at(radius,end*rise);
                    tip.turn(135.f*end);
                    c.rect(tip,solid,-.5f,-1.5f,rise,3,ink);
                }
            }
        }
        radio.turn(45);
        c.rect(radio,solid,-13,-2,26,4,0xffffb442);
        c.rect(radio,solid,-2,-13,4,26,0xffffb442);
        c.text(p,"SIGNAL",7.5f,45,22,paper);
        c.text(p,"LOST",64,45,22,0xffffb442);
        c.fade(begin,k);
        return;
    }
    const unsigned first=c.mark();
    Plane rows=p;
    rows.o=p.at(0,-52*scroll);
    c.surface(SurfacePart::Rows,rows,first);
    for(int n=int(scroll);n<std::min(count,int(scroll)+4);n++) {
        const float y=52.f*(n-1-scroll);
        if(y<-101 || y>101) continue;
        const auto& a=f.roster.rows[n];
        const int slot=n%4;
        const VitalSigns vital(a);
        const int face=atlas?atlas->face(slot,a.portrait):8;
        // The sign selects the mark. Death stays lit even at the pulse minimum.
        const float status=a.dead?-1.f:(vital.down?.08f+.92f*ease(f.pulse):0.f);
        plate(-3,y,180,48);
        if(c.quality && atlas) {
            surface(-66.6f,y,23,23,vital.color,-20.f-face,vital.hp,vital.bonus,status);
        } else if(atlas) {
            image(-82.6f,y-16,32,32,face<8?128*face:512,face<8?0:256,128,128,
                  a.dead?0xff484e54:vital.down?0xffff5a5a:white);
            if(atlas->ring(slot,vital))
                image(-88.6f,y-22,44,44,920,128+slot*96,88,88,white);
            if(status!=0) image(-82.6f,y-16,32,32,736,a.dead?384:256,128,128,
                                a.dead?paper:tint({},status));
        } else c.rect(p,tex_health,-79,y-13,26,26,vital.color);

        // Keep the preview's Bender lettering where it covers the name.
        // Preserve case and Unicode otherwise, and ellipsize long names.
        float width=0;
        for(auto letter=a.name;*letter;++letter) {
            auto ch=std::strchr(charset,*letter);
            if(!ch) {width=0;break;}
            width+=glyphs[ch-charset].advance;
        }
        if(width>0 && width<=72*64/14.f) {
            const float size=std::min(19.f,64*72.f/width);
            c.text(p,a.name,-39+size*width/64,y-3,size,white);
        } else if(*a.name && atlas && atlas->label(slot,a.name)) {
            image(-39,y-16.5f,72,13.5f,0,128+slot*96,512,96,white);
        } else {
            std::snprintf(str,sizeof(str),"P%02d",a.index);
            c.text(p,str,-7,y-3,19,white);
        }
        const Sprite* items[]={throwable(a.kind,f.settings.throwableIcons),packIcon(a.medical),
                               a.medicine==Medicine::Adrenaline?&tex_adrenaline:&tex_pills};
        const bool filled[]={a.kind!=Throwable::None,a.medical!=Medical::None,a.medicine!=Medicine::None};
        for(int j=0;j<3;++j) {
            const float x=-39.f+j*22;
            const DWORD color=filled[j]?tint(f.settings.text):0x740b131c;
            if(items[j]==&tex_frag) c.rect(p,tex_frag,x+2.9f,y+2,10.4f,16,color);
            else c.rect(p,*items[j],x,y+2,16,16,color);
        }
        const int temp=vital.down||a.dead?0:std::clamp(a.temporary,0,999);
        const float baseline=y+(temp?1:9.5f);
        std::snprintf(str,sizeof(str),"%d",a.dead?0:std::clamp(a.health,0,999));
        c.text(p,"000",79,baseline,26,0x47000000);
        c.text(p,str,79,baseline,26,vital.color);
        if(temp) {
            std::snprintf(str,sizeof(str),"+%d",temp);
            c.text(p,str,79,y+17,16,white);
        }
    }
    c.cropRows(first,p,-76.5f,76.5f);
    c.fade(begin,k);
}
} // namespace ib::ui
