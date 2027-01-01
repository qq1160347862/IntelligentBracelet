// Offline D3D9 integration test. Run from the project root after arm_fixture.py.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../src/pose.h"
#include "../src/render.h"
#include "../src/outputs.h"
#include "../src/ui/compose.h"
#include "../src/motion.h"
#include "../src/team_input.h"
#include "portrait_host.h"
#include <windows.h>
#include <d3d9.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <fcntl.h>
#include <io.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "user32.lib")

extern bool PaintPreview(IDirect3DDevice9* device, const void* mdl, const float* bones,
                         const float* projection, const float* zoomed, int mode, bool expectFallback,
                         float time=1.16f,float progress=1,bool animate=true);
extern void ResetPreview();

namespace {
using Microsoft::WRL::ComPtr;
using Pixels = std::vector<DWORD>;
constexpr UINT W = 1280, H = 720;
constexpr D3DVIEWPORT9 viewport{0, 0, W, H, 0, .1f};

void Require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void Check(HRESULT result, const char* where) {
    if (FAILED(result)) {
        std::fprintf(stderr, "%s: HRESULT %08lX\n", where, static_cast<unsigned long>(result));
        throw std::runtime_error(where);
    }
}

void CheckHazardGeometry() {
    using namespace ib;
    #include "layout.inc"
    auto list=std::make_unique<ui::DrawList>();
    for(bool checking:{false,true}) for(int pass=0;pass<=6;++pass) {
        Frame f{};
        f.view.forward={1,0,0}; f.view.right={0,1,0}; f.view.up={0,0,1};
        f.wrist={{20,0,0},f.view.forward,f.view.right,f.view.up};
        f.health=100; f.checking=checking;
        f.settings.bars.scale=f.settings.outer.scale=0;
        f.settings.quality=pass!=0; f.settings.layered=pass!=1;
        f.fx.glitch=pass>2?pass-2:0;
        f.player={100,100,0,27,30,154,1};
        f.player.kind=Throwable::Bile;
        f.player.upgrade=Upgrade::Fire;
        // Hold the layout fixed and reuse both sprites as inventory items.
        auto draw=[&] {
            OutputGeometry track{};
            ui::compose(*list,f,baked[LayoutKey(checking,true,true)],f.settings.quality,&track,nullptr);
            Require(!track.invalid && track.count,"missing hazard output ranges");
            return track.ranges[track.count-1];
        };
        const auto base=draw();
        std::vector<ib::Vertex> plain(list->vertices,list->vertices+list->used);
        f.hazards[0]=Hazard::Fire; f.hazards[1]=Hazard::Bile;
        const auto ammo=draw();
        Require(ammo.part==SurfacePart::Ammo && ammo.begin==base.begin && ammo.begin<plain.size() &&
                list->used>=plain.size()+12,"hazards shifted preceding layers");
        if(pass>=2)
            Require(ammo.shadowBegin==base.shadowBegin && ammo.shadowEnd==base.shadowEnd &&
                    ammo.shadowEnd>ammo.shadowBegin && ammo.end==list->used,"hazards changed shadow tracking");
        const auto extra=list->used-plain.size();
        Require(!std::memcmp(list->vertices,plain.data(),ammo.begin*sizeof(ib::Vertex)) &&
                !std::memcmp(list->vertices+ammo.begin+extra,plain.data()+ammo.begin,
                             (plain.size()-ammo.begin)*sizeof(ib::Vertex)),"hazards changed other sprites or shadows");
        for(size_t i=ammo.begin;i<ammo.begin+extra;++i)
            Require(list->vertices[i].c==0xffff301e || list->vertices[i].c==ui::tint(ui::healthText(f)),
                    "dark underlay on a fire or bile status icon");
    }
}

// Modes 18..22 share the camera, simulated time, pose and player data.
// Compare actual D3D9 colour pixels, including the text over the arm.
void CheckEffects(int mode,const Pixels& frame) {
    static Pixels plain;
    if(mode==18) { plain=frame; return; }
    if(mode<19 || mode>22) return;
    Require(plain.size()==frame.size(),"missing plain dial");
    unsigned changed=0, readings=0, peak=0;
    for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
        const DWORD a=plain[y*W+x],b=frame[y*W+x];
        if(!((a^b)&0xffffff)) continue;
        ++changed;
        if(x>=556 && x<=728 && y>=256 && y<=450) ++readings;
        for(unsigned shift:{0u,8u,16u}) {
            int delta=int((a>>shift)&255)-int((b>>shift)&255);
            peak=std::max(peak,unsigned(std::abs(delta)));
        }
    }
    std::printf("FX mode %d: %u changed, %u panel, peak %u\n",mode,changed,readings,peak);
    Require(changed>100,"effect has no visible coverage");
    if(mode==20) Require(peak>=120 && peak<=127,"unexpected default raster amplitude");
    if(mode==22) Require(readings==0,"particles crossed the reading panel");
}

