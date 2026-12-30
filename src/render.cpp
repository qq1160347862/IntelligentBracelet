#include "render.h"
#include "ui/compose.h"
#include <windows.h>
#include <d3d9.h>
#include <atomic>
#include <cstring>
#include <wrl/client.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace ib {
namespace {
using Microsoft::WRL::ComPtr;
#include "layout.inc"
#include "wrist_vs.inc"
#include "wrist_ps.inc"
static_assert(sizeof(baked)/sizeof(Layout)==layoutCount);

// Device resources are owned only between first use and ResetGraphics.
// Avoid smart-pointer global destructors during process detach.
IDirect3DTexture9 *texture=nullptr,*distanceMap=nullptr;
RosterAtlas atlas;
IDirect3DVertexShader9* vertexShader=nullptr;
IDirect3DPixelShader9* pixelShader=nullptr;
enum class Mode { Waiting, Quality, Legacy, Fallback };
std::atomic<Mode> mode{Mode::Waiting};

bool upload(IDirect3DDevice9* device,IDirect3DTexture9*& out,int id,D3DFORMAT fmt) {
    const int side=id==101?1024:2048, levels=id==101?4:1;
    auto module=reinterpret_cast<HMODULE>(&__ImageBase);
    HRSRC res=FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
    if(!res || SizeofResource(module,res)!=(id==101?1392640u:2048u*2048u)) return false;
    const auto* alpha=static_cast<const BYTE*>(LockResource(LoadResource(module,res)));
    if(!alpha) return false;
    ComPtr<IDirect3DTexture9> temp,gpu;
    if(FAILED(device->CreateTexture(side,side,levels,0,fmt,D3DPOOL_SYSTEMMEM,&temp,nullptr)) ||
       FAILED(device->CreateTexture(side,side,levels,0,fmt,D3DPOOL_DEFAULT,&gpu,nullptr))) return false;
    for(int level=0;level<levels;level++) {
        D3DLOCKED_RECT lock;
        if(FAILED(temp->LockRect(level,&lock,nullptr,0))) return false;
        const int width=side>>level;
        for(int i=0;i<width;++i,alpha+=width) {
            BYTE* row=static_cast<BYTE*>(lock.pBits)+lock.Pitch*i;
            if(fmt==D3DFMT_A8) std::memcpy(row,alpha,width);
            else for(int j=0;j<width;++j) reinterpret_cast<DWORD*>(row)[j]=0xffffff|(DWORD(alpha[j])<<24);
        }
        if(FAILED(temp->UnlockRect(level))) return false;
    }
    if(FAILED(device->UpdateTexture(temp.Get(),gpu.Get()))) return false;
    out=gpu.Detach();
    return true;
}
bool prepareQuality(IDirect3DDevice9* d) {
    if(distanceMap) return true;
    ComPtr<IDirect3DVertexShader9> vs;
    ComPtr<IDirect3DPixelShader9> ps;
    if(FAILED(d->CreateVertexShader(reinterpret_cast<const DWORD*>(wristVS),&vs)) ||
       FAILED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(wristPS),&ps))) return false;
    if(!upload(d,distanceMap,102,D3DFMT_A8) && !upload(d,distanceMap,102,D3DFMT_A8R8G8B8)) return false;
    vertexShader=vs.Detach();
    pixelShader=ps.Detach();
    return true;
}
template<class T> void release(T*& ptr) {
    T* old=ptr;
    ptr=nullptr;
    if(old) old->Release();
}
void stopQuality(bool failed) {
    release(distanceMap);
    release(vertexShader);
    release(pixelShader);
    ResetLayout();
    mode=failed?Mode::Fallback:Mode::Waiting;
}

ui::DrawList batch{};
} // namespace

// The producer can read this without touching device resources. Publish
// failures even when a later early return prevents a colour draw.
bool QualityFallbackActive() {return mode.load()==Mode::Fallback;}

