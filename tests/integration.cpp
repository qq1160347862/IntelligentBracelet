// Offline L4N host. -gpu also exercises a real D3D9 device in a hidden window.
#pragma warning(push)
#pragma warning(disable: 4100)
#include "../sdk/l4n_plugin.h"
#pragma warning(pop)
#include "../src/player_abi.h"
#include "event_host.h"
#include "../src/pose.h"
#include "../src/team_input.h"
#include "../src/inspection.h"
#include "../src/input_router.h"
#include "../src/frame_queue.h"
#include <windows.h>
#include <d3d9.h>
#include "../sdk/ib_outputs.h"
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "user32.lib")

namespace {
using namespace ib::player_abi;
static_assert(sizeof(void*) == 4);

void check(bool condition, const char* what) {
    if (!condition) throw std::runtime_error(what);
}

void runtimeChecks() {
    using namespace ib;
    Frame f{},out{};
    TeamInput team;
    f.checking=true;
    f.qualityFallback=true;
    f.player.dual=true;
    f.player.capacity=15;
    f.settings.teamKey=VK_RBUTTON;
    team.update(f,1,true);
    const int key=TeamInput::button(VK_RBUTTON);
    check(team.onPress(1.03,key,true) && team.update(f,1.03,true) &&
          f.team==1 && f.detail==0 && f.settings.quality,"automatic fallback retains quality preference");
    WeaponBindings bindings;
    bindings.look[0]=VK_RBUTTON;
    bindings.walk=VK_RBUTTON;
    bindings.duck=VK_LCONTROL;
    auto down=[](int vk){return vk==VK_RBUTTON;};
    auto read=[&]{return bindings.read(team,f.settings.key,false,f.player,down);};
    auto state=read();
    Inspection hold;
    hold.begin(f,1.03,20,true,state.shove);
    check(!state.weaponLook && !state.shove && !state.walking && !hold.lockLeft,"page switch owns the right button");
    team.release(key);
    state=read();
    hold.begin(f,1.04,20,true,state.shove);
    check(state.shove && state.weaponLook && hold.lockLeft,"normal right button after switch release");
    check(state.walking && !state.crouched,"mapped slow walk");
    state=bindings.read(team,f.settings.key,false,f.player,[](int vk){return vk==VK_LCONTROL;});
    check(state.crouched && !state.walking,"mapped crouch");
    bindings.shove='Q';
    check(!read().shove,"a remapped shove must not poll the right button");

    FrameQueue queue;
    out.roster.rows[0].health=73;
    f.roster.count=1;
    f.roster.rows[0].health=57;
    f.beginSample();
    queue.push(f,1,{});
    check(queue.take(out,false,1) && !out.roster.count && !out.qualityFallback &&
          out.roster.rows[0].health==73,"unused roster rows were copied or count not reset");
    for(int i=1;i<=4;++i) {
        f.player.health=i;
        f.roster.count=i==4?Roster::capacity:i;
        f.roster.rows[f.roster.count-1].health=80+i;
        queue.push(f,2,{i});
    }
    f.roster.rows[Roster::capacity-1].health=0;
    check(queue.diagnostics().health==4 && queue.take(out,false,2) && out.player.health==2 &&
          out.roster.count==2 && out.roster.rows[1].health==82,"queue overflow and FIFO");
    check(queue.take(out,true,2) && out.player.health==4 && out.roster.count==Roster::capacity &&
          out.roster.rows[Roster::capacity-1].health==84 && !queue.take(out,false,2),"latest owned snapshot");
    queue.push(f,3,{});
    check(!queue.take(out,true,3.25),"stale frame");
    queue.push(f,4,{});
    queue.clear();
    check(!queue.take(out,false,4),"stale frame after clear");
    std::printf("Frame %zu bytes, base %zu, roster row %zu, unused rows skipped %zu bytes/copy\n",
        sizeof(Frame),sizeof(FrameData),sizeof(Teammate),sizeof(Teammate)*Roster::capacity);
}

void teamControls() {
    using ib::TeamInput;
    TeamInput input;
    ib::Frame f{};
    constexpr int down=TeamInput::wheelDown, up=TeamInput::wheelUp;
    const int toggle=TeamInput::button(f.settings.teamKey);
    check(toggle==110 && TeamInput::button(f.settings.key)==111 && f.settings.toggle &&
          up==112 && down==113, "Source MOUSE4/MOUSE5 and wheel codes");
    for(int key=1;key<up;++key) {
        const int vk=TeamInput::virtualKey(key);
        if(vk) check(TeamInput::matches(key,vk) && (TeamInput::button(vk)==key || key==51),
                     "recorded keys round trip through Windows VK");
    }
    check(TeamInput::button(VK_NUMPAD5)==42 && TeamInput::button(VK_RCONTROL)==84 &&
          TeamInput::button(VK_OEM_5)==61 && TeamInput::button(VK_TAB)==67 &&
          TeamInput::button(VK_LBUTTON)==107 && TeamInput::button(VK_RBUTTON)==108 &&
          TeamInput::button(VK_ESCAPE)==70 && !TeamInput::virtualKey(up) &&
          !TeamInput::virtualKey(down) && !TeamInput::virtualKey(-1), "keyboard and mouse mappings");
    constexpr auto custom=[] { ib::Settings s; s.teamKey=VK_RCONTROL; return s; }();
    static_assert(TeamInput::switchKey(84,custom,false) && TeamInput::switchKey(110,custom,true) &&
                  !TeamInput::switchKey(110,custom,false) && !TeamInput::switchKey(111,custom,true),
                  "custom team key remains active with native alias and inspection wins old MOUSE5 conflict");
    check(!input.update(f,0,false) && !input.onPress(.01,toggle,true), "ignore outside inspection");
    f.checking=true;
    f.roster.count=6;
    auto frame=[&](double now,bool accepting=true) {
        const bool needsData=input.update(f,now,accepting);
        if(needsData) input.scroll(f,now);
        return needsData;
    };
    check(!frame(1) && !input.onPress(1.01,down,false), "no roster query or wheel capture on detail page");
    check(input.onPress(1.02,toggle,true) && frame(1.02), "request roster on toggle");
    input.release(down);
    check(input.held(VK_XBUTTON1) && !input.held('E'), "consumed MOUSE4 cannot fire look-at poll");
    input.release(toggle);
    check(!input.held(VK_XBUTTON1), "release restores look-at poll");
    check(frame(1.08) && f.detail>0 && f.detail<1 && f.team==0, "detail leaves first");
    check(frame(1.15) && f.detail>0 && f.team>0 && f.team<1, "staggered page transition");
    const float detail=f.detail, team=f.team;
    check(input.onPress(1.15,toggle,true) && frame(1.15) && f.team==team && f.detail==detail,
          "continuous reversal");
    check(!input.onPress(1.16,down,false), "release wheel during return to details");
    check(!frame(1.431) && f.detail==1 && f.team==0, "detail restored in 280 ms");
    check(input.onPress(1.44,toggle,true) && frame(1.44) && frame(1.64) &&
          f.detail==0 && f.team>0 && f.team<1 && frame(1.721) &&
          f.team==1 && f.detail==0, "team settled in 280 ms");
    check(input.onPress(1.73,toggle,true) && frame(1.73) && frame(1.86) &&
          f.team>0 && f.detail>0 && !frame(2.011) && f.detail==1 && f.team==0,
          "full return in 280 ms");
    check(input.onPress(2.02,toggle,true) && frame(2.02) && frame(2.5) &&
          f.team==1 && f.detail==0, "team restored");
    check(!input.onPress(2.51,42,false), "ordinary button forwarded");
    check(input.onPress(2.52,down,false) && frame(2.52) && frame(2.69) &&
          f.scroll>.45f && f.scroll<.55f, "smooth one notch scroll");
    for(int i=0;i<8;i++) check(input.onPress(2.70,down,false), "consume wheel burst");
    check(frame(2.70) && frame(3.08) && f.scroll==3, "scroll bounds");
    check(input.onPress(3.09,up,false) && frame(3.09) && frame(3.48) && f.scroll==2, "scroll up");
    f.roster.count=2;
    check(frame(3.49) && f.scroll==0 && input.onPress(3.50,down,false), "passive page still blocks weapon cycle");
    check(frame(3.51,false) && !input.onPress(3.51,up,false), "interrupt immediately releases wheel");
    f.checking=false;
    check(!frame(3.53,false), "hidden roster sleeps");
    f.checking=true;
    check(frame(4) && f.team==1 && f.detail==0, "remember last page");
    check(!input.onPress(4.4,up,false), "stale capture cannot block wheel");
    f.settings.panelReveal=false;
    check(frame(4.41) && input.onPress(4.42,toggle,true) && !frame(4.42) &&
          f.team==0 && f.detail==1, "reveal disabled skips transition");
    f.settings.panelReveal=true;
    f.settings.quality=false;
    check(input.onPress(4.43,toggle,true) && frame(4.43) &&
          f.team==1 && f.detail==0, "compatibility mode skips transition");
    f.settings.details.scale=0;
    check(!frame(4.5) && !input.onPress(4.51,up,false), "disabled panel leaves input alone");
}

struct Service {
    std::uintptr_t* table = slots;
    std::uintptr_t slots[128]{};
    template<class F> void set(int slot, F fn) { slots[slot] = reinterpret_cast<std::uintptr_t>(fn); }
    template<class F> F get(int slot) const { return reinterpret_cast<F>(table[slot]); }
};
Service engine, gui, models, device, client, modelInfo;
fixture::EventHost events;
int nameReads=0;
const char* __fastcall modelName(void* self,void*,const void* model) {
    if(self!=&modelInfo) return nullptr;
    ++nameReads;
    return static_cast<const char*>(model);
}
int levelEnds=0, shutdowns=0;
void __fastcall levelEnd(void* self,void*) { if(self==&client) ++levelEnds; }
void __fastcall clientEnd(void* self,void*) { if(self==&client) ++shutdowns; }
int __fastcall input(void* self,void*,int down,int key,const char* binding) {
    return self==&client && binding && key==42 ? 9+down : -1;
}
constexpr int localIndex = 3;
bool __fastcall hidden(void*, void*) { return false; }
bool __fastcall inGame(void*, void*) { return true; }
int __fastcall localPlayer(void*, void*) { return localIndex; }
int __fastcall playerForUser(void*, void*, int user) { return user == 17 ? localIndex : 0; }
int projections = 0;
const float* __fastcall project(void*, void*) {
    static const float m[] = {0,-1.47f,0,0, 0,0,2.62f,0, 1,0,0,-1, 1,0,0,0};
    ++projections;
    return m;
}

struct PlayerData {
    int team = 2, life = 0, observer = 0, hp = 83;
};
RecvProp field(const char* name, int offset) {
    RecvProp p{};
    p.name = name;
    p.type = Integer;
    p.offset = offset;
    return p;
}
struct Network final : Networkable {
    RecvProp fields[4] = {
        field("m_iTeamNum", offsetof(PlayerData, team)),
        field("m_lifeState", offsetof(PlayerData, life)),
        field("m_iObserverMode", offsetof(PlayerData, observer)),
        field("m_iHealth", offsetof(PlayerData, hp))
    };
    RecvTable table{fields, 4, nullptr, "DT_TerrorPlayer", true, true};
    ClientClass cls{nullptr, nullptr, "CTerrorPlayer", &table, nullptr, 1};
    void* GetIClientUnknown() override { return nullptr; }
    const ClientClass* GetClientClass() override { return &cls; }
};
struct Entities final : EntityList {
    PlayerData player;
    Network network;
    int reads = 0;
    Networkable* GetClientNetworkable(int i) override { return i == localIndex ? &network : nullptr; }
    Networkable* GetClientNetworkableFromHandle(std::uint32_t) override { return nullptr; }
    void* GetClientUnknownFromHandle(std::uint32_t) override { return nullptr; }
    void* GetClientEntity(int i) override {
        if (i != localIndex) return nullptr;
        ++reads;
        return &player;
    }
    void* GetClientEntityFromHandle(std::uint32_t) override { return nullptr; }
} entities;

struct Bone {
    int name, parent;
    char padding[24];
    ib::Vec offset;
    char rest[172];
};
struct Header {
    int magic = 0x54534449, version = 49, checksum = 1234;
    char path[64] = "weapons\\arms\\v_arms_test.mdl";
    int length = sizeof(Header);
    char padding[76]{};
    int count = 4, start = 408;
    char rest[244]{};
    Bone bones[4]{};
    char names[4][64] = {"ValveBiped.Bip01_L_UpperArm", "ValveBiped.Bip01_L_Forearm",
                         "ValveBiped.Bip01_L_Hand", "ValveBiped.Bip01_L_Driven_ulna"};
    Header() {
        constexpr int parent[] = {-1,0,1,1};
        constexpr float lengthX[] = {0,10.907f,10.424f,6.868f};
        for (int i = 0; i < count; ++i) {
            bones[i].name = static_cast<int>(offsetof(Header, names)) + 64*i - start - 216*i;
            bones[i].parent = parent[i];
            bones[i].offset = {lengthX[i],0,0};
        }
    }
};
struct DrawState {
    const Header* header;
    void* unused[6]{};
};
struct ModelInfo {
    char unused[28]{};
    const void* model=nullptr;
    char transforms[12]{};
    int flags = 1, index = 17, rest[4]{};
};
static_assert(offsetof(Header, bones) == 408 && sizeof(Bone) == 216);
static_assert(offsetof(ModelInfo, flags) == 44);

int draws = 0, resets = 0, presents = 0, viewports = 0, targets = 0;
Service fakeSurface;
const DrawState* lastState = nullptr;
const ModelInfo* lastInfo = nullptr;
ib::Mat34* lastBones = nullptr;
void __fastcall draw(void* self, void*, const DrawState& state, const ModelInfo& info, ib::Mat34* bones) {
    if (self == &models) ++draws;
    lastState = &state;
    lastInfo = &info;
    lastBones = bones;
}
decltype(&draw) predecessor=nullptr;
void __fastcall laterDraw(void* self,void* edx,const DrawState& state,const ModelInfo& info,ib::Mat34* bones) {
    if(predecessor) predecessor(self,edx,state,info,bones);
}
HRESULT WINAPI reset(void* self, D3DPRESENT_PARAMETERS* params) {
    if (self == &device && params) ++resets;
    return S_OK;
}
HRESULT WINAPI present(void* self, const RECT*, const RECT*, HWND, const RGNDATA*) {
    if (self == &device) ++presents;
    return S_OK;
}
HRESULT WINAPI setTarget(void* self, DWORD index, IDirect3DSurface9* surface) {
    if (self == &device && !index && surface == reinterpret_cast<IDirect3DSurface9*>(&fakeSurface))
        ++targets;
    return S_FALSE; // Distinguish forwarding the original return value from always returning S_OK.
}
HRESULT WINAPI viewport(void* self, const D3DVIEWPORT9* vp) {
    if (self == &device && vp && vp->Width == 1280 && vp->MaxZ == .1f) ++viewports;
    return S_OK;
}

void installed(bool active) {
    check((client.get<decltype(&levelEnd)>(6)!=levelEnd)==active,"LevelShutdown slot");
    check((client.get<decltype(&clientEnd)>(3)!=clientEnd)==active,"Shutdown slot");
    const auto event=client.get<decltype(&input)>(19);
    check((event!=input)==active, "IN_KeyEvent slot");
    check(event(&client,nullptr,1,112,"invprev")==-1 &&
          event(&client,nullptr,1,113,"invnext")==-1 &&
          event(&client,nullptr,1,111,nullptr)==-1, "idle wheel and MOUSE5 forwarding");
    check(event(&client,nullptr,1,42,ib::TeamInput::binding)==(active?0:10) &&
          event(&client,nullptr,0,42,ib::TeamInput::binding)==9, "native action and release");
    check(event(&client,nullptr,1,42,"+reload")==10 &&
          event(&client,nullptr,0,42,"+attack2")==9, "idle key forwarding");
    check((models.get<decltype(&draw)>(19) != draw) == active, "DrawModelExecute slot");
    check((device.get<decltype(&reset)>(16) != reset) == active, "Reset slot");
    check((device.get<decltype(&present)>(17) != present) == active, "Present slot");
    check((device.get<decltype(&setTarget)>(37) != setTarget) == active, "SetRenderTarget slot");
    check((device.get<decltype(&viewport)>(47) != viewport) == active, "SetViewport slot");
}

std::string openMenu(const std::string& menu, const char* name) {
    const auto pos = menu.find(std::string("\"") + name + "\"");
    check(pos != menu.npos, name);
    const auto row = menu.substr(pos, menu.find('\n', pos) - pos);
    auto address = [&](const char* key) {
        const auto prefix = std::string("\"") + key + "\" \"0x";
        const auto start = row.find(prefix);
        check(start != row.npos, "missing menu data");
        return std::strtoul(row.c_str() + start + prefix.size(), nullptr, 16);
    };
    using Callback = const char* (__cdecl*)(void*);
    const auto select = reinterpret_cast<Callback>(address("callback"));
    const auto token = reinterpret_cast<void*>(address("user_data"));
    check(select && token, "invalid callback or token");
    const auto page = select(token);
    check(page && *page, "empty submenu");
    return page;
}
std::string report(IL4NPlugin& plugin) {
    const char* root = plugin.RequestHudMenu(false);
    check(root && *root, "missing L4N menu");
    return openMenu(openMenu(root, "诊断与重置"), "挂载状态");
}

void switchMode(IL4NPlugin& plugin, bool quality) {
    const char* root = plugin.RequestHudMenu(false);
    check(root && *root, "missing L4N menu");
    const auto page = openMenu(root, "渲染与分层");
    constexpr auto high = "渲染模式   质量", compat = "渲染模式   兼容";
    const auto changed = openMenu(page, quality ? compat : high);
    check(changed.find(quality ? high : compat) != changed.npos, "pipeline switch failed");
    check(changed.find("未保存") == changed.npos, "pipeline settings not saved");
}

void checkPipeline(IL4NPlugin& plugin, const char* expected = "UI RmlUi + HLSL") {
    const auto info = report(plugin);
    if (info.find(expected) == info.npos) {
        std::fprintf(stderr, "%s\n", info.c_str());
        throw std::runtime_error(std::string("expected pipeline: ") + expected);
    }
}

void submit(const Header& header, int flags, ib::Mat34* pose,const char* path=nullptr) {
    DrawState state{&header};
    ModelInfo info;
    info.flags = flags;
    info.model = path;
    const int before = draws;
    models.get<decltype(&draw)>(19)(&models, nullptr, state, info, pose);
    check(draws == before + 1 && lastState == &state && lastInfo == &info && lastBones == pose,
          "DrawModelExecute forwarding");
}
void armAt(float y) {
    static const Header arm;
    ib::Mat34 bones[4]{};
    constexpr float x[] = {4.093f,15,25.424f,21.868f};
    for (int i = 0; i < 4; ++i) bones[i] = {{{1,0,0,x[i]},{0,1,0,y},{0,0,1,-4}}};
    submit(arm, 1, bones);
}

struct GameCvars final : CvarSystem {
    ConVar language{};
    GameCvars() { language.name="cl_language"; language.text="schinese"; }
    const ConVar* FindVar(const char* name) override {
        return !std::strcmp(name, language.name) ? &language : nullptr;
    }
} gameCvars;

void exercise(IL4NPlugin& plugin, HMODULE host) {
    for (auto name : {"engine", "client", "vstdlib"})
        plugin.OnModuleLoaded(name, reinterpret_cast<std::uintptr_t>(host));
    gameCvars.language.text="english";
    check(!std::strcmp(plugin.RequestHudMenu(true),"IntelligentBracelet"),"first title follows game");
    plugin.OnGameLaunch();
    const auto english=openMenu(plugin.RequestHudMenu(false),"Diagnostics & Reset");
    const auto duration=openMenu(openMenu(english,"Version & Updates"),"Update tip duration");
    check(duration.find("Update tip duration   30 s")!=duration.npos,
          "first menu follows game");
    gameCvars.language.text="tchinese";
    check(!std::strcmp(plugin.RequestHudMenu(true),"智能手环 IntelligentBracelet"),"menu language refresh");
    plugin.OnD3DDeviceCreated(&device, false);
    check(device.get<decltype(&present)>(17)==present && device.get<decltype(&reset)>(16)==reset,
          "device callbacks must wait for the first model");
    submit(Header{},0,nullptr);
    installed(true);

    // Follow a complete L4N capture through the actual client hook. Each
    // run ends by restoring the isolated host's default inspection key.
    const auto event=client.get<decltype(&input)>(19);
    auto keyPage=openMenu(openMenu(plugin.RequestHudMenu(false),"编辑按钮"),"检视按键   MOUSE5");
    auto prompt=openMenu(keyPage,"录入新按键");
    check(event(&client,nullptr,1,42,"+reload")==0 && event(&client,nullptr,0,42,"+reload")==9,
          "candidate consumes only the press");
    check(event(&client,nullptr,1,70,nullptr)==0 && event(&client,nullptr,1,42,"+reload")==10,
          "Escape cancels recording and restores forwarding");
    openMenu(prompt,"取消录入（Esc）");
    prompt=openMenu(keyPage,"录入新按键");
    check(event(&client,nullptr,1,42,"+reload")==0 && event(&client,nullptr,0,42,"+reload")==9 &&
          event(&client,nullptr,1,2,"slot1")==-1, "pass confirmation through");
    keyPage=openMenu(prompt,"按下新键后选此项保存（同键交换）");
    check(keyPage.find("NUMPAD5")!=keyPage.npos, "menu key capture via IN_KeyEvent");
    openMenu(keyPage,"恢复此项默认值");

    // A later plugin may keep our callback as its predecessor in a cloned table.
    static Service later;
    auto* original = models.table;
    std::memcpy(later.slots, original, sizeof(later.slots));
    later.set(19, laterDraw);
    models.table = later.slots;
    plugin.OnGameLaunch();
    const bool untouched = models.get<decltype(&draw)>(19) == laterDraw;
    models.table = original;
    check(untouched, "repeated launch replaced a later plugin's model callback");
    installed(true);

    // Exercise D3D forwarding on an empty frame. Never present a queued bracelet.
    D3DPRESENT_PARAMETERS params{};
    D3DVIEWPORT9 vp{0,0,1280,720,0,.1f};
    resets = presents = viewports = targets = 0;
    check(device.get<decltype(&reset)>(16)(&device, &params) == S_OK && resets == 1, "Reset forwarding");
    check(device.get<decltype(&present)>(17)(&device, nullptr, nullptr, nullptr, nullptr) == S_OK &&
          presents == 1, "Present forwarding");
    check(device.get<decltype(&setTarget)>(37)(&device, 0, reinterpret_cast<IDirect3DSurface9*>(&fakeSurface)) ==
          S_FALSE && targets == 1, "SetRenderTarget forwarding");
    check(device.get<decltype(&viewport)>(47)(&device, &vp) == S_OK && viewports == 1, "SetViewport forwarding");

    Header arm, world;
    world.checksum++;
    strcpy_s(world.path, "weapons/w_rifle.mdl");
    ib::Mat34 bones[4]{};
    constexpr float x[] = {4.093f,15,25.424f,21.868f};
    for (int i = 0; i < 4; ++i) bones[i] = {{{1,0,0,x[i]},{0,1,0,3},{0,0,1,-4}}};
    submit(world, 1, bones);
    submit(arm, 0, bones);
    submit(arm, 1, nullptr);
    check(report(plugin).find("HP 83") == std::string::npos, "non-viewmodel pass unexpectedly matched");
    projections = entities.reads = 0;
    armAt(3);
    const auto info = report(plugin);
    if (info.find("HP 83") == info.npos) {
        std::fprintf(stderr, "%s\n", info.c_str());
        throw std::runtime_error("diagnostics missing survivor HP");
    }
    check(projections > 0 && entities.reads > 0, "no view projection or local player read");
    check(events.count == fixture::EventHost::expected, "client event subscription missing");
    events.emit("heal_success", 99); // foreign actor must not inject a card
    strcpy_s(arm.path,"survivors/custom/skin/1.mdl");
    ++arm.checksum;
    constexpr char hands[]="models/weapons/arms/v_arms_gambler_new.mdl";
    constexpr char body[]="models/survivors/survivor_gambler.mdl";
    projections=nameReads=0;
    submit(arm,1,bones,body);
    check(projections==0,"third-person draw incorrectly accepted");
    submit(arm,1,bones,hands);
    submit(arm,1,bones,hands);
    check(projections==2 && nameReads==2,"draw path override or model cache failed");
    submit(arm,1,bones,body);
    check(projections==2 && nameReads==3,"stale viewmodel classification");
    check(events.count == fixture::EventHost::expected, "duplicate client listener registration");
}

using Microsoft::WRL::ComPtr;
void dx(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
        std::fprintf(stderr, "%s failed with 0x%08lx\n", operation, static_cast<unsigned long>(hr));
        throw std::runtime_error(operation);
    }
}
unsigned counter(const std::string& info, const char* label) {
    const auto pos = info.find(label);
    check(pos != info.npos, label);
    return std::strtoul(info.c_str() + pos + std::strlen(label), nullptr, 10);
}