struct Device {
    HWND window = CreateWindowExW(0, L"STATIC", L"Bracelet test", WS_POPUP, 0, 0, W, H,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ComPtr<IDirect3D9> api;
    ComPtr<IDirect3DDevice9> d;
    ComPtr<IDirect3DSurface9> target, staging;
    ComPtr<IDirect3DSurface9> motion, reactive, ui;
    uint64_t id=0;
    void Request() {
        auto allocate=[&](ComPtr<IDirect3DSurface9>& out,D3DFORMAT format) {
            if(out) return;
            ComPtr<IDirect3DTexture9> tex;
            Check(d->CreateTexture(W,H,1,D3DUSAGE_RENDERTARGET,format,D3DPOOL_DEFAULT,&tex,nullptr),
                  "output texture");
            Check(tex->GetSurfaceLevel(0,&out),"output level");
        };
        allocate(motion,D3DFMT_G16R16F);
        allocate(reactive,D3DFMT_A8R8G8B8);
        allocate(ui,D3DFMT_A8R8G8B8);
        IB_OutputRequestV1 r{sizeof(r),0,++id,d.Get(),motion.Get(),reactive.Get(),ui.Get()};
        Require(ib::RequestOutputs(r)==IB_OK,"request texture outputs");
    }
    void CheckOutputs(bool expected) {
        ib::EndOutputFrame();
        IB_OutputStatusV1 s{};
        Require(ib::OutputStatus(s)==IB_OK && s.frameId==id &&
                s.result==(expected?IB_OK:IB_SKIPPED) && s.written==(expected?7u:0u),
                "unexpected texture outputs");
    }

    void Open() {
        Require(window != nullptr, "hidden window");
        api.Attach(Direct3DCreate9(D3D_SDK_VERSION));
        Require(api.Get() != nullptr, "Direct3DCreate9");
        HRESULT status = D3DERR_NOTAVAILABLE;
        for (D3DFORMAT format : {D3DFMT_D24S8, D3DFMT_D16}) {
            D3DPRESENT_PARAMETERS params{};
            params.BackBufferWidth = W;
            params.BackBufferHeight = H;
            params.BackBufferFormat = D3DFMT_X8R8G8B8;
            params.SwapEffect = D3DSWAPEFFECT_DISCARD;
            params.hDeviceWindow = window;
            params.Windowed = TRUE;
            params.EnableAutoDepthStencil = TRUE;
            params.AutoDepthStencilFormat = format;
            status = api->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &params,
                d.ReleaseAndGetAddressOf());
            if (SUCCEEDED(status)) {
                std::fprintf(stderr,"D3D9 %ux%u %s\n", W, H, format == D3DFMT_D24S8 ? "D24S8" : "D16");
                break;
            }
        }
        Check(status, "CreateDevice");
        Check(d->GetRenderTarget(0, target.GetAddressOf()), "GetRenderTarget");
        Check(d->CreateOffscreenPlainSurface(W, H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM,
                                             staging.GetAddressOf(), nullptr), "staging surface");
    }

    Pixels Read() {
        Pixels pixels(W * H);
        Check(d->GetRenderTargetData(target.Get(), staging.Get()), "read backbuffer");
        D3DLOCKED_RECT lock{};
        Check(staging->LockRect(&lock, nullptr, D3DLOCK_READONLY), "lock readback");
        for (UINT y = 0; y < H; ++y)
            std::memcpy(pixels.data() + y * W, static_cast<const BYTE*>(lock.pBits) + y * lock.Pitch,
                        W * sizeof(DWORD));
        Check(staging->UnlockRect(), "unlock readback");
        return pixels;
    }

    ~Device() {
        if (d) ResetPreview();
        motion.Reset();
        reactive.Reset();
        ui.Reset();
        staging.Reset();
        target.Reset();
        d.Reset();
        api.Reset();
        if (window) DestroyWindow(window);
    }
};

using V = ib::Vec;
using Matrix = ib::Mat34;
struct Weights { float weight[3]; BYTE index[3], count; };
static_assert(sizeof(Matrix) == 48 && sizeof(V) == 12 && sizeof(Weights) == 16);

Matrix operator*(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (int i = 0; i < 3; ++i) {
        out.m[i][3] = a.m[i][3];
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 3; ++k)
                out.m[i][j] += a.m[i][k] * b.m[k][j];
    }
    return out;
}

V Point(const Matrix& m, V v) { return m.rotate(v) + m.col(3); }

V Skin(V point, const Weights& w, const std::vector<Matrix>& skin) {
    Require(w.count > 0 && w.count <= 3, "vertex bone count");
    V result{};
    float total = 0;
    for (int i = 0; i < w.count; ++i) {
        Require(w.index[i] < skin.size() && w.weight[i] >= 0, "vertex bone data");
        result = result + Point(skin[w.index[i]], point) * w.weight[i];
        total += w.weight[i];
    }
    Require(std::abs(total - 1.f) < .0001f && result.valid(), "invalid skinned vertex");
    return result;
}

// Source camera looks along +X. Preserve vertical FOV when expanding from 4:3.
const float sy = (4.f/3.f) / std::tan(27.f * 3.14159265f / 180.f);
const float sx = sy * H / W;
constexpr float depth = 4096.f / 4095.f;
const float clip[16] = {0,-sx,0,0,   0,0,sy,0,   depth,0,0,-depth,   1,0,0,0};

Matrix ArmPose() {
    const V forward = V{.78f, -.49f, .41f}.unit();
    const V left = V{0,0,1}.cross(forward).unit();
    const V up = forward.cross(left);
    const V wrist{24, .16f * 24 / sx, -.4f * 24 / sy};
    const V elbow = wrist - forward * 9.07f;
    return {{{forward.x, left.x, up.x, elbow.x},
             {forward.y, left.y, up.y, elbow.y},
             {forward.z, left.z, up.z, elbow.z}}};
}

struct Vertex { V position; DWORD color; };
struct Fixture {
    std::vector<BYTE> data;
    std::vector<Matrix> bones;
    std::vector<Vertex> vertices;

    template<class T> T Read(size_t offset) const {
        Require(offset <= data.size() && data.size() - offset >= sizeof(T), "truncated fixture");
        T result;
        std::memcpy(&result, data.data() + offset, sizeof(T));
        return result;
    }

