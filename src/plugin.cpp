#pragma warning(push)
#pragma warning(disable: 4100)
#include "sdk/l4n_plugin.h"
#pragma warning(pop)
#include "capture.h"
#include "device_session.h"
#include "hooks.h"
#include "portraits.h"
#include "update.h"
#include "version.h"
#include <windows.h>
#include <d3d9.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <mutex>

extern "C" IMAGE_DOS_HEADER __ImageBase;

// On process termination the CRT can run our static destructor after the
// graphics proxy has stopped. Never call back into it under the loader lock.
static bool processTerminating=false;
BOOL WINAPI DllMain(HINSTANCE,DWORD reason,LPVOID reserved) {
    if(reason==DLL_PROCESS_DETACH && reserved) processTerminating=true;
    return TRUE;
}

namespace ib {
namespace {
static_assert(sizeof(void*)==4,"L4N plugin ABI is x86");
using Device=IDirect3DDevice9;
using Present=HRESULT (WINAPI*)(Device*,const RECT*,const RECT*,HWND,const RGNDATA*);
using Reset=HRESULT (WINAPI*)(Device*,D3DPRESENT_PARAMETERS*);
using Viewport=HRESULT (WINAPI*)(Device*,const D3DVIEWPORT9*);
using Target=HRESULT (WINAPI*)(Device*,DWORD,IDirect3DSurface9*);
struct DrawInfo {
    Vec origin,angles;
    void* renderable;
    const void* model;
    const void* transforms[3];
    int flags,entity;
};
static_assert(offsetof(DrawInfo,flags)==44);
struct DrawState { const void* studioHdr; };
using ModelDraw=void (__fastcall*)(void*,void*,const DrawState*,const DrawInfo*,Mat34*);

using host::function;
using host::query;
host::Interfaces game;
host::HookSet hooks;
DeviceSession graphics;
FrameBuilder frames;
std::atomic<bool> stopping{false},dxvk{false};
std::atomic<unsigned> samples{0};

HRESULT WINAPI OnReset(Device* d,D3DPRESENT_PARAMETERS* params) {
    if(d==graphics.active) graphics.reset();
    return function<Reset>(hooks.resetDevice.original)(d,params);
}
HRESULT WINAPI OnTarget(Device* d,DWORD index,IDirect3DSurface9* target) {
    graphics.target(d,index,target);
    return function<Target>(hooks.setTarget.original)(d,index,target);
}
HRESULT WINAPI OnViewport(Device* d,const D3DVIEWPORT9* vp) {
    graphics.viewport(d,vp);
    return function<Viewport>(hooks.setViewport.original)(d,vp);
}
HRESULT WINAPI OnPresent(Device* d,const RECT* src,const RECT* dst,HWND wnd,const RGNDATA* dirty) {
    graphics.present(d);
    return function<Present>(hooks.presentDevice.original)(d,src,dst,wnd,dirty);
}
int __fastcall OnKeyEvent(void* self,void* edx,int down,int key,const char* binding) {
    if(self==game.baseClient && !stopping) {
        // Always forward releases, including +attack and +reload.
        if(!down) frames.input.release(key);
        __try {
            if(down==1 && frames.input.press(game,key,binding,host::seconds())) return 0;
        } __except(EXCEPTION_EXECUTE_HANDLER) { ++graphics.faults; }
    }
    return function<decltype(&OnKeyEvent)>(hooks.keyEvent.original)(self,edx,down,key,binding);
}

// L4N and other device wrappers finish installing Present/Reset after the
// creation notification. Chain them once, when the engine submits a model.
void bindDevice() {
    std::lock_guard lock(graphics.lock);
    auto device=graphics.waiting.exchange(nullptr);
    if(!device || stopping) return;
    if(!hooks.resetDevice.attach(device,16,reinterpret_cast<void*>(&OnReset))) {++graphics.faults;return;}
    const bool present=hooks.presentDevice.attach(device,17,reinterpret_cast<void*>(&OnPresent));
    const bool viewport=hooks.setViewport.attach(device,47,reinterpret_cast<void*>(&OnViewport));
    if(!present && !viewport) {hooks.resetDevice.detach();++graphics.faults;return;}
    if(viewport) hooks.setTarget.attach(device,37,reinterpret_cast<void*>(&OnTarget));
    graphics.active=device;
}
void __fastcall OnModel(void* self,void* edx,const DrawState* state,const DrawInfo* info,Mat34* bones) {
    // A foreign model or a different engine ABI must never prevent the real
    // draw. No engine-owned pointers to the matrices escape this call.
    Mat34* routed=bones;
    __try {
        if(self==game.model && graphics.waiting.load(std::memory_order_relaxed)) bindDevice();
        if(self==game.model && info && info->entity>0 && info->entity<=64 && !stopping)
            portraits::Observe(info->entity,info->renderable,info->model,game.modelInfo);
        if(self==game.model && !stopping && bones && state && info && (info->flags&1) &&
           !(info->flags&0x60000000) && state->studioHdr && graphics.active && game.api && game.entities) {
            const auto result=frames.capture(game,graphics.pending,state->studioHdr,info->model,routed);
            if(result==FrameBuilder::Result::Published) ++samples;
            else if(result==FrameBuilder::Result::InvalidView) ++graphics.faults;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { ++graphics.faults; routed=bones; }
    function<ModelDraw>(hooks.drawModel.original)(self,edx,state,info,routed);
}
// Optional local test trace. No file is opened during ordinary game use.
void traceCleanup(const char* stage,bool released,const char* slots) {
    wchar_t path[MAX_PATH]{};
    const auto n=GetEnvironmentVariableW(L"IB_LIFECYCLE_LOG",path,MAX_PATH);
    if(!n || n>=MAX_PATH) return;
    HANDLE file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return;
    char line[180];
    int size=std::snprintf(line,sizeof(line),"pid=%lu %s texture_released=%d slots=%s draws=%u errors=%u\r\n",
        GetCurrentProcessId(),stage,int(released),slots,graphics.draws.load(),graphics.faults.load());
    DWORD written;
    if(size>0 && size<int(sizeof(line))) WriteFile(file,line,size,&written,nullptr);
    CloseHandle(file);
}
void __fastcall OnLevelShutdown(void* self,void* edx) {
    auto original=function<decltype(&OnLevelShutdown)>(hooks.endLevel.original);
    if(self==game.baseClient && !stopping) {
        frames.resetLevel();
        bool released;
        {
            std::lock_guard lock(graphics.lock);
            released=graphics.resetLocked();
        }
        if(released) traceCleanup("LevelShutdown",true,"active");
    }
    original(self,edx);
}
void shutdown(bool fromClient) {
    if(stopping.exchange(true)) return;
    frames.stop();
    std::lock_guard lock(graphics.lock);
    graphics.waiting=nullptr;
    graphics.active=nullptr;
    const auto slots=hooks.detach();
    portraits::Clear();
    const bool released=graphics.resetLocked();
    if(fromClient) traceCleanup("Shutdown",released,slots.data());
}
void __fastcall OnShutdown(void* self,void* edx) {
    auto original=function<decltype(&OnShutdown)>(hooks.shutdownClient.original);
    if(self==game.baseClient) shutdown(true);
    original(self,edx);
}
void refreshLanguage() {
    if(stopping) return;
    if(!game.vstdlib) game.vstdlib=GetModuleHandleW(L"vstdlib.dll");
    if(!game.cvars) game.cvars=query(game.vstdlib,"VEngineCvar007");
    RefreshGameLanguage(game.cvars);
}
void connect() {
    if(stopping) return;
    if(!game.engine) game.engine=GetModuleHandleW(L"engine.dll");
    if(!game.client) game.client=GetModuleHandleW(L"client.dll");
    refreshLanguage();
    if(!game.api) game.api=query(game.engine,"VEngineClient013");
    if(!game.events) game.events=query(game.engine,"GAMEEVENTSMANAGER002");
    if(!game.model) game.model=query(game.engine,"VEngineModel016");
    if(!game.modelInfo) game.modelInfo=query(game.engine,"VModelInfoClient004");
    if(!game.files) game.files=query(GetModuleHandleW(L"filesystem_stdio.dll"),"VBaseFileSystem012");
    if(!game.ui) game.ui=query(game.engine,"VEngineVGui001");
    if(!game.entities) game.entities=query(game.client,"VClientEntityList003");
    if(!game.baseClient) game.baseClient=query(game.client,"VClient016");
    // IBaseClientDLL::LevelShutdown / Shutdown run before material-system
    // teardown. Leave the hooks available across ordinary map changes.
    if(game.baseClient && !hooks.shutdownClient.address &&
       hooks.shutdownClient.attach(game.baseClient,3,reinterpret_cast<void*>(&OnShutdown)))
        hooks.endLevel.attach(game.baseClient,6,reinterpret_cast<void*>(&OnLevelShutdown));
    if(hooks.shutdownClient.address && !hooks.keyEvent.address)
        hooks.keyEvent.attach(game.baseClient,19,reinterpret_cast<void*>(&OnKeyEvent));
    // A later plugin can clone the table and retain our callback as its
    // predecessor. Attaching over that clone would make a two-plugin cycle.
    if(!hooks.drawModel.address && game.model && game.api && game.entities)
        hooks.drawModel.attach(game.model,19,reinterpret_cast<void*>(&OnModel));
}
void diagnostic() {
    const auto r=graphics.pending.diagnostics();
    char msg[256];
    std::snprintf(msg,sizeof(msg),
        "Model %s  Entity %s  %s %s\n%s  Ulna %d  Arm %d  Hand %d\n"
        "HP %d +%d  Clip %d / %d\nSample %u  Depth %u\nOverlay %u  Errors %u\nUI %s",
        hooks.drawModel.address?"OK":"--",game.entities?"OK":"--",dxvk?"DXVK":"D3D9",
        graphics.active?"OK":"--",!samples?"Waiting":(r.separate?"Arms":"Weapon"),
        r.ulna,r.fore,r.hand,r.health,r.buffer,r.clip,r.reserve,samples.load(),graphics.draws.load(),
        graphics.overlays.load(),graphics.faults.load(),RenderMode());
    SetDiagnostics(msg);
}

class Plugin final: public IL4NPlugin {
public:
    Plugin() {
        SetDiagnosticProvider(diagnostic);
        SetUpdateProvider(update::MenuAction);
        wchar_t path[1024]{};
        DWORD n=GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase),path,1024);
        if(n>0 && n<1024) {
            auto base=std::wstring(path,n);
            base.resize(base.find_last_of(L'\\')+1);
            SetSettingsPath((base+L"IntelligentBracelet.ini").c_str());
        }
    }
    ~Plugin() override {
        if(!processTerminating) shutdown(false);
    }
    const char* GetName() override {return "IntelligentBracelet";}
    const char* GetVersion() override {return kVersion;}
    void OnModuleLoaded(const char* name,std::uintptr_t handle) override {
        if(!name || !handle) return;
        auto mod=reinterpret_cast<HMODULE>(handle);
        if(!_stricmp(name,"engine")) game.engine=mod;
        else if(!_stricmp(name,"client")) game.client=mod;
        else if(!_stricmp(name,"vstdlib")) game.vstdlib=mod;
        else return;
        if(graphics.active || graphics.waiting) connect();
    }
    void OnGameLaunch() override {
        update::Begin(GetSettings().autoCheckUpdates);
        ResetPlayerCache();
        connect();
    }
    void OnD3DDeviceCreated(void* ptr,bool isDxvk) override {
        auto device=static_cast<Device*>(ptr);
        if(!device || stopping) return;
        update::Begin(GetSettings().autoCheckUpdates);
        dxvk=isDxvk;
        connect();
        if(device==graphics.active || device==graphics.waiting) return;
        graphics.active=nullptr;
        graphics.reset();
        graphics.waiting=device;
        update::DeviceReady();
    }
    const char* RequestHudMenu(bool title) override {
        if(!title && !hooks.drawModel.address) connect();
        else refreshLanguage();
        return Menu(title);
    }
};
}
}

