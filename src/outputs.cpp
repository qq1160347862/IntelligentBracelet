#include "outputs.h"
#include "hologram.h"
#include <atomic>
#include <cstring>
#include <new>
#include <wrl/client.h>

namespace ib {
void OutputGeometry::start(SurfacePart part,const Plane& p,unsigned index) {
    if(count>=static_cast<unsigned>(SurfacePart::Count)) {invalid=true;return;}
    if(count) ranges[count-1].end=index;
    ranges[count++]={part,p,index,index,0,0,{}};
}
void OutputGeometry::shadows(unsigned first,unsigned end,const Vertex* vertices,Vec offset,ShadowFilter filter) {
    if(first==end || invalid || !count) return;
    ranges[count-1].end=end;
    unsigned shadow=first;
    for(unsigned i=0;i<count;++i) {
        auto& s=ranges[i];
        if(s.begin<first) continue;
        s.offset=(s.part==SurfacePart::Squad || s.part==SurfacePart::Rows)?offset*.32f:offset;
        s.shadowBegin=shadow;
        for(unsigned j=s.begin;j<s.end;j+=6)
            if(filter.casts(j,vertices[j])) shadow+=6;
        s.shadowEnd=shadow;
    }
    // castShadow rotates the copies to the front of this layer.
    for(unsigned i=0;i<count;++i) {
        auto& s=ranges[i];
        if(s.begin<first) continue;
        s.begin+=shadow-first;
        s.end+=shadow-first;
    }
}

namespace {
using Microsoft::WRL::ComPtr;
#include "TrackVS.inc"
#include "MaskPS.inc"
#include "MotionPS.inc"

struct PreviousPart {
    Plane plane;
    Vec offset;
    uint32_t signature;
    bool present;
};
struct History {
    uint64_t id;
    D3DVIEWPORT9 viewport;
    unsigned width,height,layout;
    int model;
    bool depth,reverse,layered;
    float view[4][4];
    PreviousPart parts[static_cast<unsigned>(SurfacePart::Count)];
    struct Quad {
        Vec corner[4];
        unsigned tag;
    };
    Quad particles[holo::limit];
    double clock;
};
struct TrackedVertex {
    Vertex v;
    Vec previous;
    float weight;
};
static_assert(sizeof(TrackedVertex)==56);
History history{};
OutputGeometry geometry{};
IB_OutputRequestV1 pending{};
IB_OutputStatusV1 status{sizeof(IB_OutputStatusV1),IB_SKIPPED,0,0,0};
std::atomic<bool> active{false};
bool consumed=false;
IDirect3DVertexShader9* trackVS=nullptr;
IDirect3DPixelShader9 *maskPS=nullptr,*motionPS=nullptr;
TrackedVertex* scratch=nullptr;
unsigned capacity=0;

template<class T> void release(T*& p) {
    T* old=p;
    p=nullptr;
    if(old) old->Release();
}
void releaseCache() {
    release(trackVS);
    release(maskPS);
    release(motionPS);
    delete[] scratch;
    scratch=nullptr;
    capacity=0;
}
void finish(int result,bool historyValid=false) {
    unsigned bits=0;
    if(result==IB_OK) {
        if(pending.motion) bits|=IB_MOTION;
        if(pending.reactive) bits|=IB_REACTIVE;
        if(pending.ui) bits|=IB_UI;
    } else history.id=0;
    status={sizeof(status),result,pending.frameId,bits,unsigned(historyValid && (bits&IB_MOTION))};
    release(pending.motion);
    release(pending.reactive);
    release(pending.ui);
    pending={};
}

struct Host {
    ComPtr<IDirect3DSurface9> color;
    D3DSURFACE_DESC desc{};
    D3DVIEWPORT9 vp{};
    RECT scissor{};