    Fixture(const std::string& name, bool inspect) {
        std::ifstream file("build/fixtures/" + name + ".dat", std::ios::binary | std::ios::ate);
        Require(file.good(), "missing test data, run tools/arm_fixture.py first");
        const auto length = static_cast<std::streamsize>(file.tellg());
        Require(length > 0 && length < 16*1024*1024, "fixture size");
        data.resize(static_cast<size_t>(length));
        file.seekg(0);
        Require(file.read(reinterpret_cast<char*>(data.data()), length).good(), "fixture read");
        const size_t mdl = Read<UINT>(76), count = Read<UINT>(156), table = Read<UINT>(160);
        Require(count && count <= 256 && table + count * 216 <= mdl && mdl <= data.size(), "MDL layout");
        Matrix toWorld{};
        bool found = false;
        for (size_t i = 0; i < count; ++i) {
            size_t bone = table + i * 216;
            size_t str = bone + Read<UINT>(bone);
            constexpr char key[] = "ValveBiped.Bip01_L_Forearm";
            if (str < mdl && mdl - str >= sizeof(key) && !std::memcmp(data.data() + str, key, sizeof(key))) {
                toWorld = ArmPose() * Read<Matrix>(bone + 96); // poseToBone
                found = true;
                break;
            }
        }
        Require(found, "missing left forearm");
        for (size_t i = 0; i < count; ++i)
            bones.push_back(toWorld * Read<Matrix>(mdl + i * 48));
        const size_t faces = mdl + count * 48;
        const size_t n = Read<UINT>(faces);
        Require(n && n < 100000 && faces + 4 + n * 36 <= data.size(), "triangle layout");
        size_t weights = faces + 4 + n * 36;
        std::vector<Matrix> skin;
        if (inspect) {
            Require(weights + n * 3 * sizeof(Weights) == data.size(),
                    "missing skin weights, rerun tools/arm_fixture.py");
            ib::Rig rig{};
            ib::View view{};
            Require(rig.parse(data.data()) && view.init(clip), "inspect rig and camera");
            Require(rig.inspect(view, bones.data(), 20.f), "inspect frame 20");
            // Source vertices are in the model's bind space. Only the mesh
            // uses skinning matrices. PaintPreview receives bone-to-world.
            for (size_t i = 0; i < count; ++i)
                skin.push_back(bones[i] * Read<Matrix>(table + i * 216 + 96));
        }

        // The VTX list is clockwise. Average the normals at shared positions.
        using Key = std::array<float, 3>;
        auto key = [](V p) -> Key { return {p.x, p.y, p.z}; };
        std::map<Key, V> normals;
        for (size_t i = 0; i < n; ++i) {
            auto p = Read<std::array<V, 3>>(faces + 4 + i * 36);
            for (V& v : p) {
                v = inspect ? Skin(v, Read<Weights>(weights), skin) : Point(toWorld, v);
                weights += sizeof(Weights);
            }
            const V normal = (p[2]-p[0]).cross(p[1]-p[0]);
            for (V v : p) {
                V& sum = normals[key(v)];
                sum = sum + normal;
                vertices.push_back({v, 0});
            }
        }
        const V light = V{-.55f, .38f, .85f}.unit();
        for (auto& vertex : vertices) {
            V normal = normals[key(vertex.position)].unit();
            int value = static_cast<int>(69 + 96 * std::max(0.f, normal.dot(light)) + 14 * normal.z);
            vertex.color = D3DCOLOR_XRGB(value - 6, value, value + 6);
        }
    }

    void Draw(IDirect3DDevice9* d,const float* display,bool dark=false) const {
        Check(d->SetViewport(&viewport), "SetViewport");
        Check(d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1, 0), "Clear");
        Check(d->BeginScene(), "BeginScene arm");
        d->SetRenderState(D3DRS_LIGHTING, FALSE);
        d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        d->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        d->SetTexture(0, nullptr);
        d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        struct Background { float x, y, z, rhw; DWORD color; };
        Background quad[] = {
            {-.5f,-.5f,1,1,0xffc9d9e1}, {W-.5f,-.5f,1,1,0xff9cb3c1},
            {-.5f,H-.5f,1,1,0xff90a6b3}, {W-.5f,H-.5f,1,1,0xff728b9c}
        };
        if(dark) {
            quad[0].color=quad[1].color=0xff171d24;
            quad[2].color=quad[3].color=0xff0c1016;
        }
        Check(d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE), "background FVF");
        Check(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Background)), "background");
        d->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        d->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        D3DMATRIX projection{}, identity{};
        for (int i = 0; i < 4; ++i) {
            identity.m[i][i] = 1;
            for (int j = 0; j < 4; ++j) projection.m[i][j] = display[j*4+i];
        }
        d->SetTransform(D3DTS_WORLD, &identity);
        d->SetTransform(D3DTS_VIEW, &identity);
        d->SetTransform(D3DTS_PROJECTION, &projection);
        Check(d->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE), "arm FVF");
        Check(d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertices.size()/3),
                                 vertices.data(), sizeof(Vertex)), "arm mesh");
        Check(d->EndScene(), "EndScene arm");
    }
};

void Save(const std::string& path, Pixels pixels) {
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER image{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(image);
    file.bfSize = file.bfOffBits + W * H * 4;
    image.biSize = sizeof(image);
    image.biWidth = W;
    image.biHeight = -static_cast<LONG>(H);
    image.biPlanes = 1;
    image.biBitCount = 32;
    image.biCompression = BI_RGB;
    for (DWORD& p : pixels) p |= 0xff000000u;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&file), sizeof(file));
    out.write(reinterpret_cast<const char*>(&image), sizeof(image));
    out.write(reinterpret_cast<const char*>(pixels.data()), W * H * 4);
    out.close();
    Require(out.good(), "BMP write");
}