const char* RenderMode() {
    switch(mode.load()) {
        case Mode::Quality: return "RmlUi + HLSL";
        case Mode::Legacy: return "Compatibility";
        case Mode::Fallback: return "Compatibility (fallback)";
        default: return "Waiting";
    }
}
bool ResetGraphics() {
    ResetOutputs();
    bool released=texture!=nullptr;
    stopQuality(false);
    atlas.reset();
    release(texture);
    return released;
}

bool Render(IDirect3DDevice9* d,const Frame& f,bool useDepth) {
    if(!d) return false;
    if(!f.settings.quality && (distanceMap || QualityFallbackActive())) stopQuality(false);
    // Skip layout changes and lazy GPU setup for an invisible bracelet.
    if(f.scale<.1f || f.settings.overall.scale<=0) return true;
    const unsigned key=LayoutKey(f.checking,f.settings.status,
                                 f.hazards[0]!=Hazard::None || f.player.reserve>999);
    const Layout* layout=nullptr;
    if(f.settings.quality && !QualityFallbackActive()) {
        if(prepareQuality(d)) layout=RmlLayout(key);
        if(!layout) stopQuality(true);
    }
    const bool squad=f.checking && f.team>0 && f.settings.details.scale>0;
    if(squad) atlas.open(d);
    auto compose=[&](const Layout* active) {
        auto build=[&] {
            ui::compose(batch,f,active?*active:baked[key],active!=nullptr,
                        active?TrackOutputs():nullptr,squad && atlas.gpu?&atlas:nullptr);
        };
        build();
        // A failed name/portrait upload must not blank the whole wrist.
        // Rebuild without atlas-only quads and retry on the next visible frame.
        if(squad && atlas.gpu && !atlas.flush(d)) {
            atlas.reset();
            build();
        }
    };
    compose(layout);
    if(!batch.used) return true;
    if(!texture && !upload(d,texture,101,D3DFMT_A8R8G8B8)) return false;
    // Capture once per view and release immediately. A retained ALL block would
    // keep the game's old streams and default-pool resources alive across Reset.
    ComPtr<IDirect3DStateBlock9> state;
    if(FAILED(d->CreateStateBlock(D3DSBT_ALL,&state)) || FAILED(state->Capture())) return false;
    D3DMATRIX old[3]{},identity{},proj{};
    const D3DTRANSFORMSTATETYPE types[]={D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION};
    for(int i=0;i<3;i++) d->GetTransform(types[i],&old[i]);
    for(int i=0;i<4;i++) {
        identity.m[i][i]=1;
        for(int j=0;j<4;j++) proj.m[i][j]=f.view.m[j][i];
    }
    d->SetTransform(D3DTS_WORLD,&identity);
    d->SetTransform(D3DTS_VIEW,&identity);
    d->SetTransform(D3DTS_PROJECTION,&proj);
    d->SetStreamSourceFreq(0,1);
    auto rs=[&](D3DRENDERSTATETYPE s,DWORD n){d->SetRenderState(s,n);};
    rs(D3DRS_LIGHTING,FALSE); rs(D3DRS_FOGENABLE,FALSE); rs(D3DRS_STENCILENABLE,FALSE);
    rs(D3DRS_ZENABLE,useDepth?D3DZB_TRUE:D3DZB_FALSE); rs(D3DRS_ZWRITEENABLE,FALSE);
    rs(D3DRS_ZFUNC,D3DCMP_LESSEQUAL); rs(D3DRS_DEPTHBIAS,0); rs(D3DRS_SLOPESCALEDEPTHBIAS,0);
    rs(D3DRS_CULLMODE,D3DCULL_NONE); rs(D3DRS_CLIPPING,TRUE); rs(D3DRS_CLIPPLANEENABLE,0);
    rs(D3DRS_COLORWRITEENABLE,7); rs(D3DRS_SRGBWRITEENABLE,FALSE);
    rs(D3DRS_ALPHABLENDENABLE,TRUE); rs(D3DRS_ALPHATESTENABLE,FALSE);
    rs(D3DRS_BLENDOP,D3DBLENDOP_ADD); rs(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
    rs(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA); rs(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    rs(D3DRS_SCISSORTESTENABLE,FALSE); rs(D3DRS_FILLMODE,D3DFILL_SOLID);
    rs(D3DRS_SHADEMODE,D3DSHADE_GOURAUD); rs(D3DRS_VERTEXBLEND,D3DVBF_DISABLE);
    rs(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE); rs(D3DRS_WRAP0,0);
    d->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    d->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
    d->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
    d->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    d->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
    d->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
    d->SetTextureStageState(0,D3DTSS_RESULTARG,D3DTA_CURRENT);
    d->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0);
    d->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE);
    d->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
    d->SetTextureStageState(1,D3DTSS_ALPHAOP,D3DTOP_DISABLE);
    rs(D3DRS_WRAP1,0);
    for(DWORD slot=0;slot<(layout?(squad?3u:2u):1u);++slot) {
        d->SetSamplerState(slot,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(slot,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(slot,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(slot,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
        d->SetSamplerState(slot,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
        d->SetSamplerState(slot,D3DSAMP_MAXMIPLEVEL,0);
        d->SetSamplerState(slot,D3DSAMP_MIPMAPLODBIAS,0);
        d->SetSamplerState(slot,D3DSAMP_SRGBTEXTURE,FALSE);
    }
    auto draw=[&] {
        return d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,batch.used/3,batch.vertices,sizeof(Vertex));
    };
    constexpr DWORD base=D3DFVF_XYZ|D3DFVF_DIFFUSE;
    HRESULT result=E_FAIL;
    if(layout) {
        if(SUCCEEDED(d->SetFVF(base|D3DFVF_TEX2|D3DFVF_TEXCOORDSIZE4(1))) &&
           SUCCEEDED(d->SetVertexShader(vertexShader)) && SUCCEEDED(d->SetPixelShader(pixelShader)) &&
           SUCCEEDED(d->SetVertexShaderConstantF(0,f.view.m[0],4)) &&
           SUCCEEDED(d->SetVertexShaderConstantF(9,batch.hologram.basis[0],2)) &&
           SUCCEEDED(d->SetPixelShaderConstantF(11,batch.hologram.effects,2)) &&
           SUCCEEDED(d->SetTexture(0,distanceMap)) && SUCCEEDED(d->SetTexture(1,texture)) &&
           SUCCEEDED(d->SetTexture(2,squad?atlas.gpu:nullptr)))
            result=draw();
        if(FAILED(result)) {
            stopQuality(true);
            layout=nullptr;
            compose(nullptr);
        }
    }
    if(FAILED(result)) {
        if(SUCCEEDED(d->SetVertexShader(nullptr)) && SUCCEEDED(d->SetPixelShader(nullptr)) &&
           SUCCEEDED(d->SetTexture(0,texture)) && SUCCEEDED(d->SetFVF(base|D3DFVF_TEX1))) {
            if(!squad || !atlas.gpu) result=draw();
            else {
                // Only the fixed function pipeline needs texture switches.
                // Preserve the order of translucent layers and clipped rows.
                for(unsigned i=0;i<batch.used;) {
                    const bool roster=batch.vertices[i].shape==-14;
                    unsigned end=i+6;
                    while(end<batch.used && (batch.vertices[end].shape==-14)==roster) end+=6;
                    result=d->SetTexture(0,roster?atlas.gpu:texture);
                    if(FAILED(result)) break;
                    result=d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,(end-i)/3,batch.vertices+i,sizeof(Vertex));
                    if(FAILED(result)) break;
                    i=end;
                }
            }
        }
    }
    // Use the original coverage, depth test and captured host state. Failure
    // of an optional output must never change the colour pipeline or its mode.
    if(SUCCEEDED(result) && layout && OutputsPending())
        DrawOutputs(d,f,useDepth,key,batch.vertices,batch.used);
    const HRESULT restored=state->Apply();
    for(int i=0;i<3;i++) d->SetTransform(types[i],&old[i]);
    if(!QualityFallbackActive()) mode=layout?Mode::Quality:Mode::Legacy;
    return SUCCEEDED(result) && SUCCEEDED(restored);
}
} // namespace ib
