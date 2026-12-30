#pragma once
#include <windows.h>
#include <chrono>
#include <cstring>

namespace ib::host {
inline double seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
template<class F> F function(void* p) {
    F result;
    std::memcpy(&result,&p,sizeof(p));
    return result;
}
template<class R> R call(void* obj,int slot) {
    return function<R(__thiscall*)(void*)>((*static_cast<void***>(obj))[slot])(obj);
}
inline void* query(HMODULE mod,const char* name) {
    if(!mod) return nullptr;
    auto sym=GetProcAddress(mod,"CreateInterface");
    if(!sym) return nullptr;
    return function<void* (__cdecl*)(const char*,int*)>(reinterpret_cast<void*>(sym))(name,nullptr);
}

struct Interfaces {
    HMODULE engine=nullptr,client=nullptr,vstdlib=nullptr;
    void* api=nullptr;
    void* ui=nullptr;
    void* entities=nullptr;
    void* cvars=nullptr;
    void* model=nullptr;
    void* modelInfo=nullptr;
    void* files=nullptr;
    void* baseClient=nullptr;
    void* events=nullptr;

    bool visible() const {
        return api && call<bool>(api,26) && !call<bool>(api,28) && !call<bool>(api,11) &&
               !(ui && call<bool>(ui,2));
    }
};
} // namespace ib::host