// Exercise the production clock and renderer together on a stationary arm.
// Normal test runs only read back key frames. Movie modes export both poses.
void SampleEffects(Device& device,Fixture& arm,const float* display,bool inspect,bool fallback,
                   std::ostream* movie,bool glitch) {
    ib::Frame f{};
    ib::Rig rig{};
    Require(rig.parse(arm.data.data()) && f.view.init(clip) &&
            f.wrist.locate(rig,arm.bones.data(),f.view),"response pose");
    std::memcpy(f.view.m,display,sizeof(f.view.m));
    auto& p=f.player;
    p={91,100,0,27,30,129,1};
    p.kind=ib::Throwable::Molotov;
    p.medical=ib::Medical::Kit;
    p.medicine=ib::Medicine::Pills;
    ib::Motion motion,control;
    auto* d=device.d.Get();
    auto paint=[&](const ib::Frame& frame,bool outputs) {
        if(outputs) device.Request();
        arm.Draw(d,display,true);
        Check(d->BeginScene(),"BeginScene response");
        Require(ib::Render(d,frame,true),"response draw");
        Check(d->EndScene(),"EndScene response");
        if(outputs) device.CheckOutputs(!fallback);
        return device.Read();
    };
    auto saveFrame=[&] {
        auto pixels=paint(f,false);
        for(UINT y=0;y<H;++y)
            movie->write(reinterpret_cast<const char*>(pixels.data()+y*W+(W-H)/2),H*4);
    };
    if(glitch) {
        p.health=88; p.temporary=12; p.clip=inspect?28:8;
        p.upgrade=ib::Upgrade::Fire;
        f.settings.toggle=true;
        unsigned seen=0;
        // 180 Hz clock recorded at 30 fps. One half second around each burst.
        const int start=1053; // 5.85 s, before the first stationary burst
        for(int i=0;i<start+90;++i) {
            motion.update(f,i/180.,inspect);
            if(i<start) continue;
            if(movie) { saveFrame(); continue; }
            const unsigned phase=f.fx.glitch;
            if((seen&(1u<<phase)) && i!=start+89) continue;
            seen|=1u<<phase;
            auto off=f;
            off.settings.digitalGlitch=false;
            auto base=paint(off,false),result=paint(f,false);
            Require(result==paint(f,true),"outputs changed a glitch frame");
            unsigned count=0, title=0, live=0, inventory=0, seam=0;
            for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
                if(base[y*W+x]==result[y*W+x]) continue;
                ++count;
                // Same camera, arm and clock on both passes. Nothing outside
                // the information layer should move, including the particles.
                const bool allowed=inspect?
                    x>=512 && x<=744 && y>=230 && y<=466:
                    x>=365 && x<=630 && y>=188 && y<=362;
                if(!allowed) std::fprintf(stderr,"glitch outside panel at %u,%u\n",x,y);
                Require(allowed,"glitch escaped detail layer");
                if(inspect) {
                    title+=y<274;
                    live+=x>=638 && x<=674 && y>=375 && y<=414;
                    inventory+=y>=346 && y<=371 && x>=592 && x<=674;
                    seam+=x>=678 && y>=322 && y<=420;
                } else {
                    title+=x<425 && y<=240;
                    live+=x>=510 && x<=551 && y>=246 && y<=294;
                    inventory+=y<=240 && x>=444 && x<=556;
                    seam+=x>=556 && y>=240 && y<=308;
                }
            }
            std::printf("Glitch %s %u: %u pixels\n",inspect?"inspect":"held",phase,count);
            Require((count!=0)==(phase && !fallback),"unexpected glitch visibility");
            if(phase==2) {
                if(!fallback) {
                    std::printf("detail pixels %u %u %u %u\n",title,live,inventory,seam);
                    Require(title && live && inventory && seam,"missing detail glitch region");
                }
                // A full three-digit display no longer needs empty slots.
                auto full=f;
                full.health=full.temporary=100;
                full.player.clip=100;
                const auto occupied=paint(full,false);
                full.settings.digitalGlitch=false;
                Require((occupied==paint(full,false))==fallback,"occupied places did not follow glitch switch");
            }
        }
        if(!movie) {
            Require(seen==31,"missing glitch steps");
            std::printf("PASS: glitch pixels and outputs (%s)\n",
                        fallback?"fallback":inspect?"inspect":"held");
        }
        return;
    }
    f.settings.digitalGlitch=false;
    const int lead=inspect?45:0;
    for(int i=-lead;i<(inspect?204:162);++i) {
        if(inspect) {
            if(i==24) p.health=37;
            if(i==60) { p.temporary=50; p.medicine=ib::Medicine::None; }
            if(i==99) p.upgrade=ib::Upgrade::Fire;
            if(i==135) p.upgrade=ib::Upgrade::Explosive;
            if(i==171) { p.upgrade=ib::Upgrade::None; --p.clip; }
        } else if(i==126) --p.clip;
        const double time=(i+lead)/30.;
        ib::Frame off=f;
        off.settings.dynamicOpacity=false;
        control.update(off,time,inspect);
        motion.update(f,time,inspect);
        if(i<0) continue;
        if(movie) saveFrame();
        else if(inspect?(i==0 || i==27 || i==63 || i==102 || i==132 || i==138 || i==168 ||
                          i==174 || i==190 || i==203):
                           (i==0 || i==120 || i==128 || i==138)) {
            const auto base=paint(off,false),result=paint(f,false);
            Require(result==paint(f,true),"outputs changed a response frame");
            const bool active=!inspect && (i==120 || i==128);
            Require((result!=base)==(active && !fallback),"unexpected response visibility");
            if(inspect) for(UINT y=256;y<=450;++y) for(UINT x=556;x<=728;++x)
                Require(result[y*W+x]==base[y*W+x],"response crossed the reading panel");
        }
    }
    if(!movie) std::printf("PASS: response pixels, panel and outputs (%s)\n",
                          fallback?"fallback":inspect?"inspect":"held");
}

void CheckScanlines(Device& device,Fixture& arm,const float* display,bool inspect,bool fallback) {
    ib::Frame f{};
    ib::Rig rig{};
    Require(rig.parse(arm.data.data()) && f.view.init(clip) &&
            f.wrist.locate(rig,arm.bones.data(),f.view),"raster pose");
    std::memcpy(f.view.m,display,sizeof(f.view.m));
    auto& p=f.player;
    p={78,110,32,27,30,129,1};
    p.kind=ib::Throwable::Molotov;
    p.medical=ib::Medical::Kit;
    p.medicine=ib::Medicine::Pills;
    p.upgrade=ib::Upgrade::Fire;
    f.health=float(p.health);
    f.temporary=float(p.temporary);
    f.checking=inspect;
    f.scale=inspect?ib::inspectScale:1.f;
    f.spin=36;
    f.pulse=.93f;
    f.fx={1.16,.789f,.74f,inspect?1.f:0.f};
    auto* d=device.d.Get();
    auto paint=[&](bool outputs) {
        if(outputs) device.Request();
        arm.Draw(d,display,true);
        Check(d->BeginScene(),"BeginScene raster");
        Require(ib::Render(d,f,true),"raster draw");
        Check(d->EndScene(),"EndScene raster");
        if(outputs) device.CheckOutputs(!fallback && f.settings.quality);
        return device.Read();
    };
    f.settings.scanWave=f.settings.particles=f.settings.scanlines=false;
    const auto off=paint(false);
    f.settings.scanlines=true;
    f.settings.scanlineStrength=0;
    Require(off==paint(true),"zero raster did not match off");
    unsigned previous=0;
    for(float strength:{1.f,10.f,15.f,18.f,20.f}) {
        f.settings.scanlineStrength=strength;
        const auto pixels=paint(false);
        Require(pixels==paint(true),"raster affected by temporal outputs");
        unsigned difference=0;
        for(size_t i=0;i<pixels.size();++i) for(unsigned sh:{0u,8u,16u})
            difference+=std::abs(int((off[i]>>sh)&255)-int((pixels[i]>>sh)&255));
        Require(fallback?difference==0:difference>previous,"unexpected raster response");
        previous=difference;
    }
    f.settings.quality=false;
    const auto compat=paint(false);
    f.settings.scanlines=false;
    Require(compat==paint(false),"compatibility raster changed pixels");
    std::printf("PASS: scanlines off, 0, 1, 10, 15, 18 and 20x (%s)\n",
                fallback?"fallback":inspect?"inspect":"held");
}

