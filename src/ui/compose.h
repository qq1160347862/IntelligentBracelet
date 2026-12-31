#pragma once
#include "details.h"
#include "team.h"
#include "notifications.h"
#include "dial.h"
#include "effects.h"

namespace ib::ui {
// Project the shared anchors once. The order below also fixes the ordering
// of translucent layers and the surface ranges used for motion outputs.
inline void compose(DrawList& list,const Frame& f,const Layout& layout,bool quality,
                    OutputGeometry* tracking,RosterAtlas* atlas) {
    list.used=0;
    Canvas c(list,layout,quality,tracking);
    auto& a=f.wrist; auto& v=f.view; auto& s=f.settings;
    auto point=[&](Offset o){return a.center+a.up*o.x+a.right*o.y+a.fwd*o.z;};
    float r=s.radius*f.scale*(f.checking?1.f:a.sleeve);
    float fraction=sat(f.health/std::max(1,f.player.maxHealth));
    Rgba hp=s.health;
    hp.g=int(hp.g*fraction); hp.b=int(hp.b*fraction);
    if(f.player.incapacitated) hp={255,48,48,hp.a};
    bool reverse=(v.eye-a.center).dot(a.fwd)>0;
    if(tracking) tracking->reverse=reverse;
    Vec face=point(s.checkPos)+a.up*(3.1f+(a.sleeve-1.f)*1.4f)-a.fwd*.48f;
    Plane ring{point(s.pos)+a.fwd*(reverse?0.f:.1f),a.up,a.right*(reverse?1.f:-1.f)};
    if(f.checking) {
        ring={face,v.right,v.up*(-1)};
        // Tip the dial away at the top. The text remains camera-facing.
        ring.rotate({0,0,-16});
    } else ring.rotate(s.rot);
    const DialTransform whole(v,ring.o,s.overall);
    const Vec normal=ring.facing(v.eye);
    const float rise=s.layered?(f.checking?.295f:.110f)*r:0;
    const float angle=s.spin?f.spin:0;
    Plane label{point(s.ammoPos)+a.up*(3.1f*a.sleeve),v.right,v.up*(-1)};
    if(f.checking) {
        label.o=face-v.forward*.03f;
    } else if(!s.ammoEye) {
        label.x=a.fwd; label.y=a.up*(-1);
        if(label.x.dot(v.right)<0) label.x=label.x*(-1);
        label.turn(10);
    }
    label.o=label.o+normal*(rise*2);
    // Leave room for the outer HP track even with a wide sleeve. The
    // wrist-aligned option retains its own anchor and manual rotations.
    if(!f.checking) {
        float gap=s.ammoEye && s.bars.scale>0?1.48f:(s.layered?.14f:0.f);
        label.o=label.o-v.right*(r*gap);
    }
    // Transform the complete panel about its visual centre so zooming
    // also moves the HP and inventory together with the ammo digits.
    if(f.checking) {
        label.adjust(s.details,v.eye,1);
        label.o=label.at(.78f*f.scale,.215f*f.scale);
        label.scale(.89f);
    } else {
        const float cx=(s.ammoEye?-1.f:-1.4f)*f.scale,cy=.39f*f.scale;
        label.o=label.at(cx,cy);
        label.adjust(s.details,v.eye,1);
        label.o=label.at(-cx,-cy);
    }
    whole.apply(label);
    if(f.checking) label.lift(v.eye);
    auto reveal=holo::Reveal::sample(f,quality);
    Plane bars=ring;
    const bool showBars=r>.005f && s.bars.scale>0 && reveal.bars>0;
    if(showBars) {
        bars.o=bars.o+normal*rise;
        bars.adjust(s.bars,v.eye,r);
        if(reveal.bars<1) bars.scale(.70f+.30f*reveal.bars);
    }
    whole.apply(bars);
    if(f.checking && showBars) bars.lift(v.eye);
    if(quality) {
        drawHologram(c,list.hologram,reveal,f,bars,label,showBars);
        c.fade(0,reveal.bars);
    }
    if(r>.005f && s.outer.scale>0) {
        Plane base=ring;
        base.adjust(s.outer,v.eye,r);
        whole.apply(base);
        if(f.checking) base.lift(v.eye);
        drawOuter(c,base,f,angle,hp,reveal.outer);
    }
    if(showBars) drawVitals(c,bars,f,angle,hp,fraction,reverse,reveal.bars);
    if(s.details.scale==0 || reveal.divider<=0) return;
    auto detail=c.withTear(quality && s.digitalGlitch?f.fx.glitch:0);
    const unsigned first=c.mark();
    if(f.checking && f.team>0) drawTeam(detail,atlas,label,f,reveal);
    const unsigned teamEnd=c.mark();
    drawDetails(detail,label,f,reveal);
    // The dial and the notifications keep their original contrast.
    if(quality && s.scanlines) c.softenScanlines(first);
    if(quality && s.layered)
        detail.castShadow(first,(v.right*.012f-v.up*.022f)*(f.scale*std::sqrt(label.x.len2())),teamEnd);
    drawNotifications(c,f,label);
}
} // namespace ib::ui