struct Gpu {
    static constexpr UINT width = 640, height = 360;
    static constexpr DWORD background = 0xff111823;
    static constexpr int indices[] = {16,17,37,47};
    HWND window = nullptr;
    ComPtr<IDirect3D9> api;
    ComPtr<IDirect3DDevice9> d;
    D3DPRESENT_PARAMETERS params{};
    void* original[_countof(indices)]{};
    ~Gpu() {
        d.Reset();
        api.Reset();
        if (window) DestroyWindow(window);
    }
    void open() {
        window = CreateWindowExW(0,L"STATIC",L"Bracelet offline test",WS_POPUP,0,0,width,height,
                                  nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        check(window != nullptr, "create hidden D3D9 window");
        api.Attach(Direct3DCreate9(D3D_SDK_VERSION));
        check(api.Get() != nullptr, "Direct3DCreate9");
        params.Windowed = TRUE;
        params.hDeviceWindow = window;
        params.BackBufferWidth = width;
        params.BackBufferHeight = height;
        params.BackBufferFormat = D3DFMT_X8R8G8B8;
        params.BackBufferCount = 1;
        params.SwapEffect = D3DSWAPEFFECT_COPY; // inspect the backbuffer after Present
        params.EnableAutoDepthStencil = TRUE;
        params.AutoDepthStencilFormat = D3DFMT_D16;
        params.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
        auto p = params;
        dx(api->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                             D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE,
                             &p,d.GetAddressOf()), "CreateDevice");
        auto** slots = *reinterpret_cast<void***>(d.Get());
        for (size_t i = 0; i < _countof(indices); ++i) original[i] = slots[indices[i]];
    }
    void checkSlots(bool active) const {
        auto** slots = *reinterpret_cast<void***>(d.Get());
        for (size_t i = 0; i < _countof(indices); ++i)
            check((slots[indices[i]] != original[i]) == active, "real D3D9 device callback");
    }
    template<class Visit>
    void readPixels(IDirect3DSurface9* target, D3DFORMAT format, Visit visit) const {
        ComPtr<IDirect3DSurface9> staging;
        dx(d->CreateOffscreenPlainSurface(width,height,format,D3DPOOL_SYSTEMMEM,
                                          staging.GetAddressOf(),nullptr), "create readback surface");
        dx(d->GetRenderTargetData(target,staging.Get()), "read back rendered pixels");
        D3DLOCKED_RECT rect{};
        dx(staging->LockRect(&rect,nullptr,D3DLOCK_READONLY), "LockRect");
        for (UINT row = 0; row < height; ++row) {
            const auto* data = reinterpret_cast<const DWORD*>(
                static_cast<const BYTE*>(rect.pBits) + rect.Pitch * row);
            for (UINT x = 0; x < width; ++x) visit(data[x],x);
        }
        dx(staging->UnlockRect(), "UnlockRect");
    }
    void inspectPixels(IDirect3DSurface9* target, float y, const char* pass, std::vector<DWORD>* rgb = nullptr) const {
        unsigned pixels = 0, sumX = 0;
        readPixels(target,D3DFMT_X8R8G8B8,[&](DWORD color, UINT x) {
            if (rgb) rgb->push_back(color & 0xffffffu);
            if ((color ^ background) & 0xffffffu) {
                ++pixels;
                sumX += x;
            }
        });
        std::printf("GPU %s y=%g pixels=%u centerX=%u\n",pass,y,pixels,pixels ? sumX / pixels : 0);
        if (!y) check(pixels == 0, "unexpected pixels on a blank target");
        else {
            check(pixels > 100 && pixels < width*height/4, "unexpected bracelet coverage");
            check(y > 0 ? sumX < pixels*(width/2-20) : sumX > pixels*(width/2+20),
                  "bracelet did not follow the wrist");
        }
    }
    void presentFrame() const {
        dx(d->Present(nullptr,nullptr,nullptr,nullptr), "Present");
    }
    enum class Pass { Depth, Overlay, Occluded, SwitchTarget };
    void frame(float y, Pass pass = Pass::Depth, std::vector<DWORD>* rgb = nullptr) {
        const bool overlay = pass == Pass::Overlay, occluded = pass == Pass::Occluded;
        ComPtr<IDirect3DSurface9> backbuffer, alternate;
        dx(d->GetRenderTarget(0,backbuffer.GetAddressOf()), "GetRenderTarget");
        if (pass == Pass::SwitchTarget) {
            dx(d->CreateRenderTarget(width,height,D3DFMT_X8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,
                                     alternate.GetAddressOf(),nullptr), "create alternate target");
            dx(d->ColorFill(alternate.Get(),nullptr,background), "clear alternate target");
        }
        dx(d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE), "disable scissor");
        dx(d->SetRenderState(D3DRS_COLORWRITEENABLE,15), "enable color channels");
        dx(d->Clear(0,nullptr,D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER,background,
                    occluded || overlay ? 0.f : 1.f,0), "Clear");
        // Make the host state deliberately different from the bracelet pipeline.
        constexpr DWORD fvf = D3DFVF_XYZ | D3DFVF_NORMAL;
        constexpr struct { D3DRENDERSTATETYPE state; DWORD value; } states[] = {
            {D3DRS_CULLMODE,D3DCULL_CW}, {D3DRS_ZENABLE,FALSE}, {D3DRS_ZWRITEENABLE,TRUE},
            {D3DRS_ALPHABLENDENABLE,FALSE}, {D3DRS_COLORWRITEENABLE,1},
            {D3DRS_SCISSORTESTENABLE,TRUE}, {D3DRS_LIGHTING,TRUE}
        };
        for (auto s : states) dx(d->SetRenderState(s.state,s.value), "set host render state");
        dx(d->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG2), "set stage");
        dx(d->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT), "set sampler");
        dx(d->SetFVF(fvf), "set vertex format");
        // Different values in both banks catch shader constants leaking into
        // the host, even when the next draw is a fixed-function one.
        float vs[48], ps[48];
        for (int i = 0; i < 48; ++i) {
            vs[i] = i + .125f;
            ps[i] = -i - .5f;
        }
        dx(d->SetVertexShaderConstantF(0,vs,12), "set host vertex constants");
        dx(d->SetPixelShaderConstantF(0,ps,12), "set host pixel constants");
        ComPtr<IDirect3DVertexBuffer9> stream;
        dx(d->CreateVertexBuffer(96,0,fvf,D3DPOOL_DEFAULT,stream.GetAddressOf(),nullptr), "vertex buffer");
        dx(d->SetStreamSource(0,stream.Get(),0,24), "set host stream");
        D3DMATRIX matrix{};
        matrix._11 = matrix._22 = matrix._33 = matrix._44 = 1;
        matrix._41 = 3.5f;
        constexpr D3DTRANSFORMSTATETYPE transforms[] = {D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION};
        for (auto t : transforms) dx(d->SetTransform(t,&matrix), "set host transform");

        dx(d->BeginScene(), "BeginScene");
        D3DVIEWPORT9 vp{0,0,width,height,0,overlay ? 1.f : .1f};
        dx(d->SetViewport(&vp), "viewmodel viewport");
        if (y) armAt(y);
        // A post-processing target can become active before the engine restores
        // the world viewport. Delayed rendering would paint the wrong surface.
        if (alternate) {
            dx(d->SetRenderTarget(0,alternate.Get()), "switch render target");
            ComPtr<IDirect3DSurface9> active;
            dx(d->GetRenderTarget(0,active.GetAddressOf()), "get active alternate target");
            check(active.Get() == alternate.Get(), "SetRenderTarget did not switch surfaces");
        }
        vp.MaxZ = 1;
        dx(d->SetViewport(&vp), "world viewport");
        if (alternate) dx(d->SetRenderTarget(0,backbuffer.Get()), "restore render target");
        dx(d->EndScene(), "EndScene");
        presentFrame();

        DWORD value = 0;
        for (auto s : states) {
            dx(d->GetRenderState(s.state,&value), "get render state");
            check(value == s.value, "render state changed");
        }
        dx(d->GetTextureStageState(0,D3DTSS_COLOROP,&value), "get stage");
        check(value == D3DTOP_SELECTARG2, "texture stage changed");
        dx(d->GetSamplerState(0,D3DSAMP_MINFILTER,&value), "get sampler");
        check(value == D3DTEXF_POINT, "sampler changed");
        dx(d->GetFVF(&value), "get vertex format");
        check(value == fvf, "vertex format changed");
        float constants[48]{};
        dx(d->GetVertexShaderConstantF(0,constants,12), "get vertex constants");
        check(!std::memcmp(vs,constants,sizeof(vs)), "vertex shader constants changed");
        dx(d->GetPixelShaderConstantF(0,constants,12), "get pixel constants");
        check(!std::memcmp(ps,constants,sizeof(ps)), "pixel shader constants changed");
        ComPtr<IDirect3DVertexShader9> vertexShader;
        ComPtr<IDirect3DPixelShader9> pixelShader;
        dx(d->GetVertexShader(vertexShader.GetAddressOf()), "get vertex shader");
        dx(d->GetPixelShader(pixelShader.GetAddressOf()), "get pixel shader");
        check(!vertexShader && !pixelShader, "bracelet shader still bound");
        ComPtr<IDirect3DVertexBuffer9> restored;
        UINT offset, stride;
        dx(d->GetStreamSource(0,restored.GetAddressOf(),&offset,&stride), "get stream");
        check(restored.Get() == stream.Get() && !offset && stride == 24, "vertex stream changed");
        dx(d->SetStreamSource(0,nullptr,0,0), "release host stream");
        ComPtr<IDirect3DBaseTexture9> texture;
        dx(d->GetTexture(0,texture.GetAddressOf()), "get texture");
        check(!texture, "texture leaked");
        for (auto t : transforms) {
            D3DMATRIX m{};
            dx(d->GetTransform(t,&m), "get transform");
            check(!std::memcmp(&m,&matrix,sizeof(m)), "transform changed");
        }
        D3DVIEWPORT9 current{};
        dx(d->GetViewport(&current), "get viewport");
        check(!std::memcmp(&current,&vp,sizeof(vp)), "viewport changed");
        ComPtr<IDirect3DSurface9> active;
        dx(d->GetRenderTarget(0,active.GetAddressOf()), "get restored target");
        check(active.Get() == backbuffer.Get(), "render target changed");
        inspectPixels(backbuffer.Get(),occluded ? 0.f : y,overlay ? "overlay" : alternate ? "old RT" : "depth",rgb);
        if (alternate) inspectPixels(alternate.Get(),0,"alternate RT");
    }
    void exercise(IL4NPlugin& plugin) {
        plugin.OnD3DDeviceCreated(d.Get(),false);
        checkSlots(false);
        submit(Header{},0,nullptr);
        checkSlots(true);
        for (unsigned cycle = 1; cycle <= 2; ++cycle) {
            frame(4);
            checkPipeline(plugin);
            switchMode(plugin,false);
            frame(-4);
            checkPipeline(plugin,"UI Compatibility");
            switchMode(plugin,true);
            const auto before = counter(report(plugin),"Depth ");
            frame(4,Pass::SwitchTarget);
            checkPipeline(plugin);
            check(counter(report(plugin),"Depth ") == before + 1, "expected one draw on render target switch");
            frame(4,Pass::Occluded);
            // Simulate a wrapper omitting the viewmodel depth range for three presents.
            presentFrame();
            presentFrame();
            frame(-4,Pass::Overlay);
            armAt(4);
            auto p = params;
            dx(d->Reset(&p), "Reset");
            checkSlots(true);
            frame(0); // Reset must discard the queued arm and release default-pool objects.
            const auto info = report(plugin);
            check(counter(info,"Depth ") == 4*cycle && counter(info,"Overlay ") == cycle &&
                  counter(info,"Errors ") == 0, "unexpected real D3D9 diagnostic counters");
        }
    }
    void outputs(HMODULE dll, IL4NPlugin& plugin) {
        IB_RequestOutputsV1Fn request{};
        IB_GetOutputStatusV1Fn query{};
        IB_CancelOutputsV1Fn cancel{};
        auto proc = GetProcAddress(dll,"IB_RequestOutputsV1");
        std::memcpy(&request,&proc,sizeof(proc));
        proc = GetProcAddress(dll,"IB_GetOutputStatusV1");
        std::memcpy(&query,&proc,sizeof(proc));
        proc = GetProcAddress(dll,"IB_CancelOutputsV1");
        std::memcpy(&cancel,&proc,sizeof(proc));
        check(request && query && cancel, "missing D3D9 output exports");
        auto target = [&](D3DFORMAT format, UINT w = width) {
            ComPtr<IDirect3DSurface9> surface;
            dx(d->CreateRenderTarget(w,height,format,D3DMULTISAMPLE_NONE,0,FALSE,
                                     surface.GetAddressOf(),nullptr), "create output surface");
            return surface;
        };
        auto motion = target(D3DFMT_G16R16F), reactive = target(D3DFMT_A8R8G8B8), ui = target(D3DFMT_A8R8G8B8);
        auto coverage = [&](IDirect3DSurface9* surface) {
            unsigned count = 0;
            readPixels(surface,D3DFMT_A8R8G8B8,[&](DWORD pixel, UINT) {
                if (pixel & 0xff0000u) ++count;
            });
            check(count < width*height/4, "mask background not cleared");
            return count;
        };
        auto strength = [&](IDirect3DSurface9* surface) {
            unsigned sum=0;
            readPixels(surface,D3DFMT_A8R8G8B8,[&](DWORD p,UINT){sum+=(p>>16)&255u;});
            return sum;
        };
        auto checkMotion = [&](bool moving) {
            unsigned nonzero = 0, left = 0;
            readPixels(motion.Get(),D3DFMT_G16R16F,[&](DWORD pixel, UINT) {
                if (pixel & 0x7fff7fffu) ++nonzero; // ignore signed zero
                // The wrist moves right ~40 px. Previous - current U is about -0.06.
                const auto u = pixel & 0xffffu;
                if (u >= 0xa800u && u < 0xb000u) ++left; // FP16 (-0.125, -0.03125]
            });
            std::printf("GPU motion moving=%d nonzero=%u expected U=%u\n",moving,nonzero,left);
            check(moving ? left > 100 && nonzero < width*height/4 : nonzero == 0, "wrong UV motion");
        };
        constexpr unsigned all = IB_MOTION | IB_REACTIVE | IB_UI;
        IB_OutputRequestV1 r{sizeof(r),0,1,d.Get(),nullptr,nullptr,nullptr};
        auto expect = [&](int result, unsigned written = 0, unsigned history = 0) {
            IB_OutputStatusV1 status{};
            status.size = sizeof(status);
            check(query(&status) == IB_OK, "query output status");
            std::printf("GPU outputs frame=%llu result=%d written=%u history=%u\n",
                        status.frameId,status.result,status.written,status.historyValid);
            check(status.frameId == r.frameId && status.result == result &&
                  status.written == written && status.historyValid == history, "unexpected frame output status");
        };
        // Keep the RGB comparison and the stationary reference free of time-dependent effects.
        auto toggleSpin = [&](const char* label) {
            openMenu(openMenu(plugin.RequestHudMenu(false),"外观与颜色"),label);
        };
        auto toggleEffect = [&](const char* label,bool scan=false) {
            const auto rendering = openMenu(plugin.RequestHudMenu(false),"渲染与分层");
            auto menu = openMenu(rendering,"全息特效");
            if(scan) menu = openMenu(menu,"扫描设置");
            const auto changed = openMenu(menu,label);
            check(changed.find("未保存") == changed.npos,"effect settings not saved");
        };
        const auto style=openMenu(plugin.RequestHudMenu(false),"外观与颜色");
        check(style.find("主题")==style.npos,"obsolete theme selector");
        const auto rendering=openMenu(plugin.RequestHudMenu(false),"渲染与分层");
        const auto scans=openMenu(openMenu(rendering,"全息特效"),"扫描设置");
        auto intensity=openMenu(scans,"扫描线强度");
        intensity=openMenu(intensity,"10倍    + 1倍");
        check(intensity.find("扫描线强度   11倍")!=intensity.npos &&
              intensity.find("未保存")==intensity.npos,"scanline strength edit");
        intensity=openMenu(intensity,"恢复此项默认值");
        check(intensity.find("扫描线强度   10倍")!=intensity.npos,"restore scanline strength");
        toggleSpin("自动旋转   开");
        toggleEffect("粒子场   开");
        toggleEffect("信息层故障干扰   开");
        toggleEffect("全息扫描线   开",true);
        toggleEffect("扫描波   开",true);
        std::vector<DWORD> baseline, withOutputs;
        frame(4,Pass::SwitchTarget,&baseline);
        check(request(&r) < 0, "accepted empty output request");
        r.motion = ui.Get();
        check(request(&r) < 0, "accepted mask format for motion");
        r.motion = motion.Get();
        r.ui = r.reactive = ui.Get();
        check(request(&r) < 0, "accepted aliased masks");
        r.reactive = reactive.Get();
        auto invalid = r;
        invalid.size -= 4;
        check(request(&invalid) < 0, "accepted truncated output request");
        {
            auto halfSize = target(D3DFMT_A8R8G8B8,width/2);
            invalid = r;
            invalid.ui = halfSize.Get();
            check(request(&invalid) < 0, "accepted wrong output dimensions");
            ComPtr<IDirect3DSurface9> saved;
            dx(d->GetRenderTarget(0,saved.GetAddressOf()), "save host target");
            dx(d->SetRenderTarget(0,ui.Get()), "bind conflicting target");
            const auto conflict = request(&r);
            dx(d->SetRenderTarget(0,saved.Get()), "restore host target");
            check(conflict < 0, "accepted active host target");
        }
        check(request(&r) == IB_OK && request(&r) < 0, "duplicate output request");
        expect(IB_PENDING);
        frame(4,Pass::SwitchTarget,&withOutputs);
        expect(IB_OK,all);
        check(baseline == withOutputs, "output passes changed bracelet RGB");
        check(coverage(ui.Get()) > 100 && coverage(reactive.Get()) > 100, "missing mask coverage");
        check(strength(ui.Get()) == strength(reactive.Get()), "cold reactive coverage");
        checkMotion(false);

        ++r.frameId;
        check(request(&r) == IB_OK, "request static outputs");
        frame(4);
        expect(IB_OK,all,1);
        checkMotion(false);
        const auto stable=strength(reactive.Get());
        check(stable>0 && stable<strength(ui.Get())/2,"stable pixels remained highly reactive");

        // Restrict the particle assertions to pixels outside the static dial and its
        // shadows. An unrelated movement or a nonempty base mask cannot pass them.
        auto readMask = [&](IDirect3DSurface9* surface) {
            std::vector<BYTE> mask;
            mask.reserve(width*height);
            readPixels(surface,D3DFMT_A8R8G8B8,[&](DWORD p,UINT){mask.push_back(BYTE(p >> 16));});
            return mask;
        };
        const auto dial = readMask(ui.Get());
        toggleEffect("粒子场   关");
        for (int sample=0; sample<2; ++sample) {
            if (sample) Sleep(40); // advance the plug-in clock at a fixed camera and wrist
            ++r.frameId;
            check(request(&r) == IB_OK,"request particle outputs");
            std::vector<DWORD> particles;
            frame(4,Pass::Depth,&particles);
            expect(IB_OK,all,1);
            if (!sample) checkMotion(false); // new IDs have no valid previous position
            const auto uiMask = readMask(ui.Get()), reactiveMask = readMask(reactive.Get());
            unsigned visible=0, responsive=0, moving=0;
            size_t i=0;
            readPixels(motion.Get(),D3DFMT_G16R16F,[&](DWORD velocity,UINT) {
                if (!dial[i] && uiMask[i] && particles[i]!=baseline[i]) {
                    ++visible;
                    if (reactiveMask[i]) ++responsive;
                    if (velocity & 0x7fff7fffu) ++moving;
                }
                ++i;
            });
            std::printf("GPU particles sample=%d visible=%u reactive=%u moving=%u\n",
                        sample,visible,responsive,moving);
            check(visible && responsive,"missing particle RGB or masks outside the dial");
            if (sample) check(moving>0,"orbit particles have no independent motion");
        }
        toggleEffect("粒子场   开");
        ++r.frameId;
        check(request(&r)==IB_OK,"request after deactivating particles");
        std::vector<DWORD> restored;
        frame(4,Pass::Depth,&restored);
        expect(IB_OK,all,1);
        checkMotion(false);
        check(restored==baseline && readMask(ui.Get())==dial,"particle remnants after deactivation");

        ++r.frameId;
        check(request(&r) == IB_OK, "request consecutive outputs");
        frame(2);
        expect(IB_OK,all,1);
        checkMotion(true);
        ++r.frameId;
        r.flags = IB_RESET_HISTORY;
        check(request(&r) == IB_OK, "request history reset");
        frame(4);
        expect(IB_OK,all);
        checkMotion(false);

        r.frameId += 2;
        r.flags = 0;
        check(request(&r) == IB_OK, "request after a frame ID gap");
        frame(2);
        expect(IB_OK,all);
        checkMotion(false);

        // Skip one real Present, keeping frame IDs consecutive to catch stale history.
        frame(4);
        ++r.frameId;
        r.ui = r.reactive = nullptr;
        check(request(&r) == IB_OK,"request motion after idle frame");
        frame(4);
        expect(IB_OK,IB_MOTION);
        checkMotion(false);
        ++r.frameId;
        check(request(&r) == IB_OK,"request motion alone");
        frame(2);
        expect(IB_OK,IB_MOTION,1);
        checkMotion(true);

        ++r.frameId;
        r.motion = nullptr;
        r.reactive = reactive.Get();
        check(request(&r) == IB_OK,"request reactive alone");
        frame(4);
        expect(IB_OK,IB_REACTIVE);
        check(strength(reactive.Get())>0,"empty standalone reactive mask");
        ++r.frameId;
        switchMode(plugin,false);
        const auto savedMask=strength(reactive.Get());
        check(request(&r)==IB_OK,"request in compatibility mode");
        frame(4);
        expect(IB_SKIPPED);
        check(savedMask==strength(reactive.Get()),"compatibility draw corrupted reactive target");
        switchMode(plugin,true);

        ++r.frameId;
        r.ui=ui.Get();
        r.motion = r.reactive = nullptr;
        const auto untouched = coverage(reactive.Get());
        check(request(&r) == IB_OK, "request UI only");
        frame(4,Pass::Occluded);
        expect(IB_OK,IB_UI);
        check(!coverage(ui.Get()) && coverage(reactive.Get()) == untouched, "occlusion or mask isolation");
        ++r.frameId;
        r.ui = nullptr;
        r.reactive = reactive.Get();
        check(request(&r) == IB_OK, "request blank frame");
        frame(0);
        expect(IB_SKIPPED);
        check(coverage(reactive.Get()) == untouched, "blank frame touched the reactive mask");
        ++r.frameId;
        check(request(&r) == IB_OK && cancel(r.frameId) == IB_OK, "cancel pending output");
        expect(IB_CANCELLED);
        ++r.frameId;
        check(request(&r) == IB_OK && cancel(r.frameId) == IB_OK, "immediate request after cancellation");
        frame(4);
        check(coverage(reactive.Get()) == untouched, "cancelled frame touched the reactive mask");
        ++r.frameId;
        check(request(&r) == IB_OK, "request before device reset");
        motion.Reset();
        reactive.Reset();
        ui.Reset();
        auto p = params;
        dx(d->Reset(&p), "pending outputs released before Reset");
        expect(IB_CANCELLED);
        toggleEffect("粒子场   关");
        toggleEffect("信息层故障干扰   关");
        toggleEffect("全息扫描线   关",true);
        toggleEffect("扫描波   关",true);
        toggleSpin("自动旋转   关");
    }
};