void SampleTips(Device& device,Fixture& arm,const float* display,bool inspect,bool fallback,bool movie) {
    ib::Frame f{};
    ib::Rig rig{};
    Require(rig.parse(arm.data.data()) && f.view.init(clip) &&
            f.wrist.locate(rig,arm.bones.data(),f.view),"tips pose");
    std::memcpy(f.view.m,display,sizeof(f.view.m));
    auto& p=f.player;
    p={65,100,0,27,30,129,1};
    p.kind=ib::Throwable::Molotov;
    p.medical=ib::Medical::Kit;
    p.medicine=ib::Medicine::Pills;
    auto draw=[&](bool outputs) {
        if(outputs) device.Request();
        auto* d=device.d.Get();
        arm.Draw(d,display,true);
        Check(d->BeginScene(),"BeginScene tips");
        Require(ib::Render(d,f,true),"tip draw");
        Check(d->EndScene(),"EndScene tips");
        if(outputs) device.CheckOutputs(!fallback);
        return device.Read();
    };
    ib::Motion motion;
    // Seek to just before the first idle hint and keep the normal update clock.
    int start=0;
    if(!inspect) {
        while(!f.tips.count && start<3600) motion.update(f,start++/60.,false);
        Require(f.tips.count!=0,"idle tip");
    } else {
        while(start<120) motion.update(f,start++/60.,true);
    }
    for(int i=0;i<480;++i) {
        p.alerts.count=0;
        if(i==(inspect?42:105)) {
            if(inspect) p.onFire=true;
            else {p.alerts.add(ib::Tip::Pills);p.medicine=ib::Medicine::None;p.temporary=35;}
        }
        if(i==(inspect?84:153)) {
            if(inspect) {p.alerts.witchActive=true;p.alerts.add(ib::Tip::Witch);}
            else p.biled=true;
        }
        if(inspect && i==116) p.onFire=false;
        if(inspect && i==149) {p.alerts.add(ib::Tip::Explosive);p.medical=ib::Medical::None;}
        if(!inspect && i==202) {p.incapacitated=true;p.temporary=0;p.health=94;}
        if(!inspect && i==385) {p.incapacitated=false;p.health=1;p.temporary=30;p.biled=false;}
        motion.update(f,(start+i)/60.,inspect);
        if(movie) {
            const auto pixels=draw(false);
            Require(std::fwrite(pixels.data(),4,pixels.size(),stdout)==pixels.size(),"video pipe");
        } else if(i==49 || i==113 || i==169 || i==226 || i==287 || i==367 || i==446) {
            auto pixels=draw(false);
            Require(pixels==draw(true),"tip changed with output targets");
            f.settings.tips=false;
            const bool changed=pixels!=draw(false);
            f.settings.tips=true;
            Require(changed==bool(f.tips.count || f.tips.line),"unexpected tip coverage");
            if(i==169) {
                f.settings.language=ib::Language::English;
                const auto translated=draw(false);
                Require(translated!=pixels && translated==draw(true),"English tip animation and masks");
                f.settings.language=ib::Language::Auto;
            }
            if(i==226 || i==169)
                Save(std::string("build/preview/tips-")+(fallback?"compat":inspect?"inspect":"held")+
                     std::to_string(i)+".bmp",pixels);
        }
    }
    if(!movie) std::printf("PASS: tip layer, transitions and masks (%s)\n",
                          fallback?"fallback":inspect?"inspect":"held");
}

