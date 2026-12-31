#pragma once
#include "panels.h"

namespace ib::ui {
inline bool critical(const Frame& f) {return f.player.incapacitated || f.health<=30;}
inline Rgba healthText(const Frame& f) {
    return critical(f)?Rgba{255,48,48,255}:Rgba{195,232,15};
}
inline void inventory(Canvas& c,const Plane& p,const Frame& f) {
    const Player& a=f.player;
    const bool low=a.lowMagazine();
    const unsigned hazards=c.mark();
    for(int i=0;i<2 && f.hazards[i]!=Hazard::None;i++) {
        bool fire=f.hazards[i]==Hazard::Fire;
        Rgba color=fire?Rgba{255,48,30,255}:healthText(f);
        const auto& glyph=fire?tex_fireammo:tex_bile;
        Box b=c.box(i?Part::SecondHazard:Part::FirstHazard);
        c.rect(p,glyph,b,tint(color,f.flash));
    }
    // Include every glitch strip, but keep shadows on inventory uses of the same sprites.
    c.skipShadowSince(hazards);
    const DWORD clip=low?red:0xffffffffu;
    Rgba auxiliary=f.settings.text;
    const DWORD frag=tint(auxiliary);
    auxiliary.r=auxiliary.r*214/255;
    auxiliary.g=auxiliary.g*214/255;
    auxiliary.b=auxiliary.b*214/255;
    const DWORD reserve=a.reserve>=0 && a.reserve<=a.capacity?0xffcf3636:tint(auxiliary);
    const Sprite* item=throwable(a.kind,f.settings.throwableIcons);
    const Sprite* pack=packIcon(a.medical);
    c.text(p,"AMMO",Part::AmmoTitle,clip);
    Box slot=c.box(Part::Throwable);
    if(item==&tex_frag) c.rect(p,*item,slot.x+5,slot.y+1,15,23,a.throwable?frag:dim);
    else c.rect(p,*item,slot,frag);
    c.rect(p,*pack,c.box(Part::Medical),a.medical!=Medical::None?frag:dim);
    c.rect(p,a.medicine==Medicine::Adrenaline?tex_adrenaline:tex_pills,
           c.box(Part::Medicine),a.medicine!=Medicine::None?frag:dim);
    if(a.clip<0) return;
    if(f.settings.upgradeIcons && a.upgrade!=Upgrade::None)
        c.rect(p,a.upgrade==Upgrade::Fire?tex_fireammo:tex_explosiveammo,c.box(Part::Upgrade),frag);
    c.reading(p,a.clip,Part::Magazine,clip);
    if(a.infinite) c.text(p,"INF",Part::Reserve,reserve);
    else c.reading(p,a.reserve,Part::Reserve,reserve,false);
    if(low) {
        bool empty=!a.infinite && !a.reserve;
        Box b=c.box(Part::Reload);
        c.rect(p,solid,b,tint({255,18,18,255},.28f+.72f*f.pulse));
        c.text(p,empty?"EMPTY":"RELOAD",b.right()-3,b.bottom()-4,15,0xee150505);
    }
}
inline void ammo(Canvas& c,Plane p,const Frame& f,const holo::Reveal& reveal) {
    if(!f.settings.ammo || f.settings.ammoScale==0) return;
    p=ammoPlane(p,f);
    Box divider=c.box(Part::Divider);
    // Keep the divider and warning in the same coordinate system even
    // when a legacy INI enlarges only the ammo portion of the panel.
    const float zoom=f.settings.ammoScale;
    const float seam=c.box(Part::Throwable).y;
    if(f.checking && f.settings.status) {
        divider.h=seam+(divider.bottom()-seam)*zoom-divider.y;
    } else p.scale(zoom);
    const Plane line=holo::Reveal::unfold(p,reveal.divider,0,
        f.settings.status?seam:divider.y+divider.h*.5f,true);
    c.surface(SurfacePart::Divider,line);
    const unsigned start=c.mark();
    if(!f.checking) c.rect(line,tex_millennium,c.box(Part::SmallEmblem),emblem);
    const DWORD ink=0xffffffffu;
    c.rect(line,solid,divider,(ink&0xffffff)|0x30000000);
    c.rect(line,solid,divider.x-1,divider.y,4,4,ink);
    c.rect(line,solid,divider.x-1,divider.bottom(),4,4,ink);
    c.fade(start,reveal.divider);
    if(reveal.ammo<=0) return;
    if(f.checking && f.settings.status) {
        // Pin the top of the inventory to the TEMP row.
        p.o=p.at(0,seam*(1-zoom));
        p.scale(zoom);
    }
    p=holo::Reveal::unfold(p,reveal.ammo,divider.x,seam);
    c.surface(SurfacePart::Ammo,p);
    const unsigned first=c.mark();
    inventory(c,p,f);
    c.fade(first,reveal.ammo);
}
inline void status(Canvas& c,Plane p,const Frame& f,float amount) {
    if(!f.checking || !f.settings.status || amount<=0) return;
    p.scale(.014f*f.scale);
    p=holo::Reveal::unfold(p,amount,c.box(Part::Divider).x,c.box(Part::Throwable).y);
    c.surface(SurfacePart::Status,p);
    const unsigned first=c.mark();
    const auto hp=tint(healthText(f));
    const bool hasTemp=f.temporary>=.5f;
    const auto temp=hasTemp?(f.temporary<=30?red:tint(f.settings.text)):0x88808080;
    // Match the small held emblem, still lighter than the 000 underlay.
    c.rect(p,tex_millennium,c.box(Part::Emblem),emblem);
    auto badge=[&](Part part,const Sprite& icon,DWORD color) {
        Box b=c.box(part);
        c.rect(p,solid,b.x+1,b.y+1,b.w-2,b.h-2,0xe0111111);
        c.rect(p,icon,b,color);
    };
    badge(Part::Heart,tex_health,hp);
    if(critical(f)) c.rect(p,tex_warning,c.box(Part::Warning),tint({255,0,0,255},f.pulse));
    badge(Part::Shield,tex_armor,temp);
    c.text(p,"HEALTH",Part::HealthTitle,hp);
    c.reading(p,int(f.health+.5f),Part::HealthValue,hp);
    c.text(p,"TEMP",Part::TempTitle,temp);
    c.reading(p,hasTemp?int(f.temporary+.5f):-1,Part::TempValue,temp);
    c.fade(first,amount);
}

inline void drawDetails(Canvas& c,Plane label,const Frame& f,holo::Reveal reveal) {
    if(f.checking && f.detail<=0) return;
    if(f.checking && f.detail<1) {
        float k=1-f.detail;
        label.o=label.at(0,.37f*k)+f.view.forward*(.8f*k);
        reveal.status*=f.detail;
        reveal.ammo*=f.detail;
        reveal.divider*=f.detail;
    }
    status(c,label,f,reveal.status);
    ammo(c,label,f,reveal);
}
} // namespace ib::ui
