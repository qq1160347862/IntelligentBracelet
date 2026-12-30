#pragma once
#include "feedback.h"
#include "inspection_timeline.h"
#include "tips.h"

namespace ib {
class VitalsDisplay {
    Hazard first=Hazard::None;
    float hp=0,buffer=0;
    bool incapacitated=false;
public:
    void update(Frame& out,double now,float dt,bool fresh) {
        const auto& p=out.player;
        // Incap health and standing health belong to different pools.
        if(fresh || incapacitated!=p.incapacitated) {
            hp=float(p.health);
            buffer=float(p.temporary);
        } else {
            const float mixWeight=1.f-std::exp(-10*dt);
            hp+=(p.health-hp)*mixWeight;
            buffer+=(p.temporary-buffer)*mixWeight;
        }
        incapacitated=p.incapacitated;
        out.health=hp; out.temporary=buffer;
        out.spin=float(std::fmod(now*50,360.));
        out.pulse=std::abs(float(std::sin(now*2)));
        // Keep the older of two live effects on the left. When one ends
        // the survivor moves up and a new application goes to the right.
        if(!p.onFire || !p.biled)
            first=p.onFire?Hazard::Fire:(p.biled?Hazard::Bile:Hazard::None);
        else if(first==Hazard::None)
            first=p.bileAge>.1f?Hazard::Bile:Hazard::Fire;
        out.hazards[0]=first;
        out.hazards[1]=p.onFire && p.biled ?
            (first==Hazard::Fire?Hazard::Bile:Hazard::Fire):Hazard::None;
        out.flash=first!=Hazard::None?.66f+.34f*float(std::cos(now*10.)):1.f;
    }
};

class Motion {
    double last=-1;
    InspectionTimeline timeline;
    VitalsDisplay vitals;
    HologramClock hologram;
    Feedback feedback;
    Tips tips;
public:
    bool acceptingInput() const { return timeline.acceptingInput(); }
    bool inspecting() const { return timeline.inspecting(); }
    void resetPose() { timeline={}; }
    void clear() { *this=Motion{}; }

    // A zero sample preserves the game's pose. Do not interpolate over a
    // missing viewmodel. Already consumed events and their absolute deadlines
    // belong to the session, even when the pose and visual clocks restart.
    float update(Frame& out,double now,bool pressed,bool weaponAction=false) {
        if(now<last) clear();
        const bool fresh=last<0 || now-last>.3;
        if(fresh) {
            resetPose();
            hologram.restart(now);
            feedback={};
        }
        const float dt=fresh?0.f:float(now-last);
        last=now;
        vitals.update(out,now,dt,fresh);
        const auto sample=timeline.update(out,now,dt,pressed,weaponAction);
        hologram.update(out,now,dt);
        feedback.update(out,now,sample.busy,sample.settled);
        tips.update(out,now,dt);
        return sample.pose;
    }
};
}