void SampleRoster(Device& device,Fixture& arm,const float* display,bool fallback,bool movie=false) {
    ib::Frame f{};
    ib::Rig rig{};
    Require(rig.parse(arm.data.data()) && f.view.init(clip) &&
            f.wrist.locate(rig,arm.bones.data(),f.view),"roster pose");
    std::memcpy(f.view.m,display,sizeof(f.view.m));
    f.player={65,100,0,27,30,129,1};
    f.health=65;
    f.checking=true; f.scale=ib::inspectScale; f.fx.focus=1; f.pulse=1;
    f.team=1; f.detail=0;
    using namespace ib;
    f.roster.count=6;
    auto* row=f.roster.rows;
    row[0]={1,0,93,100,0,false,false,Throwable::Pipe,Medical::Kit,Medicine::Pills,"ROOK"};
    row[1]={2,1,32,100,21,false,false,Throwable::Bile,Medical::Defib,Medicine::Adrenaline,"星河"};
    row[2]={3,2,235,300,0,true,false,Throwable::Molotov,Medical::Fire,Medicine::None,"SABLE"};
    row[3]={4,3,12,100,62,false,false,Throwable::None,Medical::Explosive,Medicine::Pills,"Mira 07"};
    row[4]={5,7,0,100,0,false,true,Throwable::None,Medical::None,Medicine::None,"很长的中文名称测试玩家"};
    row[5]={6,-1,49,100,8,false,false,Throwable::Molotov,Medical::None,Medicine::Pills,"Delta"};
    PortraitHost host;
    portraits::Clear();
    const bool mounted=host.available();
    host.overlay=movie;
    if(mounted) {
        for(int i=0;i<5;++i) {
            const char* path=i==1?"models/l4n/s/2286093636/survivor_producer.mdl":
                             i==3?"models/l4n/s/2286093636/survivor_mechanic.mdl":nullptr;
            row[i].portrait=portraits::Resolve(host,row[i].character,path);
            Require(row[i].portrait!=0,"mounted survivor portrait");
        }
        Require(row[1].portrait==row[3].portrait,"shared L4Ns pack");
    }
    auto draw=[&](bool outputs=false) {
        if(outputs) device.Request();
        auto* d=device.d.Get();
        arm.Draw(d,display,true);
        Check(d->BeginScene(),"BeginScene roster");
        Require(ib::Render(d,f,true),"roster draw");
        Check(d->EndScene(),"EndScene roster");
        if(outputs) device.CheckOutputs(!fallback);
        return device.Read();
    };
    if(movie) {
        // Drive the same page state machine, button codes, clocks and tip
        // queue as the plugin. Only the pose and network data are fixtures.
        Motion motion;
        TeamInput page;
        f.player.kind=Throwable::Molotov;
        f.player.medical=Medical::Kit;
        f.player.medicine=Medicine::Pills;
        for(int frame=-120;frame<600;++frame) {
            const double now=(frame+120)/60.;
            if(frame==54 || frame==515)
                Require(page.onPress(now,TeamInput::button(f.settings.teamKey),true),"toggle roster");
            if(frame==55 || frame==516) page.release(TeamInput::button(f.settings.teamKey));
            if(frame==157 || frame==200 || frame==244 || frame==340 || frame==371 || frame==405)
                Require(page.onPress(now,frame<300?TeamInput::wheelDown:TeamInput::wheelUp,false),"wheel");
            auto& p=f.player;
            p.alerts.count=0;
            if(frame==120) {p.alerts.witchActive=true;p.alerts.add(Tip::Witch);}
            if(frame==150) {p.alerts.add(Tip::KillHunter);}
            if(frame==184) {p.biled=true;}
            if(frame==209) {p.alerts.add(Tip::KillTank);}
            if(frame==233) {p.alerts.add(Tip::KillSpitter);}
            if(frame==311) p.biled=false;
            if(frame==403) {p.alerts.witchActive=false;p.alerts.add(Tip::KillWitch);}
            if(frame==445) f.roster.count=0;
            motion.update(f,now,true);
            if(page.update(f,now,motion.acceptingInput())) page.scroll(f,now);
            if(frame<0) continue;
            const auto pixels=draw();
            Require(std::fwrite(pixels.data(),4,pixels.size(),stdout)==pixels.size(),"roster video");
        }
        return;
    }
    const std::string dir=std::string("build/preview/team-")+(fallback?"compat":"inspect");
    auto base=draw();
    Save(dir+".bmp",base);
    Require(base==draw(true),"team changed with output targets");
    if(mounted) {
        const auto previous=row[0].portrait;
        row[0].portrait=portraits::Resolve(host,0,"models/l4n/s/2286093636/survivor_gambler.mdl");
        auto shared=draw(true);
        Require(row[0].portrait==row[1].portrait && shared!=base,"runtime portrait reassignment");
        Save(dir+"-shared.bmp",shared);
        row[0].portrait=previous;
        Require(base==draw(),"original portrait after reassignment");
    }
    row[3].health=17;
    Require(base==draw(),"offscreen teammate leaked");
    f.settings.throwableIcons=false;
    Require(base!=draw(),"roster ignored item type setting");
    f.settings.throwableIcons=true;
    f.pulse=0;
    {
        // Limit measurements to the actual pulsing silhouette. The exposed
        // corners of its bounding box may be a bright part of the arm.
        const auto dim=draw();
        Require(base!=dim,"no incapacitation blink");
        auto litSpan=[&](const Pixels& pixels) {
            int lo=H,hi=-1;
            for(unsigned i=0;i<pixels.size();++i) {
                if(base[i]==dim[i]) continue;
                const auto rgb=pixels[i];
                if(GetRValue(rgb)>165 && GetGValue(rgb)>165 && GetBValue(rgb)>165) {
                    lo=std::min(lo,int(i/W)); hi=std::max(hi,int(i/W));
                }
            }
            return hi-lo;
        };
        const auto original=row[2];
        row[2].dead=true; // death overrides a stale incapacitation bit
        const auto dead=draw(true);
        f.pulse=1;
        Require(dead==draw(),"flatline must stay lit");
        const int flat=litSpan(dead),ecg=litSpan(base);
        if(flat<=0 || flat>=ecg) {
            Save(dir+"-flatline-failed.bmp",dead);
            std::fprintf(stderr,"ECG height %d, flatline height %d\n",ecg,flat);
            Require(false,"expected ECG and shorter flatline");
        }
        const auto other=row[1];
        row[1].incapacitated=true; row[1].health=235; row[1].maxHealth=300;
        row[2].kind=Throwable::None; row[2].medical=Medical::None;
        Save(dir+"-vitals.bmp",draw(true));
        row[1]=other;
        row[2]=original;
        row[2].incapacitated=false;
        row[2].health=50; row[2].maxHealth=100;
        const auto revived=draw();
        f.pulse=0;
        Require(revived!=dead && revived!=base && revived==draw(),"revived portrait");
        row[2]=original;
        f.pulse=1;
        Require(draw()==base,"status change damaged portrait cache");
    }
    f.pulse=1; f.fx.glitch=2;
    Require((base!=draw(true))==!fallback,"roster glitch path");
    f.fx.glitch=0; f.scroll=.45f;
    auto scroll=draw();
    Require(base!=scroll && scroll==draw(true),"roster scrolling/masks");
    Save(dir+"-scroll.bmp",scroll);
    f.scroll=3;
    auto last=draw();
    Require(scroll!=last && last==draw(true),"last page");
    Save(dir+"-last.bmp",last);
    // A kick can remove every teammate before scroll position and cached
    // names have been reset. The empty page must not sample any stale row.
    f.roster.count=0;
    auto lost=draw();
    Require(lost!=last && lost!=base && lost==draw(true),"disconnected roster/masks");
    Save(dir+"-empty.bmp",lost);
    const auto oldRoster=f.roster;
    f.roster={};
    f.scroll=0;
    Require(lost==draw(),"stale teammate after last disconnect");
    f.pulse=0;
    Require(lost!=draw(),"missing radio pulse");
    f.pulse=1;
    f.roster=oldRoster;
    f.roster.count=6;
    const auto restored=draw();
    if(base!=restored) {
        Save(dir+"-restored.bmp",restored);
        unsigned bad=0;
        for(unsigned i=0;i<base.size();++i) if(base[i]!=restored[i]) {
            if(bad++<4) std::fprintf(stderr,"pixel (%u,%u) %08lx -> %08lx\n",
                                      i%W,i/W,base[i],restored[i]);
        }
        std::fprintf(stderr,"roster diff %u pixels\n",bad);
        Require(false,"reused atlas slot mismatch");
    }
    f.tips.line=1; f.tips.count=5;
    const Tip types[]={Tip::Witch,Tip::Bile,Tip::KillHunter,Tip::Pills,Tip::KillTank};
    const float rows[]={0,-1,1,-2,2};
    for(unsigned i=0;i<5;i++) f.tips.cards[i]={types[i],i,0,rows[i],1,0};
    auto tips=draw();
    Require(tips!=base && tips==draw(true),"five tips with roster");
    Save(dir+"-tips.bmp",tips);
    f.settings.overall={.88f,{.2f,-.1f,.05f},{-8,4,15}};
    auto moved=draw();
    Require(tips!=moved && moved==draw(true),"roster transform");
    Save(dir+"-moved.bmp",moved);
    f.settings.overall={};
    // Exercise every mixed Chinese/English card on both render paths.
    constexpr Tip species[][5]={
        {Tip::KillSmoker,Tip::KillBoomer,Tip::KillHunter,Tip::KillSpitter,Tip::KillJockey},
        {Tip::KillCharger,Tip::KillTank,Tip::KillWitch,Tip::Witch,Tip::Light}
    };
    for(unsigned group=0;group<2;++group) {
        for(unsigned i=0;i<5;++i) f.tips.cards[i].type=species[group][i];
        const auto names=draw();
        Require(names!=tips && names==draw(true),"special infected names with output targets");
        Save(dir+"-names"+std::to_string(group)+".bmp",names);
    }
    // Switch an already visible stack in place. Exercise every translated
    // caption, including the three long-lived update notices, on both paths.
    for(unsigned first=0;first<unsigned(Tip::Count);first+=5) {
        for(unsigned i=0;i<5;++i) f.tips.cards[i].type=Tip((first+i)%unsigned(Tip::Count));
        const auto chinese=draw();
        SetGameLanguage(Language::English);
        const auto english=draw();
        Require(english!=chinese && english==draw(true),"English roster notifications and masks");
        Save(dir+"-en"+std::to_string(first)+".bmp",english);
        f.settings.language=Language::Chinese;
        Require(draw()==chinese,"explicit Chinese over English game");
        SetGameLanguage(Language::Chinese);
        f.settings.language=Language::Auto;
    }
    f.tips={};
    ib::ResetGraphics();
    Require(draw()==base,"roster resources not restored");
    if(mounted) {
        portraits::Clear();
        host.overlay=true;
        for(int i=0;i<3;++i) {
            row[i].portrait=portraits::Resolve(host,row[i].character,nullptr);
            Require(row[i].portrait!=0,"ordinary MOD portrait");
        }
        f.pulse=0;
        auto ordinary=draw();
        Require(ordinary==draw(true),"ordinary MOD portrait changed with output targets");
        Save(dir+"-ordinary.bmp",ordinary);
    }
    std::printf("PASS: roster, ECG, flatline, revival, scrolling, masks, five tips, transforms, reset (%s)\n",
                fallback?"fallback":"inspect");
}

