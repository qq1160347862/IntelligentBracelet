#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ib::portrait_vtf {
using Byte = unsigned char;
using Pixel = std::uint32_t;

// VTF uses little-endian fields, several of them unaligned.
inline unsigned u16(const Byte* p) { return p[0] | (unsigned(p[1])<<8); }
inline unsigned u32(const Byte* p) { return u16(p) | (u16(p+2)<<16); }
inline Pixel rgba(unsigned r,unsigned g,unsigned b,unsigned a=255) {
    return (a<<24)|(r<<16)|(g<<8)|b;
}
inline Pixel rgb565(unsigned c) {
    const unsigned r=c>>11,g=(c>>5)&63,b=c&31;
    return rgba((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2));
}
enum Format : unsigned {
    Rgba=0, Abgr=1, Rgb=2, Bgr=3, Argb=11, Bgra=12,
    Dxt1=13, Dxt3=14, Dxt5=15, Bgrx=16, Dxt1Alpha=20
};
inline unsigned stride(unsigned fmt) {
    switch(fmt) {
    case Rgb: case Bgr: return 3;
    case Rgba: case Abgr: case Argb: case Bgra: case Bgrx: return 4;
    case Dxt1: case Dxt1Alpha: return 8;
    case Dxt3: case Dxt5: return 16;
    default: return 0;
    }
}
inline std::uint64_t bytes(unsigned w,unsigned h,unsigned unit) {
    if(unit>=8) { w=(w+3)/4; h=(h+3)/4; }
    return std::uint64_t(w)*h*unit;
}

struct Image {
    const Byte* pixels=nullptr;
    unsigned w=0,h=0,fmt=0,unit=0;
    // Keep only one decompressed 4x4 block, even for mipless 4K artwork.
    const Byte* cached=nullptr;
    Pixel block[16]{};

    bool open(const Byte* data,std::size_t length) {
        if(!data || length<64 || std::memcmp(data,"VTF\0",4) || u32(data+4)!=7) return false;
        const unsigned minor=u32(data+8),header=u32(data+12);
        if(minor>5 || header>length || header<(minor>=3?80u:minor==2?65u:64u)) return false;
        const unsigned width=u16(data+16),height=u16(data+18),frames=u16(data+24),mips=data[56];
        if(!width || !height || width>16384 || height>16384 || !frames || !mips || mips>15 ||
           !((width|height)>>(mips-1)) || (u32(data+20)&0x4000) || (minor>=2 && u16(data+63)>1))
            return false; // portrait textures are 2D, never cubemaps or volumes
        fmt=u32(data+52);
        unit=stride(fmt);
        if(!unit) return false;

        std::uint64_t offset=header;
        const unsigned entries=minor>=3?u32(data+68):0;
        if(entries) {
            if(entries>(header-80)/8) return false;
            bool found=false;
            for(unsigned i=0;i<entries;++i) {
                const Byte* r=data+80+i*8;
                if((u32(r)&0xffffff)!=0x30) continue; // high-resolution image
                if(found || (r[3]&2)) return false; // duplicate or inline resource
                found=true;
                offset=u32(r+4);
            }
            if(!found || offset<header) return false;
        } else if(data[61] && data[62]) {
            const unsigned thumb=stride(u32(data+57));
            if(!thumb) return false;
            offset+=bytes(data[61],data[62],thumb);
        }

        // Smallest mip first, then frames within each mip. Pick frame zero
        // of the smallest level covering the crop, or mip zero for small art.
        for(unsigned i=mips;i--;) {
            const unsigned x=width>>i,y=height>>i;
            const unsigned mw=x?x:1,mh=y?y:1;
            const auto size=bytes(mw,mh,unit)*frames;
            if(offset>length || size>length-offset) return false;
            if(!pixels && (!i || (mw>=128 && mh>=128))) {
                pixels=data+std::size_t(offset);
                w=mw; h=mh;
            }
            offset+=size;
        }
        return true;
    }

