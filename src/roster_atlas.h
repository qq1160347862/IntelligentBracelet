#pragma once
#include "frame.h"
#include "portraits.h"
#include <windows.h>
#include <d3d9.h>
#include <cstring>
#include <wrl/client.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;
#pragma comment(lib,"gdi32.lib")

namespace ib {
struct VitalSigns {
    float hp,bonus;
    DWORD color;
    bool down;
    explicit VitalSigns(const Teammate& a) {
        down=a.incapacitated&&!a.dead;
        color=a.dead?0xffa3a8ab:down||a.health<=24?0xffff3939:
              a.health<40?0xffffb442:0xffc3e80f;
        const float scale=1.f/std::max(1,a.maxHealth);
        hp=down||a.dead?0:sat(a.health*scale);
        bonus=a.dead?0:std::min(1-hp,sat((down?a.health:a.temporary)*scale));
    }
};

// Three rows and at most one partially revealed neighbour. A slot can only
// be reused after its previous row has scrolled completely out of the clip.
struct RosterAtlas {
    IDirect3DTexture9 *gpu=nullptr,*staging=nullptr;
    struct Slot {
        char name[64]{};
        float hp=-1,bonus=-1;
        DWORD color=0;
        unsigned portrait=0;
        bool down=false;
    } slots[4];
    bool dirty=false;
    void reset() {
        if(gpu) gpu->Release();
        if(staging) staging->Release();
        *this=RosterAtlas{};
    }
    bool open(IDirect3DDevice9* d) {
        if(gpu) return true;
        auto module=reinterpret_cast<HMODULE>(&__ImageBase);
        HRSRC res=FindResourceW(module,MAKEINTRESOURCEW(103),MAKEINTRESOURCEW(10));
        if(!res || SizeofResource(module,res)!=1024u*512u*4u*21u/16u) return false;
        auto data=static_cast<const BYTE*>(LockResource(LoadResource(module,res)));
        Microsoft::WRL::ComPtr<IDirect3DTexture9> src,dst;
        if(!data || FAILED(d->CreateTexture(1024,512,3,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&src,nullptr)) ||
           FAILED(d->CreateTexture(1024,512,3,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&dst,nullptr))) return false;
        for(int i=0;i<3;++i) {
            D3DLOCKED_RECT map;
            if(FAILED(src->LockRect(i,&map,nullptr,0))) return false;
            const int pitch=4096>>i;
            for(int j=0;j<(512>>i);++j,data+=pitch)
                std::memcpy(static_cast<BYTE*>(map.pBits)+map.Pitch*j,data,pitch);
            if(FAILED(src->UnlockRect(i))) return false;
        }
        gpu=dst.Detach(); staging=src.Detach(); dirty=true;
        return true;
    }
    // Update only a portrait, label or compatibility ring. Manually filter the two
    // smaller levels as these D3D9 devices need not support automatic mipmaps.
    bool patch(int x,int y,int w,int h,DWORD* pixels) {
        for(int i=0;i<3;++i,x/=2,y/=2,w/=2,h/=2) {
            RECT r{x,y,x+w,y+h};
            D3DLOCKED_RECT map;
            if(FAILED(staging->LockRect(i,&map,&r,0))) return false;
            for(int j=0;j<h;++j)
                std::memcpy(static_cast<BYTE*>(map.pBits)+map.Pitch*j,pixels+j*w,w*4);
            if(FAILED(staging->UnlockRect(i))) return false;
            if(i==2) break;
            for(int row=0;row<h;row+=2) for(int col=0;col<w;col+=2) {
                const DWORD* p=pixels+row*w+col;
                auto sum=[&](DWORD mask) {
                    return ((p[0]&mask)+(p[1]&mask)+(p[w]&mask)+(p[w+1]&mask))>>2 & mask;
                };
                pixels[(row/2)*(w/2)+col/2]=sum(0x00ff00ff) | (sum(0x0000ff00)&0xff00) |
                    ((((p[0]>>24)+(p[1]>>24)+(p[w]>>24)+(p[w+1]>>24))>>2)<<24);
            }
        }
        dirty=true;
        return true;
    }
    __declspec(noinline) bool upload(int slot,unsigned key) {
        DWORD pixels[128*128];
        if(!portraits::Copy(key,pixels)) return false;
        slots[slot].portrait=0;
        if(!patch(128*slot,0,128,128,pixels)) return false;
        slots[slot].portrait=key;
        return true;
    }
    int face(int slot,unsigned key) {
        return key && gpu && (slots[slot].portrait==key || upload(slot,key)) ? slot : 8;
    }
    // Non-atlas player names (including Chinese) are rasterized once on a
    // cache miss, never on the game thread. GDI objects do not outlive this call.
    bool label(int slot,const char* utf8) {
        auto& name=slots[slot].name;
        if(!std::strcmp(name,utf8)) return true;
        wchar_t text[68]{};
        if(!MultiByteToWideChar(CP_UTF8,0,utf8,-1,text,68)) return false;
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc) return false;
        BITMAPINFO bi{};
        auto& b=bi.bmiHeader;
        b.biSize=sizeof(b); b.biWidth=512; b.biHeight=-96; b.biPlanes=1; b.biBitCount=32;
        void* raw=nullptr;
        HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&raw,nullptr,0);
        HFONT face=CreateFontW(-84,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        bool success=false;
        if(bmp && raw && face) {
            auto old=SelectObject(dc,bmp),font=SelectObject(dc,face);
            std::memset(raw,0,512*96*4);
            SetTextColor(dc,RGB(255,255,255)); SetBkMode(dc,TRANSPARENT);
            RECT r{4,0,508,96};
            DrawTextW(dc,text,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            GdiFlush();
            DWORD* pixels=static_cast<DWORD*>(raw);
            for(int j=0;j<512*96;++j) pixels[j]=0xffffff|(pixels[j]<<24);
            success=patch(0,128+slot*96,512,96,pixels);
            SelectObject(dc,font); SelectObject(dc,old);
        }
        if(bmp) DeleteObject(bmp);
        if(face) DeleteObject(face);
        DeleteDC(dc);
        if(success) std::memcpy(name,utf8,sizeof(name));
        return success;
    }
    bool ring(int slot,const VitalSigns& v) {
        auto& row=slots[slot];
        if(row.hp==v.hp && row.bonus==v.bonus && row.down==v.down && row.color==v.color) return true;
        DWORD pixels[88*88];
        for(int y=0;y<88;++y) for(int x=0;x<88;++x) {
            const float dx=x-43.5f,dy=y-43.5f,r=std::sqrt(dx*dx+dy*dy);
            const float a=sat(std::min(43.1f-r,r-36.4f));
            float angle=a>0?std::atan2(dx,-dy)/(2*rad*180.f):0;
            if(angle<0) angle+=1;
            DWORD rgb=angle<v.hp?v.color:angle<v.hp+v.bonus?
                (v.down?0xff3030:0xffffff):0x333d48;
            pixels[y*88+x]=(rgb&0xffffff)|(DWORD(a*255)<<24);
        }
        if(!patch(920,128+slot*96,88,88,pixels)) return false;
        row.hp=v.hp; row.bonus=v.bonus; row.down=v.down; row.color=v.color;
        return true;
    }
    bool flush(IDirect3DDevice9* d) {
        if(dirty && FAILED(d->UpdateTexture(staging,gpu))) return false;
        dirty=false;
        return true;
    }
};
} // namespace ib