enum class Sequence { Still, Sweep, Panel, Response, Glitch, Tips, Team };
bool Preview(Device& device, const std::string& name, int mode, Pixels* fallbackCheck=nullptr,
             Sequence sequence=Sequence::Still,std::ostream* movie=nullptr) {
    Fixture arm(name, mode >= 2 && mode!=24);
    auto* d = device.d.Get();
    float display[16];
    std::memcpy(display,clip,sizeof(display));
    if(mode>=5) {
        ib::Rig rig{};
        ib::View camera{};
        ib::Wrist wrist{};
        Require(rig.parse(arm.data.data()) && camera.init(clip) &&
                wrist.locate(rig,arm.bones.data(),camera),"locate zoom centre");
        const V face=mode==24?wrist.center+camera.up*1.1f-camera.right*1.3f:
            wrist.center+wrist.up*(3.1f+(wrist.sleeve-1.f)*1.4f)-wrist.fwd*.48f;
        // Render a close-up using the same displacement for arm and HUD.
        const float zoom=(mode==24?75.f:102.f)*face.x/(sy*H*.5f);
        display[1]*=zoom; display[6]*=zoom;
        display[0]=-display[1]*face.y/face.x;
        display[4]=-display[6]*face.z/face.x;
    }
    if(sequence==Sequence::Team) {
        SampleRoster(device,arm,display,false,true);
        return true;
    }
    if(sequence==Sequence::Tips) {
        SampleTips(device,arm,display,mode!=24,false,true);
        return true;
    }
    if(sequence==Sequence::Response || sequence==Sequence::Glitch) {
        SampleEffects(device,arm,display,mode!=24,false,movie,sequence==Sequence::Glitch);
        return movie->good();
    }
    if(sequence!=Sequence::Still) {
        // The panel clip isolates the dial on a stationary wrist at 1/4 speed.
        const bool panel=sequence==Sequence::Panel;
        std::ofstream raw(panel?"build/preview/panel.bgra":"build/preview/sweep.bgra",std::ios::binary);
        for(int frame=0;frame<(panel?108:192);++frame) {
            float t=frame/(panel?120.f:30.f);
            float progress=panel?std::min(t/.44f,(.85f-t)/.15f):1.f;
            arm.Draw(d,display,true);
            Pixels hidden;
            if(panel && !frame) hidden=device.Read();
            Check(d->BeginScene(),"BeginScene sequence");
            Require(PaintPreview(d,arm.data.data(),arm.bones[0].m[0],clip,display,mode,false,t,progress),
                    "sequence");
            Check(d->EndScene(),"EndScene sequence");
            Pixels pixels=device.Read();
            if(!hidden.empty()) Require(pixels==hidden,"closed panel changed first frame");
            for(UINT y=0;y<H;++y)
                raw.write(reinterpret_cast<const char*>(pixels.data()+y*W+(W-H)/2),H*4);
        }
        raw.close();
        return raw.good();
    }
    if(mode==19 || mode==24 || (fallbackCheck && mode==6)) {
        SampleEffects(device,arm,display,mode!=24,fallbackCheck!=nullptr,nullptr,false);
        SampleEffects(device,arm,display,mode!=24,fallbackCheck!=nullptr,nullptr,true);
        CheckScanlines(device,arm,display,mode!=24,fallbackCheck!=nullptr);
        SampleTips(device,arm,display,mode!=24,fallbackCheck!=nullptr,false);
        if(mode!=24) SampleRoster(device,arm,display,fallbackCheck!=nullptr);
    }
    arm.Draw(d,display,mode>=18);
    const Pixels before = device.Read();
    Check(d->BeginScene(), "BeginScene bracelet");
    bool painted = PaintPreview(d, arm.data.data(), arm.bones[0].m[0], clip, display, mode, fallbackCheck!=nullptr);
    Check(d->EndScene(), "EndScene bracelet");
    Require(ib::QualityFallbackActive()==(fallbackCheck!=nullptr && mode!=6 && mode!=8),
            "game-side quality status differs from renderer");
    Pixels after = device.Read();
    // Repeat with caller-owned texture levels, including fallback, no geometry,
    // inspection, changing inventory, independent layers and projected shadows.
    device.Request();
    arm.Draw(d,display,mode>=18);
    Check(d->BeginScene(), "BeginScene with output textures");
    Require(PaintPreview(d,arm.data.data(),arm.bones[0].m[0],clip,display,mode,fallbackCheck!=nullptr),
            "colour draw with texture outputs");
    Check(d->EndScene(), "EndScene with output textures");
    device.CheckOutputs(!fallbackCheck && mode!=6 && mode!=8 && mode!=16);
    Require(after==device.Read(),"optional outputs changed the rendered colour target");
    if(fallbackCheck || mode==6 || (mode>=9 && mode<=13) || mode==19 || mode==24) {
        auto sample=[&](float phase,bool animate,bool outputs) {
            if(outputs) device.Request();
            arm.Draw(d,display,mode>=18);
            Check(d->BeginScene(),"BeginScene panel");
            Require(PaintPreview(d,arm.data.data(),arm.bones[0].m[0],clip,display,mode,
                                 fallbackCheck!=nullptr,1.16f,phase,animate),"panel draw");
            Check(d->EndScene(),"EndScene panel");
            if(outputs) device.CheckOutputs(!fallbackCheck && mode!=6);
            return device.Read();
        };
        Require(after==sample(1,false,false),"reveal changed a settled frame");
        auto half=sample(.55f,true,false);
        bool active=!fallbackCheck && mode!=6 && mode!=24;
        Require((half!=sample(.55f,false,false))==active,"unexpected partial reveal");
        Require(half==sample(.55f,true,true),"outputs changed partial reveal");
    }
    UINT changed = 0, x0 = W, y0 = H, x1 = 0, y1 = 0;
    for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) {
        if (!((before[y*W+x] ^ after[y*W+x]) & 0xffffffu)) continue;
        ++changed;
        x0 = std::min(x0,x); y0 = std::min(y0,y);
        x1 = std::max(x1,x); y1 = std::max(y1,y);
    }
    const std::string path = "build/preview/" + name + "_" + std::to_string(mode) + ".bmp";
    if (fallbackCheck) {
        if (fallbackCheck->empty()) *fallbackCheck=after;
        else Require(*fallbackCheck==after,"automatic fallback must match manual compatibility");
    } else {
        Save(path, after);
        CheckEffects(mode,after);
    }
    bool pass = painted && (mode==16 ? changed==0 : changed>100 && changed<W*H/2);
    std::printf("%s %s painted=%d changed=%u bounds=[%u,%u..%u,%u]\n",
                pass ? "PASS" : "FAIL", path.c_str(), painted, changed, x0, y0, x1, y1);
    return pass;
}
} // namespace

