#pragma once
#include <windows.h>
#include <array>

namespace ib::host {
// Chain whatever L4N or another plugin installed before us. Never replace a
// whole table, or undo a newer handler when the plugin is unloaded.
struct Slot {
    void** address=nullptr;
    void* original=nullptr;
    void* thunk=nullptr;
    bool replace(void* oldValue,void* newValue) {
        DWORD old=0,unused;
        if(!VirtualProtect(address,sizeof(void*),PAGE_READWRITE,&old)) return false;
        auto previous=InterlockedCompareExchangePointer(address,newValue,oldValue);
        VirtualProtect(address,sizeof(void*),old,&unused);
        return previous==oldValue;
    }
    char detach() {
        if(!address) return '-';
        char result='?';
        __try {
            // Only undo our own write. A later plugin can own this entry
            // while still forwarding to our now inactive callback.
            if(*address==thunk && replace(thunk,original)) result='R';
            else {
                void* current=*address;
                result=current==original?'O':(current==thunk?'!':'C');
            }
        }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
        address=nullptr;
        return result;
    }
    bool attach(void* object,int index,void* route) {
        if(!object || !*static_cast<void***>(object)) return false;
        void** ptr=*static_cast<void***>(object)+index;
        if(ptr==address) return true;
        if(!*ptr || *ptr==route) return false;
        detach();
        address=ptr; original=*ptr; thunk=route;
        if(replace(original,route)) return true;
        address=nullptr;
        return false;
    }
};

// Preserve predecessors after detach. A later wrapper may still call the
// inactive forwarding route while the host winds down the client.
struct HookSet {
    Slot drawModel,resetDevice,presentDevice,setViewport,setTarget;
    Slot shutdownClient,endLevel,keyEvent;

    std::array<char,9> detach() {
        return {drawModel.detach(),setTarget.detach(),setViewport.detach(),
                presentDevice.detach(),keyEvent.detach(),resetDevice.detach(),
                endLevel.detach(),shutdownClient.detach(),0};
    }
};
} // namespace ib::host
