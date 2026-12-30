#pragma once
#include "frame_queue.h"
#include "render.h"
#include "host.h"
#include "outputs.h"
#include <atomic>

namespace ib {
// All D3D resource lifetime changes, optional output requests and submissions
// share this lock. Model capture holds only the queue lock, never both.
class DeviceSession {
    Frame current{};
    unsigned sinceView=3;
    bool inView=false, inside=false;

    void submit(IDirect3DDevice9* d,bool depth) {
        std::lock_guard guard(lock);
        if(d!=active || !pending.take(current,!depth,host::seconds())) return;
        inside=true;
        if(depth) {
            if(Render(d,current,true)) ++draws;
            else ++faults;
        } else if(SUCCEEDED(d->BeginScene())) {
            if(Render(d,current,false)) ++overlays;
            else ++faults;
            d->EndScene();
        } else ++faults;
        inside=false;
    }
    void finishView(IDirect3DDevice9* d) {
        inView=false;
        sinceView=0;
        submit(d,true);
    }
public:
    FrameQueue pending;
    std::mutex lock;
    std::atomic<IDirect3DDevice9*> active{nullptr},waiting{nullptr};
    std::atomic<unsigned> draws{0},overlays{0},faults{0};
    bool resetLocked() {
        pending.clear();
        inView=inside=false;
        sinceView=3;
        return ResetGraphics();
    }
    void reset() {
        std::lock_guard guard(lock);
        resetLocked();
    }
    // Source may defer viewport commit until the next draw. Take whichever
    // viewmodel boundary arrives first while the original depth is intact.
    void target(IDirect3DDevice9* d,DWORD index,IDirect3DSurface9* surface) {
        if(index==0 && surface && d==active && inView && !inside) finishView(d);
    }
    void viewport(IDirect3DDevice9* d,const D3DVIEWPORT9* vp) {
        if(!vp || d!=active || inside) return;
        const bool next=vp->MinZ<.001f && std::abs(vp->MaxZ-.1f)<.002f;
        if(inView && !next) finishView(d);
        inView=next;
    }
    void present(IDirect3DDevice9* d) {
        if(d!=active || inside) return;
        // Avoid stealing a deferred viewmodel sample on the multicore path.
        if(sinceView<3) ++sinceView;
        else submit(d,false);
        if(OutputsActive()) {
            std::lock_guard guard(lock);
            if(d==active) EndOutputFrame();
        }
    }
};
} // namespace ib