int main(int argc, char** argv) {
    try {
        CheckHazardGeometry();
        std::filesystem::create_directories("build/preview");
        const bool tips=argc==2 && !std::strcmp(argv[1],"-tips");
        const bool team=argc==2 && !std::strcmp(argv[1],"-team");
        if(tips || team) _setmode(_fileno(stdout),_O_BINARY);
        Device device;
        device.Open();
        if(team) return Preview(device,"v_arms_mechanic_new",19,nullptr,Sequence::Team)?0:1;
        if(tips) {
            for(int mode:{24,19}) Preview(device,"v_arms_mechanic_new",mode,nullptr,Sequence::Tips);
            return 0;
        }
        bool pass = true;
        if(argc==2 && std::strcmp(argv[1],"-sequence")==0)
            return Preview(device,"v_arms_mechanic_new",19,nullptr,Sequence::Sweep)?0:1;
        if(argc==2 && std::strcmp(argv[1],"-panel")==0)
            return Preview(device,"v_arms_mechanic_new",19,nullptr,Sequence::Panel)?0:1;
        if(argc==2 && (!std::strcmp(argv[1],"-response") || !std::strcmp(argv[1],"-glitch"))) {
            bool glitch=!std::strcmp(argv[1],"-glitch");
            std::ofstream raw(glitch?"build/preview/glitch.bgra":"build/preview/response.bgra",std::ios::binary);
            for(int mode:{24,19})
                Require(Preview(device,"v_arms_mechanic_new",mode,nullptr,
                                glitch?Sequence::Glitch:Sequence::Response,&raw),
                        "response write");
            raw.close();
            return raw.good()?0:1;
        }
        if (argc==2 && std::strcmp(argv[1],"-fallback")==0) {
            Pixels baseline;
            for (int mode : {5,5,6,5})
                pass &= Preview(device,"v_arms_mechanic_new",mode,&baseline);
            return pass ? 0 : 1;
        }
        for (auto name : {"bill","francis","louis","zoey","producer_new","mechanic_new",
                          "gambler_new","coach_new"})
            pass &= Preview(device, std::string("v_arms_") + name, 0);
        for (int mode=1;mode<=25;++mode) pass &= Preview(device, "v_arms_mechanic_new", mode);
        pass &= Preview(device, "v_arms_gambler_new", 2);
        return pass ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Preview failed: %s\n", e.what());
        return 1;
    }
}