    bool check(const IB_OutputRequestV1& r,bool submitting) {
        auto d=r.device;
        D3DCAPS9 caps{};
        if(FAILED(d->GetRenderTarget(0,&color)) || !color || FAILED(color->GetDesc(&desc)) ||
           desc.MultiSampleType!=D3DMULTISAMPLE_NONE || FAILED(d->GetDeviceCaps(&caps))) return false;
        // Clear would affect every bound colour target, even with writes masked.
        for(DWORD i=1;i<caps.NumSimultaneousRTs;++i) {
            ComPtr<IDirect3DSurface9> other;
            const HRESULT hr=d->GetRenderTarget(i,&other);
            if(other || (FAILED(hr) && hr!=D3DERR_NOTFOUND)) return false;
        }
        for(auto s:{r.motion,r.reactive,r.ui}) {
            if(!s) continue;
            D3DSURFACE_DESC info{};
            if(s==color.Get() || FAILED(s->GetDesc(&info)) || info.Width!=desc.Width ||
               info.Height!=desc.Height) return false;
            if(!submitting) continue;
            ComPtr<IDirect3DDevice9> owner;
            ComPtr<IDirect3DSwapChain9> chain;
            if(info.Pool!=D3DPOOL_DEFAULT || !(info.Usage&D3DUSAGE_RENDERTARGET) ||
               info.MultiSampleType!=D3DMULTISAMPLE_NONE ||
               info.Format!=(s==r.motion?D3DFMT_G16R16F:D3DFMT_A8R8G8B8) ||
               FAILED(s->GetDevice(&owner)) || owner.Get()!=d ||
               SUCCEEDED(s->GetContainer(IID_PPV_ARGS(&chain)))) return false;
        }
        return submitting || (SUCCEEDED(d->GetViewport(&vp)) && SUCCEEDED(d->GetScissorRect(&scissor)));
    }
};

// A small content fingerprint per part, independent of camera movement.
// The atlas coordinates identify glyph/icon changes even at equal string lengths.
uint32_t signature(const OutputGeometry::Span& s,const Vertex* v) {
    uint32_t hash=s.end-s.begin;
    auto add=[&](uint32_t n){hash=(hash^n)*16777619u;};
    auto bits=[&](float value){uint32_t n;std::memcpy(&n,&value,4);add(n);};
    for(unsigned i=s.begin;i<s.end;i+=6) {
        add(v[i].c);
        if(v[i].shape==0 || v[i].shape==-14) {bits(v[i].u);bits(v[i].v);}
        else {bits(v[i].a);bits(v[i].b);}
        if(v[i].shape<-11) {bits(v[i].shape);bits(v[i].h);}
    }
    return hash;
}
bool temporal(const Host& host,const Frame& f,bool depth,unsigned layout,
              const Vertex* v,unsigned used,History& next,bool& valid) {
    if(!geometry.count || geometry.invalid) return false;
    geometry.ranges[geometry.count-1].end=used;
    next.id=pending.frameId;
    next.viewport=host.vp;
    next.width=host.desc.Width;
    next.height=host.desc.Height;
    next.model=f.modelChecksum;
    next.layout=layout;
    next.depth=depth;
    next.reverse=geometry.reverse;
    next.layered=f.settings.layered;
    next.clock=f.fx.time;
    std::memcpy(next.view,f.view.m,sizeof(next.view));
    valid=history.id && next.id==history.id+1 && !(pending.flags&IB_RESET_HISTORY) &&
          next.width==history.width && next.height==history.height && next.depth==history.depth &&
          next.model==history.model && next.layout==history.layout && next.reverse==history.reverse &&
          next.layered==history.layered && !std::memcmp(&next.viewport,&history.viewport,sizeof(host.vp));
    const bool needVertices=pending.reactive || (pending.motion && valid);
    if(needVertices && used>capacity) {
        const unsigned n=(used+511u)&~511u;
        auto buffer=new(std::nothrow) TrackedVertex[n];
        if(!buffer) return false;
        delete[] scratch;
        scratch=buffer;
        capacity=n;
    }
    for(unsigned i=0;i<geometry.count;++i) {
        const auto& s=geometry.ranges[i];
        if(s.end>used || s.begin>s.end || s.shadowEnd>used) return false;
        if(s.begin==s.end) continue;
        if(s.part==SurfacePart::Effects) {
            // A missing or recycled slot must never borrow another track's
            // motion. Keep the exact prior billboard corners for rotating dashes.
            // Mist and the sweep are translucent, so favour the reactive mask.
            if((s.end-s.begin)%6) return false;
            for(unsigned j=s.begin;j<s.end;j+=6) {
                const auto& a=v[j];
                const History::Quad* prior=nullptr;
                if(a.shape==holo::particle && !a.b) {
                    const unsigned tag=unsigned(a.h),id=tag&255u;
                    if(id>=holo::limit) return false;
                    next.particles[id]={{a.p,v[j+1].p,v[j+2].p,v[j+4].p},tag+1};
                    if(valid && history.particles[id].tag==tag+1 &&
                       next.clock>=history.clock && next.clock-history.clock<1)
                        prior=&history.particles[id];
                }
                if(!needVertices) continue;
                constexpr unsigned corners[]={0,1,2,2,3,0};
                for(unsigned k=0;k<6;k++)
                    scratch[j+k]={v[j+k],prior?prior->corner[corners[k]]:v[j+k].p,
                                  prior?.78f:-1.f};
            }
            continue;
        }
        const auto index=static_cast<unsigned>(s.part);
        auto& now=next.parts[index];
        now={s.plane,s.offset,pending.reactive?signature(s,v):0,true};
        // The divider's solid strips can change position without changing
        // their UVs or count. Mark each new tear pattern as changed content.
        if(pending.reactive && (s.part==SurfacePart::Divider || s.part==SurfacePart::Squad ||
           s.part==SurfacePart::Rows) && f.settings.digitalGlitch)
            now.signature^=f.fx.glitch*16777619u;
        if(pending.reactive && s.part==SurfacePart::Rows) {
            // Portraits and UTF-8 labels can change without moving in the atlas.
            const int first=std::max(0,int(f.scroll));
            const int end=std::min({f.roster.count,Roster::capacity,first+4});
            for(int n=first;n<end;++n) {
                now.signature=(now.signature^f.roster.rows[n].portrait)*16777619u;
                for(unsigned char c:f.roster.rows[n].name) {
                    if(!c) break;
                    now.signature=(now.signature^c)*16777619u;
                }
            }
        }
        if(!needVertices) continue;
        const auto& prev=history.parts[index];
        const auto& p=s.plane;
        const bool matched=valid && prev.present && p.x.len2()>1e-15f && p.y.len2()>1e-15f;
        // Reproject within each plane instead of matching dynamic triangle lists.
        // Form deltas so stationary points remain exactly stationary.
        const bool moving=matched && pending.motion;
        Vec dx{},dy{};
        if(moving) {
            dx=(prev.plane.x-p.x)*(1.f/p.x.len2());
            dy=(prev.plane.y-p.y)*(1.f/p.y.len2());
        }
        float weight=!matched?-1.f:(prev.signature==now.signature?.125f:1.f);
        auto fill=[&](unsigned begin,unsigned end,Vec origin,Vec old) {
            Vec delta=old-origin;
            for(unsigned j=begin;j<end;++j) {
                Vec q=v[j].p;
                if(moving) {
                    Vec local=q-origin;
                    q=q+delta+dx*local.dot(p.x)+dy*local.dot(p.y);
                }
                scratch[j]={v[j],q,weight};
            }
        };
        fill(s.begin,s.end,p.o,prev.plane.o);
        fill(s.shadowBegin,s.shadowEnd,p.o+s.offset,prev.plane.o+prev.offset);
    }
    return true;
}

bool prepare(IDirect3DDevice9* d,bool motion,bool tracked) {
    if((pending.ui || pending.reactive) && !maskPS &&
        FAILED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(outputMaskPS),&maskPS))) return false;
    if(motion && !motionPS &&
        FAILED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(outputMotionPS),&motionPS))) return false;
    if(tracked && !trackVS &&
        FAILED(d->CreateVertexShader(reinterpret_cast<const DWORD*>(outputTrackVS),&trackVS))) return false;
    return true;
}
bool outputPasses(IDirect3DDevice9* d,const Host& host,const Vertex* v,unsigned used,
                  bool moving,bool tracked,const float* previous) {
    const auto& vp=host.vp;
    auto pass=[&](IDirect3DSurface9* target,bool velocity,bool reactive) {
        if(!target) return true;
        if(FAILED(d->SetRenderTarget(0,target)) || FAILED(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0)))
            return false;
        if(velocity && !moving) return true; // Cold motion is exactly zero.
        const float params[]={reactive?1.f:0.f,.5f*vp.Width/host.desc.Width,-.5f*vp.Height/host.desc.Height,0};
        if(FAILED(d->SetViewport(&vp)) ||
           FAILED(d->SetRenderState(D3DRS_ALPHABLENDENABLE,!velocity)) ||
           FAILED(d->SetPixelShader(velocity?motionPS:maskPS)) ||
           FAILED(d->SetPixelShaderConstantF(8,params,1))) return false;
        const bool extended=velocity || reactive;
        const void* data=extended?static_cast<const void*>(scratch):static_cast<const void*>(v);
        return SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,used/3,data,
                                            extended?sizeof(TrackedVertex):sizeof(Vertex)));
    };
    // The UI mask needs only the already bound colour VS and original geometry.
    if(!pass(pending.ui,false,false)) return false;
    constexpr DWORD format=D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX3|
                           D3DFVF_TEXCOORDSIZE4(1)|D3DFVF_TEXCOORDSIZE4(2);
    if(tracked && (FAILED(d->SetFVF(format)) || FAILED(d->SetVertexShader(trackVS)) ||
                   FAILED(d->SetVertexShaderConstantF(4,previous,4)))) return false;
    return pass(pending.reactive,false,true) && pass(pending.motion,true,false);
}
} // namespace

