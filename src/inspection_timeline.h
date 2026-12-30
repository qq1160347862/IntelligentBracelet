#pragma once
#include "frame.h"

namespace ib {
// Only the inspection key and pose playhead live here. Losing a hand sample
// or rebinding that key must not reset the rest of the HUD.
class InspectionTimeline {
    bool down=false,requested=false,exitTrack=false,mode=false;
    bool waitRelease=false,quickReturn=false;
    int lastKey=0;
    double held=0;
    float progress=0,revealHold=0;
public:
    struct Sample {
        float pose;
        bool busy,settled;
    };
    bool acceptingInput() const { return requested; }
    bool inspecting() const { return requested || progress>0; }

    Sample update(Frame& out,double now,float dt,bool pressed,bool weaponAction) {
        const auto& s=out.settings;
        if(lastKey!=s.key || mode!=s.toggle) {
            *this=InspectionTimeline{};
            lastKey=s.key;
            mode=s.toggle;
        }
        const bool edge=pressed && !down;
        if(edge) held=now;
        down=pressed;
        if(!pressed) waitRelease=false;
        if(weaponAction || out.player.reloading) {
            waitRelease=pressed;
            quickReturn=inspecting();
        }
        const bool want=s.inspection && !weaponAction && !out.player.reloading && !waitRelease &&
                        (mode?(edge?!requested:requested):(pressed && now-held>=.4));
        // The two paths meet at the exact same pose (frames 20..22).
        // Keep the playhead on its current path if input reverses mid-motion.
        constexpr float lift=.75f, fall=16.f/30.f;
        float span=exitTrack?fall:lift;
        const float atTop=requested?std::max(0.f,dt-(span-progress)):0.f;
        progress=std::clamp(progress+(requested?dt:-dt*(quickReturn?2.6f:1.f)),0.f,span);
        if(progress==0) {exitTrack=false; span=lift; quickReturn=false;}
        if(want!=requested) {
            if(want) quickReturn=false;
            else if(progress==lift) {exitTrack=true; progress=span=fall;}
            requested=want;
        }
        const float openTime=exitTrack?.15f:.25f;
        out.checking=progress>=span-openTime;
        const float dial=sat(1-(span-progress)/openTime);
        out.scale=out.checking?inspectScale*ease(dial):1-ease(progress/.19f);
        // Let the last layer finish after the wrist settles. On interruption
        // keep the attained extent and retrace it with the actual arm pose.
        constexpr float duration=.44f, leading=.25f;
        revealHold=out.checking?std::min(duration-leading,revealHold+atTop):0.f;
        out.revealPhase=out.checking?dial*((leading+revealHold)/duration):1.f;
        const bool settled=want?progress==span:progress==0 && !(s.inspection && pressed && !mode);
        return {exitTrack?38.f-progress*30:std::min(20.f,progress*30),
                inspecting() || weaponAction || (s.inspection && edge),settled && !weaponAction};
    }
};
}
