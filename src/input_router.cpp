#include "input_router.h"
#include <cstdlib>

namespace ib {
namespace {
bool inForeground() {
    DWORD pid=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    return pid==GetCurrentProcessId();
}
bool keyDown(int key) {
    return inForeground() && (GetAsyncKeyState(key)&0x8000)!=0;
}

const char* bindingName(const host::Interfaces& game,const char* command) {
    using Lookup=const char* (__thiscall*)(void*,const char*);
    auto lookup=host::function<Lookup>((*static_cast<void***>(game.api))[22]);
    return lookup ? lookup(game.api,command) : nullptr;
}
// Some L4N gestures run above the normal viewmodel animation. Observe the
// user's binding while checking, without altering the client's input path.
int boundKey(const char* name) {
    if(!name || !*name) return 0;
    if(!name[1]) {
        const SHORT code=VkKeyScanA(*name);
        return code==-1 ? 0 : LOBYTE(code);
    }
    if(!_strnicmp(name,"MOUSE",5)) {
        const int buttons[]={0,VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2};
        if(name[5]>='1' && name[5]<='5' && !name[6]) return buttons[name[5]-'0'];
    }
    if(*name=='F' || *name=='f') {
        int n=std::atoi(name+1);
        if(n>=1 && n<=12) return VK_F1+n-1;
    }
    if(!_stricmp(name,"SPACE")) return VK_SPACE;
    if(!_stricmp(name,"TAB")) return VK_TAB;
    if(!_stricmp(name,"SHIFT") || !_stricmp(name,"LSHIFT")) return VK_LSHIFT;
    if(!_stricmp(name,"RSHIFT")) return VK_RSHIFT;
    if(!_stricmp(name,"CTRL") || !_stricmp(name,"LCTRL")) return VK_LCONTROL;
    if(!_stricmp(name,"RCTRL")) return VK_RCONTROL;
    if(!_stricmp(name,"ALT") || !_stricmp(name,"LALT")) return VK_LMENU;
    if(!_stricmp(name,"RALT")) return VK_RMENU;
    return 0;
}

constexpr const char* lookCommands[]={"+l4n_lookat","+l4n_lookat itempickup",
    "+l4n_lookat helpinghand","+l4n_lookat fidget","+lookatweapon","+inspect"};

} // namespace

InspectionInput InputRouter::sample(const host::Interfaces& game,const Frame& f,double now,bool active) {
    const auto& s=f.settings;
    bool tap=false;
    const bool enabled=s.inspection && !RecordingMenuKey() && !TeamInput::matches(recordedButton.load(),s.key);
    if(enabled && s.toggle && tapKey.load()==s.key && tapUntil.load()>=now) {
        tap=true;
        tapKey=0;
    }
    if((!enabled && !active) || !inForeground()) return {};
    const auto down=[](int vk){return (GetAsyncKeyState(vk)&0x8000)!=0;};
    const bool pressed=enabled && (tap || down(s.key));
    if(!active && !pressed) return {};
    if(now>=nextLookup) {
        static_assert(std::size(lookCommands)==std::size(WeaponBindings{}.look));
        for(size_t i=0;i<std::size(lookCommands);++i)
            weapons.look[i]=boundKey(bindingName(game,lookCommands[i]));
        const char* mapped=bindingName(game,"+attack2");
        weapons.shove=mapped && *mapped ? boundKey(mapped) : VK_RBUTTON;
        // Some player tables do not publish the walk flag. Follow the
        // actual movement binds, including remaps, without consuming them.
        weapons.walk=boundKey(bindingName(game,"+speed"));
        weapons.duck=boundKey(bindingName(game,"+duck"));
        nextLookup=now+.5;
    }
    return weapons.read(team,s.key,pressed,f.player,down);
}

bool InputRouter::press(const host::Interfaces& game,int key,const char* binding,double now) {
    if(RecordingMenuKey()) {
        if(RecordMenuKey(TeamInput::virtualKey(key))) {
            tapKey=0;
            recordedButton=key;
            return true;
        }
        return false; // The second press belongs to L4N's save/cancel menu.
    }
    // The native keyboard menu assigns this exact action. Handle it here,
    // before engine command dispatch, without registering or rewriting binds.
    const bool assigned=binding && !_stricmp(binding,TeamInput::binding);
    if(!game.api) return assigned;
    const auto s=GetSettings();
    if(!s.enabled || !s.inspection) return assigned;
    if(TeamInput::matches(key,s.key)) {
        // Even a quick click between two viewmodel draws should toggle once.
        if(!inForeground() || !game.visible()) return assigned;
        if(s.toggle) { tapUntil=now+.15; tapKey=s.key; }
        if(binding)
            for(auto command:lookCommands) if(!_stricmp(binding,command)) return true;
        return assigned;
    }
    if(!team.accepting(now)) return assigned;
    const bool wheel=key==TeamInput::wheelUp || key==TeamInput::wheelDown;
    const bool toggle=TeamInput::switchKey(key,s,assigned);
    if(!toggle && !wheel) return false;
    if((!s.toggle && !keyDown(s.key)) || !game.visible()) return assigned;
    return team.onPress(now,key,toggle) || assigned;
}
} // namespace ib