// Menu changes are saved next to the DLL. Keep the build's own INI intact,
// and start both the binding and GPU tests with the same defaults on every run.
struct TestPlugin {
    std::wstring path = L".\\build\\IntelligentBracelet.dll";
    std::wstring dir;
    void isolate() {
        const auto unique = L".\\build\\host-" + std::to_wstring(GetCurrentProcessId()) +
                            L"-" + std::to_wstring(GetTickCount64());
        check(CreateDirectoryW(unique.c_str(),nullptr) != FALSE, "create test directory");
        dir = unique;
        const auto source = path;
        path = dir + L"\\IntelligentBracelet.dll";
        check(CopyFileW(source.c_str(),path.c_str(),TRUE) != FALSE, "stage host test DLL");
    }
    ~TestPlugin() {
        if (dir.empty()) return;
        DeleteFileW((dir + L"\\IntelligentBracelet.ini").c_str());
        DeleteFileW((dir + L"\\IntelligentBracelet.dll").c_str());
        RemoveDirectoryW(dir.c_str());
    }
};
} // namespace

extern "C" __declspec(dllexport) void* __cdecl CreateInterface(const char* name, int* status) {
    void* instance = nullptr;
    if (!std::strcmp(name, "VEngineClient013")) instance = &engine;
    if (!std::strcmp(name, "GAMEEVENTSMANAGER002")) instance = &events;
    if (!std::strcmp(name, "VEngineVGui001")) instance = &gui;
    if (!std::strcmp(name, "VEngineModel016")) instance = &models;
    if (!std::strcmp(name, "VModelInfoClient004")) instance = &modelInfo;
    if (!std::strcmp(name, "VClientEntityList003")) instance = &entities;
    if (!std::strcmp(name, "VClient016")) instance = &client;
    if (!std::strcmp(name, "VEngineCvar007")) instance = &gameCvars;
    if (status) *status = instance ? 0 : 1;
    return instance;
}

