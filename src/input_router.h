#pragma once
#include "team_input.h"
#include "host.h"

namespace ib {
// Called only when inspecting, or on an inspection key press. Even the
// unbound +attack2 fallback must respect button ownership and releases.
struct WeaponBindings {
    int look[6]{};
    int shove=VK_RBUTTON;
    int walk=0,duck=0;
    template<class Down>
    InspectionInput read(const TeamInput& team,int inspectKey,bool pressed,
                         const Player& player,Down down) const {
        const auto available=[&](int vk){ return vk && !team.held(vk) && down(vk); };
        InspectionInput result{pressed};
        if(player.capacity>0) {
            for(int vk:look) if(vk!=inspectKey && available(vk)) {
                result.weaponLook=true;
                break;
            }
        }
        result.shove=player.dual && available(shove);
        result.walking=available(walk);
        result.crouched=available(duck);
        return result;
    }
};

class InputRouter {
    std::atomic<int> recordedButton{-1}, tapKey{0};
    std::atomic<double> tapUntil{0};
    WeaponBindings weapons;
    double nextLookup=-1;
public:
    TeamInput team;
    bool press(const host::Interfaces& game,int key,const char* binding,double now);
    void release(int key) {
        team.release(key);
        recordedButton.compare_exchange_strong(key,-1);
    }
    InspectionInput sample(const host::Interfaces& game,const Frame& f,double now,bool active);
    void reset() {
        team.reset();
        CancelMenuKey();
        recordedButton=-1;
        tapKey=0;
        nextLookup=-1;
    }
};
} // namespace ib