extern "C" __declspec(dllexport) IL4NPlugin* GetL4NPluginInstance() {
    static ib::Plugin plugin;
    return &plugin;
}

static_assert(sizeof(IB_OutputRequestV1)==32 && sizeof(IB_OutputStatusV1)==24);
extern "C" __declspec(dllexport) int32_t __cdecl IB_RequestOutputsV1(const IB_OutputRequestV1* r) {
    if(!r || r->size!=sizeof(*r) || !r->device) return IB_INVALID_ARGUMENT;
    std::unique_lock lock(ib::graphics.lock,std::try_to_lock);
    if(!lock) return IB_BUSY;
    if(ib::stopping || !ib::hooks.presentDevice.address || r->device!=ib::graphics.active)
        return IB_UNAVAILABLE;
    return ib::RequestOutputs(*r);
}
extern "C" __declspec(dllexport) int32_t __cdecl IB_GetOutputStatusV1(IB_OutputStatusV1* s) {
    if(!s || s->size!=sizeof(*s)) return IB_INVALID_ARGUMENT;
    std::unique_lock lock(ib::graphics.lock,std::try_to_lock);
    return lock ? ib::OutputStatus(*s) : IB_BUSY;
}
extern "C" __declspec(dllexport) int32_t __cdecl IB_CancelOutputsV1(uint64_t frameId) {
    std::unique_lock lock(ib::graphics.lock,std::try_to_lock);
    return lock ? ib::CancelOutputs(frameId) : IB_BUSY;
}