    void unpack(const Byte* src) {
        cached=src;
        const Byte* rgb=src+unit-8;
        const unsigned a=u16(rgb),b=u16(rgb+2);
        Pixel palette[]={rgb565(a),rgb565(b),0,0};
        const bool four=a>b || unit==16;
        for(unsigned shift=0;shift<32;shift+=8) {
            const unsigned x=(palette[0]>>shift)&255,y=(palette[1]>>shift)&255;
            palette[2]|=(four?(2*x+y)/3:(x+y)/2)<<shift;
            if(four) palette[3]|=((x+2*y)/3)<<shift;
        }
        unsigned alpha[8]={src[0],src[1],0,0,0,0,0,255};
        std::uint64_t indices=0;
        if(fmt==Dxt5) {
            const unsigned n=alpha[0]>alpha[1]?7:5;
            for(unsigned i=1;i<n;++i) alpha[i+1]=((n-i)*alpha[0]+i*alpha[1])/n;
            for(unsigned i=0;i<6;++i) indices|=std::uint64_t(src[i+2])<<(8*i);
        }
        const unsigned codes=u32(rgb+4);
        for(unsigned i=0;i<16;++i) {
            Pixel color=palette[(codes>>(2*i))&3];
            if(unit==16) {
                const unsigned opacity=fmt==Dxt3?((src[i/2]>>(4*(i&1)))&15u)*17:
                    alpha[(indices>>(3*i))&7];
                color=(color&0xffffff)|(opacity<<24);
            }
            block[i]=color;
        }
    }
    Pixel read(unsigned x,unsigned y) {
        if(unit>=8) {
            const Byte* src=pixels+((y/4)*((w+3)/4)+x/4)*unit;
            if(src!=cached) unpack(src);
            return block[(y&3)*4+(x&3)];
        }
        const Byte* p=pixels+(y*w+x)*unit;
        switch(fmt) {
        case Rgba: return rgba(p[0],p[1],p[2],p[3]);
        case Abgr: return rgba(p[3],p[2],p[1],p[0]);
        case Argb: return rgba(p[1],p[2],p[3],p[0]);
        case Bgra: return u32(p);
        case Bgrx: case Bgr: return rgba(p[2],p[1],p[0]);
        default: return rgba(p[0],p[1],p[2]);
        }
    }
    // Pixel centres in 8.8 fixed-point fractions. Interpolate in associated
    // alpha to avoid fringes and return straight-alpha AARRGGBB.
    Pixel sample(unsigned u,unsigned v) {
        const unsigned x=u>>8,y=v>>8,fx=u&255,fy=v&255;
        if(!(fx|fy)) return read(x,y);
        const unsigned dx=fx?1:0,dy=fy?1:0;
        const Pixel c[]={read(x,y),read(x+dx,y),read(x,y+dy),read(x+dx,y+dy)};
        const unsigned weights[]={(256-fx)*(256-fy),fx*(256-fy),(256-fx)*fy,fx*fy};
        unsigned a=0,r=0,g=0,b=0;
        for(int i=0;i<4;++i) {
            const unsigned t=weights[i]*(c[i]>>24);
            a+=t; r+=t*((c[i]>>16)&255); g+=t*((c[i]>>8)&255); b+=t*(c[i]&255);
        }
        return a?rgba((r+a/2)/a,(g+a/2)/a,(b+a/2)/a,(a+32768)>>16):0;
    }
};
} // namespace ib::portrait_vtf

namespace ib {
inline bool DecodePortrait(const unsigned char* data,std::size_t length,std::uint32_t* output) {
    portrait_vtf::Image image;
    if(!output || !image.open(data,length)) return false;
    const unsigned side=image.w<image.h?image.w:image.h;
    auto coord=[side](unsigned i,unsigned dimension) {
        const unsigned centre=(dimension-side)*128+(2*i+1)*side;
        const unsigned upper=(dimension-1)*256;
        return centre<128?0u:centre-128>upper?upper:centre-128;
    };
    for(unsigned y=0;y<128;++y) {
        const unsigned v=coord(y,image.h);
        for(unsigned x=0;x<128;++x) *output++=image.sample(coord(x,image.w),v);
    }
    return true;
}
} // namespace ib