int RequestOutputs(const IB_OutputRequestV1& r) {
    if(!r.frameId || (r.flags&~unsigned(IB_RESET_HISTORY)) ||
       (!r.motion && !r.reactive && !r.ui)) return IB_INVALID_ARGUMENT;
    if(pending.frameId || consumed) return IB_BUSY;
    if((r.motion && (r.motion==r.reactive || r.motion==r.ui)) ||
       (r.ui && r.ui==r.reactive) || !Host{}.check(r,true)) return IB_BAD_TARGET;
    pending=r;
    for(auto s:{r.motion,r.reactive,r.ui}) if(s) s->AddRef();
    status={sizeof(status),IB_PENDING,r.frameId,0,0};
    active.store(true,std::memory_order_release);
    return IB_OK;
}
int OutputStatus(IB_OutputStatusV1& out) {
    out=status;
    return IB_OK;
}
int CancelOutputs(uint64_t frameId) {
    if(!frameId || pending.frameId!=frameId) return IB_INVALID_ARGUMENT;
    finish(IB_CANCELLED);
    return IB_OK;
}
bool OutputsActive() {return active.load(std::memory_order_acquire);}
bool OutputsPending() {return pending.frameId!=0;}
OutputGeometry* TrackOutputs() {
    if(!pending.motion && !pending.reactive) return nullptr;
    geometry.count=0;
    geometry.invalid=false;
    return &geometry;
}
void DrawOutputs(IDirect3DDevice9* d,const Frame& f,bool depth,unsigned layout,
                 const Vertex* v,unsigned used) {
    consumed=true;
    Host host;
    if(pending.device!=d || !host.check(pending,false)) {finish(IB_BAD_TARGET);return;}
    History next{};
    bool valid=false;
    if((pending.motion || pending.reactive) && !temporal(host,f,depth,layout,v,used,next,valid)) {
        finish(IB_GPU_ERROR);
        return;
    }
    const bool moving=pending.motion && valid;
    const bool tracked=pending.reactive || moving;
    if(!prepare(d,moving,tracked)) {finish(IB_GPU_ERROR);return;}
    bool ok=outputPasses(d,host,v,used,moving,tracked,valid?history.view[0]:f.view.m[0]);
    // D3DSBT_ALL does not include render targets. RT0 also resets the viewport.
    if(FAILED(d->SetRenderTarget(0,host.color.Get()))) ok=false;
    if(FAILED(d->SetViewport(&host.vp))) ok=false;
    if(FAILED(d->SetScissorRect(&host.scissor))) ok=false;
    if(ok) history=next;
    finish(ok?IB_OK:IB_GPU_ERROR,ok && valid);
}
void EndOutputFrame() {
    if(pending.frameId) finish(IB_SKIPPED);
    if(!consumed) {
        // One idle frame retires the last history and all optional resources.
        history.id=0;
        releaseCache();
        active.store(false,std::memory_order_release);
    }
    consumed=false;
}
void ResetOutputs() {
    if(pending.frameId) finish(IB_CANCELLED);
    else if(status.result==IB_OK) status={sizeof(status),IB_CANCELLED,status.frameId,0,0};
    history.id=0;
    consumed=false;
    releaseCache();
    active.store(false,std::memory_order_release);
}
} // namespace ib