int main(int argc, char** argv) {
    engine.set(9, playerForUser);
    engine.set(11, hidden);
    engine.set(12, localPlayer);
    engine.set(26, inGame);
    engine.set(28, hidden);
    engine.set(37, project);
    gui.set(2, hidden);
    models.set(19, draw);
    modelInfo.set(3, modelName);
    client.set(3, clientEnd);
    client.set(6, levelEnd);
    client.set(19, input);
    device.set(16, reset);
    device.set(17, present);
    device.set(37, setTarget);
    device.set(47, viewport);
    HMODULE dll = nullptr;
    TestPlugin test;
    Gpu gpu;
    try {
        runtimeChecks();
        teamControls();
        const bool testGpu = argc == 2 && !std::strcmp(argv[1], "-gpu");
        check(argc == 1 || testGpu, "usage: integration.exe [-gpu]");
        test.isolate();
        if (testGpu) gpu.open();
        auto host = GetModuleHandleW(nullptr);
        check(host && GetProcAddress(host, "CreateInterface"), "missing test host CreateInterface export");
        for (int load = 0; load < 2; ++load) {
            installed(false);
            dll = LoadLibraryW(test.path.c_str());
            check(dll != nullptr, "load build/IntelligentBracelet.dll");
            auto proc = GetProcAddress(dll, "GetL4NPluginInstance");
            GetL4NPluginInstanceFunc factory{};
            std::memcpy(&factory, &proc, sizeof(proc));
            check(factory != nullptr, "missing GetL4NPluginInstance");
            auto* plugin = factory();
            check(plugin && plugin->GetInterfaceVersion() == 2, "L4N plugin ABI");
            exercise(*plugin, host);
            if (testGpu) {
                gpu.exercise(*plugin);
                gpu.outputs(dll,*plugin);
            }
            // Leave a real DEFAULT-pool atlas alive before both a level
            // transition and a full shutdown, then Reset with hooks detached.
            if(testGpu) {
                gpu.frame(4);
                checkPipeline(*plugin);
            }
            client.get<decltype(&levelEnd)>(6)(&client,nullptr);
            check(levelEnds==load+1,"level shutdown forwarding");
            check(!events.listener, "event listener survived level shutdown");
            if(testGpu) {
                gpu.frame(-4);
                checkPipeline(*plugin);
            } else armAt(3);
            check(events.count == fixture::EventHost::expected, "listener not restored on next level");
            if(load==1) {
                predecessor=models.get<decltype(&draw)>(19);
                models.set(19,laterDraw);
                client.get<decltype(&clientEnd)>(3)(&client,nullptr);
                check(shutdowns==1,"client shutdown forwarding");
                check(!events.listener, "event listener survived client shutdown");
                check(models.get<decltype(&draw)>(19)==laterDraw,"shutdown replaced a newer model hook");
                armAt(3);
                check(!events.listener,"forwarding a late draw reactivated the client");
                predecessor=nullptr;
                models.set(19,draw);
                plugin->OnGameLaunch();
                plugin->OnD3DDeviceCreated(&device,false);
                installed(false);
                if(testGpu) {
                    gpu.checkSlots(false);
                    auto params=gpu.params;
                    dx(gpu.d->Reset(&params),"atlas released by Shutdown before unload");
                }
            }
            check(FreeLibrary(dll) != FALSE, "FreeLibrary");
            check(!events.listener, "event listener survived unload");
            dll = nullptr;
            installed(false);
            if (testGpu) {
                gpu.checkSlots(false);
                auto params=gpu.params;
                dx(gpu.d->Reset(&params),"atlas released after unload");
            }
        }
        std::puts("integration passed: L4N, model and D3D9 forwarding, HP 83, unload/reload");
        return 0;
    } catch (const std::exception& e) {
        if (dll) FreeLibrary(dll);
        std::fprintf(stderr, "Integration failed: %s\n", e.what());
        return 1;
    }
}
