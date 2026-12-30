#pragma once
#include "frame.h"

namespace ib {
// Decorative time follows visible samples. Restarting it after a gap keeps
// particles from jumping and has no bearing on notification deadlines.
class HologramClock {
    double particleTime=0,sweep=0,opening=0;
    bool dialOpen=false;
public:
    void restart(double now) {
        *this=HologramClock{};
        sweep=now-3.2;
    }
    void update(Frame& out,double now,float dt) {
        const auto& s=out.settings;
        // A held key starts one sweep as the dial opens, then joins the
        // usual cadence. A speed change never jumps to a new particle phase.
        if(out.checking && !dialOpen) opening=sweep=now;
        dialOpen=out.checking;
        if(now-sweep>=6.4) sweep+=6.4;
        if(!out.qualityActive()) {
            out.fx={};
            return;
        }
        if(s.particles) particleTime+=dt*s.particleSpeed;
        out.fx.time=particleTime;
        out.fx.lines=float(std::fmod(now*.68,1.));
        out.fx.wave=s.scanWave && now-sweep<1.6?float((now-sweep)/1.6):-1.f;
        out.fx.focus=out.checking?ease(float((now-opening)/.35))*ease(out.scale/inspectScale):0.f;
    }
};

class Feedback {
    // Integrate fractional cycles. Changing speed cannot restart the timer,
    // move a tear backwards or fire again within the same frame.
    struct Glitch {
        static constexpr double adrenalineSpeed=260.;  // adrenaline_run_speed
        static constexpr double slow=6.,fast=2.,shortest=.2,longest=.4;
        static_assert(longest<fast);
        double last=-1,period=slow,phase=0,start=0,duration=0;

        unsigned sample(const Player& p,double now,bool settled) {
            const double speed=p.incapacitated || !std::isfinite(p.speed) ? 0. :
                std::clamp(p.speed/adrenalineSpeed,0.,1.);
            if(last>=0) phase+=(now-last)/period;
            last=now;
            constexpr double epsilon=1.e-9;
            if(phase>=1-epsilon) {
                phase=std::max(0.,phase-1.);
                start=now-phase*period;
                duration=shortest+(longest-shortest)*speed;
            }
            period=slow+(fast-slow)*speed;
            // Freeze the duration at onset. A pose interruption discards the
            // burst but leaves the underlying clock running independently.
            const double age=now-start+epsilon;
            if(!settled || age>=duration) duration=0;
            return duration ? 1+std::min(3u,unsigned(4*age/duration)) : 0;
        }
    } glitch;
    Player previous{};
    bool dimming=false;
    double activity=0,wake=0;
    float wakeFrom=1;

    float opacity(double now,bool active) {
        if(!dimming) {
            activity=now;
            wakeFrom=1;
            return 1;
        }
        // Keep the current brightness on interruption, even halfway through
        // a fade. Further shots extend the hold without restarting the rise.
        const float idle=1-.42f*ease(float((now-activity-2.5)/1.25));
        if(active) {
            if(idle<1) { wake=now; wakeFrom=idle; }
            activity=now;
        }
        if(wakeFrom<1 && now-wake<.14)
            return wakeFrom+(1-wakeFrom)*ease(float((now-wake)/.14));
        return active?1.f:idle;
    }
public:
    void update(Frame& f,double now,bool busy,bool settled) {
        const auto& s=f.settings;
        const auto& p=f.player;
        const bool enabled=f.qualityActive() && s.digitalGlitch && s.details.scale>0 &&
            ((s.ammo && s.ammoScale>0 && p.clip>=0) || f.checking);
        if(!enabled) glitch={};
        f.fx.glitch=enabled ? glitch.sample(p,now,settled && !p.reloading) : 0;

        f.fx.decoration=1;
        if(!f.qualityActive() || !s.dynamicOpacity) { dimming=false; return; }
        const bool alert=p.incapacitated || p.health<=30 || p.biled || p.onFire || p.lowMagazine();
        // One-point temporary health decay and passive bleeding are not actions.
        const int temp=p.temporary-previous.temporary;
        const bool changed=p.incapacitated!=previous.incapacitated ||
            (!p.incapacitated && p.maxHealth==previous.maxHealth &&
             (p.health!=previous.health || temp>0 || temp < -1));
        const bool action=p.reloading || changed || p.weapon!=previous.weapon ||
            p.upgrade!=previous.upgrade || p.clip!=previous.clip || p.reserve!=previous.reserve ||
            p.medical!=previous.medical || p.medicine!=previous.medicine || p.kind!=previous.kind;
        f.fx.decoration=opacity(now,alert || action || busy);
        previous=p;
        dimming=true;
    }
};
}
