#pragma once
#include "canvas.h"
#include <array>
#include <iterator>

namespace ib::ui {
struct TipInk {const Sprite& icon; const Sprite& title; DWORD accent,fill,ink;};
constexpr TipInk tipInk(Tip type) {
    if(type==Tip::Rescue || type==Tip::UpdateError)
        return {tipErrorIcon,tipError,0xffff7661,0xb6502021,0xffffe2d8};
    if(type<Tip::Adrenaline)
        return {tipWarningIcon,tipWarning,0xffffcf47,0xb6433416,0xffffebad};
    if(type<Tip::KillSmoker || type==Tip::Restart)
        return {tipSuccessIcon,tipSuccess,0xff60eca0,0xb614392c,0xffc6ffe0};
    if(type<Tip::StayClose)
        return {tipKillIcon,tipKill,0xffdc0925,0xb6840016,0xffff9498};
    return {tipInfoIcon,tipInfo,0xfff1f8ff,0xb427333d,0xfff6faff};
}

constexpr float tipWidth=324, captionScale=18.5f/64;
constexpr float captionX(Tip type) {return 53+tipInk(type).title.w;}

// Lay out each English caption once at compile time. The 66-quad card
// budget covers the torn panel, icon and title plus 16 sliced letters.
struct TipCaption {
    struct Letter {const Sprite* sprite; float x;};
    Letter letters[16]{};
    int count=0;
};
static_assert(std::size(tipMessages)==int(Tip::Count));
constexpr auto captions=[] {
    std::array<TipCaption,std::size(tipMessages)> result{};
    for(const auto& msg:tipMessages) {
        auto& line=result[int(msg.type)];
        float x=captionX(msg.type);
        for(const char* text=msg.en; *text; ++text) {
            if(*text==' ') {
                x+=tipSpace*captionScale;
                continue;
            }
            const Sprite* glyph=nullptr;
            if(*text>='a' && *text<='z') glyph=&tipLower[*text-'a'];
            else for(int i=0; charset[i]; ++i)
                if(*text==charset[i]) {glyph=&glyphs[i]; break;}
            if(!glyph || line.count==std::size(line.letters)) return decltype(result){};
            const float left=x+glyph->left*captionScale;
            if(left+glyph->w*captionScale>tipWidth-8) return decltype(result){};
            line.letters[line.count++]={glyph,left};
            x+=glyph->advance*captionScale;
        }
    }
    return result;
}();
static_assert([] {
    for(int i=0;i<int(Tip::Count);++i)
        if(int(tipMessages[i].type)!=i || !captions[i].count) return false;
    return true;
}(), "Check Tip order and English caption length in tools/tip_art.py");

inline void drawNotifications(Canvas& c,const Frame& f,Plane p) {
    const auto& tips=f.tips;
    if(!f.settings.tips || (!tips.count && !tips.line)) return;
    const bool english=IsEnglish(f.settings.language);
    const unsigned begin=c.mark();
    // Measure anchors in the panel's design units. The label can be
    // rotated independently, but long messages always face the viewer.
    const auto& v=f.view;
    p.scale(.014f*f.scale);
    const bool check=f.checking;
    const Vec anchor=check?p.at(37,-104):p.at(-155*f.settings.ammoScale,-26*f.settings.ammoScale);
    const float unit=std::sqrt(p.x.len2());
    p={anchor,v.right*unit,v.up*(-unit)};
    p.lift(v.eye);
    float size=check?1.03f:.80f;
    float x=check?164.f:23.f, y=check?-186.f:-37.f;
    constexpr float width=tipWidth, pitch=51;
    // Fit the full stack inside the viewport, without reacting to
    // individual cards or moving the start of the connector.
    auto project=[&](int row,Vec pos,float w) {
        const auto* m=v.m[row];
        return m[0]*pos.x+m[1]*pos.y+m[2]*pos.z+m[3]*w;
    };
    const float z=project(3,p.o,1), sx=project(0,p.x,0), sy=-project(1,p.y,0);
    if(z>0 && sx>0 && sy>0) {
        const float ox=project(0,p.o,1), oy=project(1,p.o,1);
        constexpr int rows=TipLayer::limit-1;
        size=std::min({size,1.94f*z/(sx*width),1.94f*z/(sy*(rows*pitch+46))});
        x=std::max((-.97f*z-ox)/sx,std::min(x,(.97f*z-ox)/sx-width*size));
        const float top=size*((check?rows/2:rows)*pitch+23);
        const float bottom=size*((check?rows/2:0)*pitch+23);
        y=std::max((oy-.97f*z)/sy+top,std::min(y,(oy+.97f*z)/sy-bottom));
    }
    if(check && tips.line>0) {
        c.surface(SurfacePart::Leader,p);
        const float dx=x-13, len=std::sqrt(dx*dx+y*y);
        const DWORD color=0xeddaeef3;
        Plane line=p;
        line.turn(std::atan2(y,dx)/rad);
        c.rect(line,solid,0,-.85f,len*tips.line,1.7f,color);
        c.rect(p,solid,-3,-3,6,6,color);
        c.rect(p,solid,dx*tips.line-3,y*tips.line-3,6,6,color);
    }
    for(int i=0;i<tips.count;++i) {
        const auto& card=tips.cards[i];
        Plane q=p;
        q.o=p.at(x-card.slide*size*width,y+card.row*pitch*size);
        q.scale(size);
        c.surface(SurfacePart(int(SurfacePart::Card0)+card.slot),q);
        const TipInk style=tipInk(card.type);
        const unsigned first=c.mark();
        auto cardInk=c.withTear(card.tear?4+card.tear:0);
        cardInk.rect(q,solid,0,-22,width,44,style.fill);
        cardInk.rect(q,solid,0,-22,3.5f,44,style.accent);
        cardInk.rect(q,style.icon,13,-11,22,22,style.ink);
        const float title=style.title.w;
        cardInk.rect(q,style.title,41,-11,title,22,style.ink);
        if(english) {
            const auto& line=captions[int(card.type)];
            for(int j=0;j<line.count;++j) {
                const auto& letter=line.letters[j];
                const Sprite& g=*letter.sprite;
                cardInk.rect(q,g,letter.x,5.7f+g.top*captionScale,
                             g.w*captionScale,g.h*captionScale,0xfff7f8f8);
            }
        } else {
            const Sprite& msg=tipMessages[int(card.type)].zh;
            cardInk.rect(q,msg,captionX(card.type),-11,msg.w,22,0xfff7f8f8);
        }
        c.fade(first,card.opacity);
    }
    // Negative softness marks legibility-critical sprites in both passes.
    c.protectText(begin);
}
} // namespace ib::ui
