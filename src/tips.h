#pragma once
#include "frame.h"

namespace ib {
class Tips {
    static constexpr double enter=.18, leave=.24, stagger=.14, shift=.21;
    static constexpr int capacity=TipBatch::capacity;
    struct Item {
        Tip type{};
        double start=0, end=0, moved=0;
        float from=0, to=0;
        unsigned slot=0;
        float row(double now) const {return from+(to-from)*ease(float((now-moved)/shift));}
    };
    Item live[TipLayer::limit]{};
    Tip queue[capacity]{};
    int count=0, pending=0;
    unsigned lastSerial=0, hazards=0, seed=0;
    bool enabled=false, inspecting=false;
    double nextCard=0, nextInfo=0, fireEnd=0, bileEnd=0, replay=0;
    float line=0;
    Tip lastInfo=Tip::Count;

    static bool info(Tip t) {return t>=Tip::StayClose && t<=Tip::Alarm;}
    static bool updateNotice(Tip t) {
        return t==Tip::UpdateFound || t==Tip::Restart || t==Tip::UpdateError;
    }
    static double duration(Tip t) {
        if(info(t)) return 5.5;
        if(t==Tip::Tongue) return 4;
        return 3.2;
    }
    unsigned random() {
        seed=seed*1664525u+1013904223u;
        return seed>>8;
    }
    void postpone(double now) { nextInfo=now+30+random()%26; }
    void enqueue(Tip type,double now) {
        if(!info(type)) {
            postpone(now);
            // A hint may finish early to make room for a real alert.
            for(int i=0;i<count;++i)
                if(info(live[i].type)) live[i].end=std::min(live[i].end,now+leave);
        }
        // Keep a single, current update card. In particular, installation
        // must supersede the longer-lived "update available" notification.
        if(updateNotice(type)) {
            for(int i=0;i<count;++i) if(updateNotice(live[i].type)) {
                live[i].type=type;
                live[i].start=now;
                return;
            }
            for(int i=0;i<pending;++i) if(updateNotice(queue[i])) {
                queue[i]=type;
                return;
            }
        }
        if(type<=Tip::Acid) {
            for(int i=0;i<count;++i) if(live[i].type==type) {
                live[i].end=now+duration(type);
                return;
            }
            for(int i=0;i<pending;++i) if(queue[i]==type) return;
        }
        if(pending<capacity) queue[pending++]=type;
        else if(type<=Tip::Acid) {
            // A kill burst must not permanently suppress a persistent alert.
            for(int i=pending-1;i>=0;--i) if(queue[i]>Tip::Acid) {
                std::move(queue+i+1,queue+pending,queue+i);
                queue[pending-1]=type;
                break;
            }
        }
    }
    void sample(const Player& p,double now) {
        const bool bile=p.biled || p.alerts.bileActive;
        const unsigned active=(p.incapacitated && p.health<100?1u:0u) | (p.tongue?2u:0u)
                            | (bile?4u:0u) | (p.onFire?8u:0u) | (p.alerts.witchActive?16u:0u)
                            | (p.alerts.acidUntil>now?32u:0u);
        if(!p.onFire && (hazards&8u)) fireEnd=now+2;
        const double previousBileEnd=bileEnd;
        if(bile) bileEnd=0;
        else if(p.alerts.bileUntil>=0) bileEnd=p.alerts.bileUntil;
        else if(hazards&4u) bileEnd=now+2;
        // Prefer dispatch order, then fill missing state changes from the
        // network sample. The queue merges simultaneous copies of an alert.
        if(p.alerts.count && p.alerts.serial!=lastSerial) {
            for(unsigned i=0;i<p.alerts.count;++i) {
                const Tip t=p.alerts.items[i];
                if(t==Tip::Acid && p.alerts.acidUntil<=now) continue;
                if(t==Tip::Bile && !bile) {
                    if(p.alerts.bileUntil<0) bileEnd=now+2;
                    else if(bileEnd<=now) continue;
                }
                enqueue(t,now);
            }
            lastSerial=p.alerts.serial;
        }
        // A restored pose can still be within the two-second tail. Recover
        // that one card without treating the old effect as a new application.
        if(!(hazards&4u) && bileEnd>now && bileEnd!=previousBileEnd) enqueue(Tip::Bile,now);
        for(unsigned i=0;i<=unsigned(Tip::Acid);++i) if((active&~hazards)&(1u<<i)) enqueue(Tip(i),now);
        hazards=active;
    }
    void reflow(double now,bool reset) {
        int row=0,above=0,below=0;
        for(int i=0;i<count;++i) {
            auto& a=live[i];
            // Start filling the opening while the outgoing card slides left.
            // Keep its own slot until it is entirely off the stack.
            const bool sliding=!inspecting && a.end-now<leave*.65;
            float target=float(-row);
            if(!sliding) ++row;
            else if(!reset) continue;
            if(inspecting && i) {
                // Preserve each side when an inner row expires. A new
                // inspection starts with the oldest card in the middle.
                const bool up=reset ? (i%2!=0) : a.to<0;
                target=up?-float(++above):float(++below);
            }
            if(reset || target!=a.to) {
                a.from=reset?target:a.row(now);
                a.to=target;
                a.moved=now;
            }
        }
    }
public:
    void update(Frame& f,double now,float dt) {
        auto& out=f.tips;
        out={};
        if(!f.settings.tips) {
            if(enabled) *this=Tips{};
            return;
        }
        if(!enabled) {
            seed=unsigned(std::fmod(now,10000.)*1000.);
            postpone(now);
        }
        sample(f.player,now);
        if(f.updateNotice!=Tip::Count) enqueue(f.updateNotice,now);
        enabled=true;
        const bool switched=inspecting!=f.checking;
        inspecting=f.checking;
        if(switched) {line=0; replay=now;}
        int keep=0;
        for(int i=0;i<count;++i) {
            auto& a=live[i];
            if(a.type==Tip::Fire) a.end=f.player.onFire?now+2:fireEnd;
            if(a.type==Tip::Bile) a.end=(hazards&4u)?now+2:bileEnd;
            if(a.type==Tip::Acid) a.end=f.player.alerts.acidUntil;
            if(updateNotice(a.type)) a.end=a.start+f.settings.updateTipSeconds;
            if(a.type==Tip::Rescue || a.type==Tip::Witch)
                a.end=(hazards&(1u<<unsigned(a.type)))?now+1:std::min(a.end,now+leave);
            if(info(a.type) && !f.settings.infoTips) a.end=std::min(a.end,now+leave);
            if(now<a.end) live[keep++]=a;
        }
        if(keep!=count || switched) {
            if(keep<count && keep>0) nextCard=std::max(nextCard,now+shift);
            count=keep;
            reflow(now,switched);
        } else if(!inspecting && count>1) reflow(now,false);
        if(!count && !pending && f.settings.infoTips && !hazards && now>=nextInfo) {
            constexpr int total=int(Tip::Alarm)-int(Tip::StayClose)+1;
            Tip t=Tip(int(Tip::StayClose)+random()%total);
            if(t==lastInfo) t=t==Tip::Alarm?Tip::StayClose:Tip(int(t)+1);
            enqueue(lastInfo=t,now);
            postpone(now);
        }
        if(pending && count<TipLayer::limit && now>=nextCard && (!inspecting || !count || line>=1)) {
            const Tip type=queue[0];
            std::move(queue+1,queue+pending,queue);
            --pending;
            // Don't replay a resolved hazard after waiting for a free slot.
            if(!((type==Tip::Rescue && !(hazards&1u)) ||
                 (type==Tip::Fire && !f.player.onFire && now>=fireEnd) ||
                 (type==Tip::Bile && !(hazards&4u) && now>=bileEnd) ||
                 (type==Tip::Witch && !(hazards&16u)) ||
                 (type==Tip::Acid && f.player.alerts.acidUntil<=now) ||
                 (info(type) && !f.settings.infoTips))) {
                unsigned busy=0,slot=0;
                for(int i=0;i<count;++i) busy|=1u<<live[i].slot;
                while(busy&(1u<<slot)) ++slot;
                float row=float(-count);
                if(inspecting && count) {
                    int above=0;
                    for(int i=1;i<count;++i) if(live[i].to<0) ++above;
                    const int below=count-1-above;
                    row=above<=below?-float(above+1):float(below+1);
                }
                double expiry=now+(updateNotice(type)?f.settings.updateTipSeconds:duration(type));
                if(type==Tip::Bile && !(hazards&4u)) expiry=bileEnd;
                if(type==Tip::Acid) expiry=f.player.alerts.acidUntil;
                live[count++]={type,now,expiry,now,row,row,slot};
                nextCard=now+stagger;
            }
        }
        // A single shared leader is drawn before entry, and retracted only
        // after the final exit. A mid-stack pose change reuses existing timers.
        const bool visible=f.settings.details.scale>0 && f.settings.overall.scale>0;
        if(inspecting) {
            if(count && f.revealPhase<.82f && f.settings.panelReveal && f.qualityActive()) return;
            if(count && line<1) { replay=now; nextCard=now+stagger; }
            line=sat(line+(count?dt/.21f:-dt/.17f));
            if(visible) out.line=ease(line);
            if(line<1) return;
        }
        // A hidden detail layer still ages its queue, so restoring the scale
        // cannot replay expired kills or extend the tail of a warning.
        if(!visible) return;
        for(int i=0;i<count;++i) {
            const auto& a=live[i];
            const float intro=sat(float((now-std::max(a.start,replay))/enter));
            const float outro=sat(float((a.end-now)/leave));
            const float t=std::min(intro,outro);
            if(t<=0) continue;
            auto& card=out.cards[out.count++];
            card={a.type,a.slot,t>=1?0u:1u+(unsigned(t*8)&3u),a.row(now),ease(t),
                  inspecting?0.f:1-ease(outro)};
        }
    }
};
}
