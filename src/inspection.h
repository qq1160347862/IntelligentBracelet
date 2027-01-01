#pragma once
#include "inspection_sway.h"
#include <cstring>

namespace ib {
struct Inspection {
    HeldPose arms,gun;
    InspectionSway sway;
    View camera{};
    Mat34 before{},after{};
    unsigned weapon=0;
    int sequence=-1;
    Action action=Action::Other;
    bool movingGun=false,lockLeft=false,active=false;
    float lockWeight=0;
    double last=-1,shoveUntil=-1;

    bool interrupted(const Player& player,double now,bool inspecting,const InspectionInput& input) {
        const bool switched=weapon!=player.weapon && inspecting && last>=0;
        if(now-last>.3 || weapon!=player.weapon) clear();
        return (input.pressed || inspecting) &&
               (switched || action==Action::Interrupt || input.weaponLook);
    }
    void clear() {
        last=shoveUntil=-1; active=false; movingGun=false; action=Action::Other;
        arms.count=gun.count=0;
        sway.reset();
    }
    void begin(const Frame& f,double now,float sample,bool inspecting,bool shove) {
        const auto& p=f.player;
        camera=f.view; last=now; movingGun=false; sequence=p.sequence; weapon=p.weapon;
        active=inspecting;
        if(!active) { arms.count=gun.count=0; shoveUntil=-1; sway.reset(); }
        if(active && p.dual) {
            if(shove) shoveUntil=now+.78;
            if(action==Action::Shove) shoveUntil=std::max(shoveUntil,now+.18);
        }
        // A viewmodel can animate its roll helpers and fingertips on a
        // different layer from m_nSequence. Start from one stable left arm
        // for the entire inspection. Dual pistols retain live firing poses.
        lockLeft=active && (!p.dual || now<shoveUntil);
        lockWeight=ease((sample-1)/8)*ease((38-sample)/9);
        action=Action::Other;
    }

    // Separate arms are drawn first. Move the offhand pistol with its hand
    // on the weapon pass without mutating either engine-owned matrix set.
    void weaponPass(const void* hdr,const Rig& rig,int checksum,int& cachedSequence,
                    Action& cachedAction,double now,Mat34*& bones,Mat34* pose) {
        if(now-last>.05) return;
        if(cachedSequence!=sequence) {
            cachedSequence=sequence;
            cachedAction=weaponAction(hdr,sequence);
        }
        if(action!=Action::Interrupt && cachedAction!=Action::Other) action=cachedAction;
        if(rig.offhand>=0 && action!=Action::Shove && !lockLeft && rig.offhandStowed(bones)) {
            // Leave both pistols in their original pose during the handoff.
            // The timeline uses the same quick return as a named pickup.
            action=Action::Interrupt;
            gun.count=0;
            return;
        }
        if(!active || rig.offhand<0 || !movingGun) return;
        if(!lockLeft || gun.count!=rig.count || gun.checksum!=checksum)
            gun.remember(camera,rig,bones,checksum);
        std::memcpy(pose,bones,sizeof(Mat34)*rig.count);
        bool changed=false;
        if(lockLeft)
            changed=gun.restore(camera,rig,pose,checksum,rig.offhand,lockWeight);
        if(movingGun && rig.offhand>=0)
            changed=rig.moveOffhand(pose,before,after) || changed;
        if(changed) bones=pose;
    }

    void apply(Frame& f,const Rig& rig,int checksum,double now,float sample,bool inspecting,
               bool shove,Mat34*& bones,Mat34* pose,bool& visible,ViewSway lag={}) {
        if(rig.separate) {
            begin(f,now,sample,inspecting,shove);
            if(active && (!lockLeft || arms.count!=rig.count || arms.checksum!=checksum))
                arms.remember(f.view,rig,bones,checksum);
        } else clear();
        if(sample>0 && rig.separate) {
            std::memcpy(pose,bones,sizeof(Mat34)*rig.count);
            const Mat34* unblended=bones;
            if(lockLeft && rig.upper>=0 &&
               arms.restore(f.view,rig,pose,checksum,rig.upper,lockWeight))
                unblended=arms.saved;
            if(f.player.dual && rig.hand>=0) before=pose[rig.hand];
            const auto target=sway.target(f,now,lag);
            if(rig.inspect(target,pose,sample,f.player.dual,unblended,f.settings.legacyBoneOffsets)) {
                visible=f.wrist.locate(rig,pose,f.view);
                if(f.player.dual) {after=pose[rig.hand]; movingGun=true;}
                bones=pose;
            } else if(lockLeft && lockWeight>=.001f) {
                // Retry a bad first sample on the next draw.
                arms.count=0;
            }
        }
    }
};
} // namespace ib
