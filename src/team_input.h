#pragma once

#include "frame.h"
#include <windows.h>
#include <array>
#include <atomic>

namespace ib {

namespace keymap {
// L4D2 public/inputsystem/ButtonCode.h. Skip system keys, synthetic lock
// toggles and MWHEELUP/DOWN (reserved for roster navigation).
inline constexpr auto toVK=[] {
    std::array<int,112> codes{};
    for(int i=0;i<10;++i) {
        codes[1+i]='0'+i;
        codes[37+i]=VK_NUMPAD0+i;
    }
    for(int i=0;i<26;++i) codes[11+i]='A'+i;
    constexpr int special[]={
        VK_DIVIDE,VK_MULTIPLY,VK_SUBTRACT,VK_ADD,VK_RETURN,VK_DECIMAL,
        VK_OEM_4,VK_OEM_6,VK_OEM_1,VK_OEM_7,VK_OEM_3,VK_OEM_COMMA,VK_OEM_PERIOD,
        VK_OEM_2,VK_OEM_5,VK_OEM_MINUS,VK_OEM_PLUS,VK_RETURN,VK_SPACE,VK_BACK,
        VK_TAB,VK_CAPITAL,VK_NUMLOCK,VK_ESCAPE,VK_SCROLL,VK_INSERT,VK_DELETE,VK_HOME,
        VK_END,VK_PRIOR,VK_NEXT,VK_PAUSE,VK_LSHIFT,VK_RSHIFT,VK_LMENU,VK_RMENU,
        VK_LCONTROL,VK_RCONTROL,0,0,VK_APPS,VK_UP,VK_LEFT,VK_DOWN,VK_RIGHT
    };
    static_assert(47+std::size(special)==92);
    for(size_t i=0;i<std::size(special);++i) codes[47+i]=special[i];
    for(int i=0;i<12;++i) codes[92+i]=VK_F1+i;
    codes[107]=VK_LBUTTON; codes[108]=VK_RBUTTON; codes[109]=VK_MBUTTON;
    codes[110]=VK_XBUTTON1; codes[111]=VK_XBUTTON2;
    return codes;
}();
inline constexpr auto toButton=[] {
    std::array<int,256> codes{};
    for(size_t i=1;i<toVK.size();++i) if(toVK[i]) codes[toVK[i]]=int(i);
    return codes;
}();
}

// Key events arrive before the engine runs its weapon binds. Keep that path
// independent of the model and entity readers. Only the capture thread animates.
class TeamInput {
    std::atomic<double> expires{0};
    std::atomic<int> selected{0}, notches{0}, heldButton{-1};
    bool visible=false, showingTeam=false;
    double changed=-1, scrolled=-1;
    float teamFrom=0, detailFrom=1, scrollFrom=0;
    int row=0;

    float position(double now) const {
        return scrollFrom+(row-scrollFrom)*ease(float((now-scrolled)/.34));
    }
public:
    // L4D2 public/inputsystem/ButtonCode.h. These are not Windows VKs.
    static constexpr int wheelUp=112, wheelDown=113;
    static constexpr const char* binding="ib_team_toggle";
    static constexpr int virtualKey(int key) {
        return unsigned(key)<keymap::toVK.size() ? keymap::toVK[key] : 0;
    }
    static constexpr int button(int vk) {
        return unsigned(vk)<keymap::toButton.size() && keymap::toButton[vk] ? keymap::toButton[vk] : -1;
    }
    static constexpr bool matches(int key,int vk) {
        // The INI's Windows VK_RETURN represents both Enter keys.
        return vk>0 && virtualKey(key)==vk;
    }
    static constexpr bool switchKey(int key,const Settings& s,bool native) {
        // An old ib_team_toggle bind is an extra shortcut, never a veto
        // on the plugin's own key or a second action on the inspect key.
        return !matches(key,s.key) && (native || matches(key,s.teamKey));
    }
    bool accepting(double now) const { return now<expires.load(); }
    // The inspection guard also polls physical keys. Ignore a look-at or
    // shove bind while the same press belongs to the page switch.
    bool held(int vk) const {
        return matches(heldButton.load(),vk);
    }
    void release(int key) {
        if(heldButton.load()==key) heldButton.compare_exchange_strong(key,-1);
    }
    bool onPress(double now,int key,bool toggle) {
        if(!accepting(now)) return false;
        if(toggle) {
            heldButton=key;
            selected.fetch_xor(1);
            notches=0;
            return true;
        }
        if((key==wheelUp || key==wheelDown) && selected.load()) {
            notches.fetch_add(key==wheelDown?1:-1);
            return true; // Including the ends of the list and a three-player team.
        }
        return false;
    }
    void close() {
        expires=0;
        notches=0;
        heldButton=-1;
        visible=false;
        // Keep the selected page across inspections, including interruptions.
    }
    void reset() {
        close();
        row=0;
        scrollFrom=0;
    }
    // Returns true only when roster data is needed for this frame.
    bool update(Frame& f,double now,bool inspecting) {
        if(!f.checking || f.settings.overall.scale<=0 || f.settings.details.scale<=0) {
            if(visible) close();
            f.team=0;
            f.detail=1;
            f.scroll=0;
            return false;
        }
        // A missing viewmodel (cutscene, death, alt-tab) must never capture the
        // wheel indefinitely. An explicit inspection exit revokes it immediately.
        expires=inspecting ? now+.20 : 0;
        const bool target=selected.load()!=0;
        if(!visible || !f.qualityActive() || !f.settings.panelReveal) {
            visible=true;
            showingTeam=target;
            f.team=teamFrom=target?1.f:0.f;
            f.detail=detailFrom=1-teamFrom;
            changed=now;
            return target;
        }
        auto sample=[&](bool team,float from) {
            const bool opening=team==showingTeam;
            // The two pages briefly overlap. Keep this independent of the
            // full wrist reveal and the speed of scrolling within the roster.
            const float t=float(now-changed)-(opening?.08f:0.f);
            const float duration=opening?.20f:.17f;
            return from+((opening?1.f:0.f)-from)*ease(t/duration);
        };
        f.team=sample(true,teamFrom);
        f.detail=sample(false,detailFrom);
        if(target!=showingTeam) {
            // A second press during the transition starts at the current pose.
            teamFrom=f.team;
            detailFrom=f.detail;
            changed=now;
            showingTeam=target;
        }
        return target || f.team>0;
    }
    void scroll(Frame& f,double now) {
        const int limit=std::max(0,f.roster.count-3);
        const int next=std::clamp(row+std::clamp(notches.exchange(0),-limit,limit),0,limit);
        f.scroll=std::min(float(limit),position(now));
        if(next!=row) {
            scrollFrom=f.scroll;
            scrolled=now;
            row=next;
        }
    }
};

} // namespace ib
