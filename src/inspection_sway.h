#pragma once
#include "frame.h"

namespace ib {
struct ViewSway {
    float seconds=0,scale=0;
};

// A local pose transform. The real view still drives projection, the
// right hand, and the two-pistol attachment's before/after matrices.
class InspectionSway {
    // Interpolate a past forward vector instead of subtracting Euler
    // angles. This also works at the yaw seam and with a rolled camera.
    struct Direction { double time; Vec forward; };
    static constexpr unsigned capacity=128;
    Direction history[capacity]{};
    unsigned first=0,count=0;
    double last=-1;
    float phase=0,gain=0;

    Vec previous(double now,float seconds,Vec current) {
        auto at=[&](unsigned n) -> const Direction& {return history[(first+n)%capacity];};
        // Sample at up to 120 Hz even if the viewmodel is drawn several
        // times per frame. Keep one bracket on each side of the target.
        const double target=now-seconds;
        while(count>1 && at(1).time<=target) {
            first=(first+1)%capacity;
            --count;
        }
        if(!count || (count<capacity && now-at(count-1).time>=1./120.)) {
            history[(first+count)%capacity]={now,current};
            ++count;
        }
        const auto& a=at(0);
        if(target<=a.time) return a.forward;
        const Direction b=count>1?at(1):Direction{now,current};
        return mix(a.forward,b.forward,sat(float((target-a.time)/(b.time-a.time))));
    }
public:
    void reset() {
        last=-1;
        first=count=0;
        gain=phase=0;
    }
    View target(const Frame& f,double now,ViewSway lag) {
        const auto& v=f.view;
        const auto& p=f.player;
        if(now<last || now-last>.3) reset();
        const float dt=last<0?0.f:float(now-last);
        last=now;
        View out=v;
        Vec offset{};
        if(lag.seconds>0 && lag.scale>0 && std::isfinite(lag.seconds) && std::isfinite(lag.scale)) {
            const Vec past=previous(now,std::min(lag.seconds,1.f),v.forward);
            const Vec change=past-v.forward;
            // Limit sudden turns so the display remains inside the view.
            const float scale=std::min(lag.scale,8.f);
            offset=(v.right*change.dot(v.right)+v.up*change.dot(v.up)
                   -v.forward*(.35f*change.dot(v.forward)))*scale;
            constexpr float limit=.58f;
            if(offset.len2()>limit*limit) offset=offset.unit()*limit;
        } else first=count=0;

        if(!f.settings.inspectBob) {
            gain=phase=0;
        } else {
            const float speed=p.incapacitated || p.airborne || p.tongue || !std::isfinite(p.speed)
                ?0.f:sat(p.speed/float(adrenalineSpeed));
            const float stride=p.crouched?.40f:(p.walking?.68f:1.f);
            const float amplitude=speed*stride;
            if(amplitude>0 || gain>0) {
                // One lateral swing and two footfalls per stride. Accelerate
                // continuously and settle quickly without restarting phase.
                gain+=(amplitude-gain)*(1.f-std::exp(-dt*(amplitude>gain?11.f:16.f)));
                if(gain<.0001f && amplitude==0) gain=0;
                constexpr float cycle=360*rad;
                phase+=cycle*dt*(.62f+1.05f*speed)*(.70f+.30f*stride);
                if(phase>=cycle) phase-=cycle;
                const float side=std::sin(phase),lead=std::cos(phase);
                offset=offset+(v.right*(.23f*side)+v.up*(.15f*(2*side*side-1))
                               +v.forward*(.14f*side*lead))*gain;
                const float roll=(.85f*rad)*gain*lead;
                const float s=std::sin(roll),c=std::cos(roll);
                out.right=v.right*c+v.up*s;
                out.up=v.up*c-v.right*s;
            }
        }
        out.eye=v.eye+offset;
        return out;
    }
};
} // namespace ib
