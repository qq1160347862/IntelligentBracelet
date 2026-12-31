#include "update_package.h"
#include <bcrypt.h>
#include <algorithm>
#include <charconv>
#include <cstring>
#include <string_view>
#include <utility>

#pragma comment(lib, "bcrypt.lib")

namespace ib::update {
namespace {
using View = std::string_view;
using Result = PackageResult;
constexpr uint32_t maxDll = 32u * 1024 * 1024;
constexpr uint8_t publicKey[] = {
#if defined(IB_UPDATE_LAB) || defined(IB_UPDATE_PACKAGE_TEST)
#include "update_key.inc"
#else
#include "update_public_key.inc"
#endif
};
static_assert(sizeof(publicKey)==72 && publicKey[0]=='E' && publicKey[3]=='1',
              "Expected a CNG ECDSA P-256 public key");

struct Reader {
    HANDLE file;
    explicit Reader(const wchar_t* path) : file(CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr)) {}
    Reader(const Reader&) = delete;
    ~Reader() { if(file!=INVALID_HANDLE_VALUE) CloseHandle(file); }
};

bool sizeOf(HANDLE file, DWORD& size) {
    BY_HANDLE_FILE_INFORMATION info{};
    if(GetFileType(file)!=FILE_TYPE_DISK || !GetFileInformationByHandle(file,&info) ||
       (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
       info.nFileSizeHigh) return false;
    size=info.nFileSizeLow;
    return true;
}

struct Hash {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    Hash() {
        if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0)
            BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0);
    }
    Hash(const Hash&) = delete;
    ~Hash() {
        if(hash) BCryptDestroyHash(hash);
        if(algorithm) BCryptCloseAlgorithmProvider(algorithm,0);
    }
    bool write(const void* bytes, ULONG count) const {
        return hash && (!count || (bytes && BCryptHashData(hash,(PUCHAR)bytes,count,0)==0));
    }
    bool finish(Digest& out) const {
        return hash && BCryptFinishHash(hash,out.data(),ULONG(out.size()),0)==0;
    }
};

bool verify(View manifest, View signature) {
    Digest digest{};
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_KEY_HANDLE key{};
    if(!TrustedKey() || signature.size()!=64 || !BytesHash(manifest.data(),manifest.size(),digest) ||
       BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)!=0) return false;
    bool ok=BCryptImportKeyPair(algorithm,nullptr,BCRYPT_ECCPUBLIC_BLOB,&key,
                                (PUCHAR)publicKey,sizeof(publicKey),0)==0 &&
            BCryptVerifySignature(key,nullptr,digest.data(),ULONG(digest.size()),
                                  (PUCHAR)signature.data(),ULONG(signature.size()),0)==0;
    if(key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(algorithm,0);
    return ok;
}

// Accept one canonical ZIP_STORED record from tools/update_package.py.
// Its name is compared as bytes and never used as an extraction path.
template<class T> T read(View input, size_t offset) {
    T value{};
    if(offset<=input.size() && input.size()-offset>=sizeof(value))
        std::memcpy(&value,input.data()+offset,sizeof(value));
    return value;
}
uint16_t u16(View v,size_t i) { return read<uint16_t>(v,i); }
uint32_t u32(View v,size_t i) { return read<uint32_t>(v,i); }

constexpr auto crcTable() {
    std::array<uint32_t,256> table{};
    for(uint32_t i=0;i<256;++i) {
        uint32_t n=i;
        for(unsigned j=0;j<8;++j) n=(n>>1)^((n&1)?0xedb88320u:0);
        table[i]=n;
    }
    return table;
}
uint32_t crc32(View data) {
    static constexpr auto table=crcTable();
    uint32_t value=0xffffffffu;
    for(uint8_t byte:data) value=(value>>8)^table[(value^byte)&255];
    return ~value;
}

Result unpack(View zip, Package& result, View& dll) {
    constexpr View name="bin/neko/plugins/IntelligentBracelet.dll";
    constexpr size_t localSize=30+name.size(), centralSize=46+name.size();
    constexpr size_t overhead=localSize+centralSize+22;
    if(zip.size()<overhead) return Result::Invalid;
    auto local=zip.substr(0,localSize);
    uint32_t length=u32(local,18);
    if(u32(local,0)!=0x04034b50 || u16(local,4)!=20 || u32(local,6)!=0 ||
       u32(local,10)!=0x00210000 || !length || length>maxDll || length>zip.size()-overhead ||
       u32(local,22)!=length || u32(local,26)!=name.size() || local.substr(30)!=name)
        return Result::Invalid;
    dll=zip.substr(localSize,length);
    auto central=zip.substr(localSize+length,centralSize);
    if(u32(central,0)!=0x02014b50 || u16(central,4)!=20 || central.substr(6,26)!=local.substr(4,26) ||
       u32(central,32) || u16(central,36) || u32(central,38)!=0x20 || u32(central,42) ||
       central.substr(46)!=name) return Result::Invalid;
    auto end=zip.substr(localSize+length+centralSize);
    if(u32(end,0)!=0x06054b50 || u32(end,4) || u32(end,8)!=0x00010001 ||
       u32(end,12)!=centralSize || u32(end,16)!=localSize+length ||
       u16(end,20)!=end.size()-22) return Result::Invalid;

    // The comment ends in one fixed-width lowercase hex signature. Decode
    // only that suffix before authenticating all preceding manifest bytes.
    constexpr View tag="signature=", hex="0123456789abcdef";
    constexpr size_t suffix=tag.size()+128+1;
    View text=end.substr(22);
    if(text.size()<=suffix || text.size()>256+suffix || text.back()!='\n') return Result::Signature;
    auto sig=text.substr(text.size()-suffix);
    if(sig.substr(0,tag.size())!=tag) return Result::Signature;
    text.remove_suffix(suffix);
    sig.remove_prefix(tag.size());
    char raw[64];
    for(char& byte:raw) {
        auto hi=hex.find(sig[0]), lo=hex.find(sig[1]);
        if(hi==View::npos || lo==View::npos) return Result::Signature;
        byte=static_cast<char>((hi<<4)|lo);
        sig.remove_prefix(2);
    }
    if(!verify(text,View(raw,sizeof(raw)))) return Result::Signature;
    // Signed canonical ASCII fields. No duplicate fields, escaping, whitespace
    // folding, embedded NULs, or arbitrary strings sent to the HUD.
    auto consume=[&](View prefix) {
        if(text.substr(0,prefix.size())!=prefix) return false;
        text.remove_prefix(prefix.size());
        return true;
    };
    auto decimal=[](View& s,uint32_t& value,size_t digits=10) {
        auto r=std::from_chars(s.data(),s.data()+s.size(),value);
        auto len=size_t(r.ptr-s.data());
        if(r.ec!=std::errc{} || !len || len>digits || (len>1 && s[0]=='0')) return false;
        s.remove_prefix(len);
        return true;
    };
    if(!consume("IBUP/1\nworkshop=3867049601\ntarget=IntelligentBracelet.dll\narch=x86\napi=2\nbuild=") ||
       !decimal(text,result.build) || !result.build || !consume("\nversion=")) return Result::Invalid;
    const View start=text;
    uint32_t n=0;
    if(!decimal(text,n,5) || !consume(".") || !decimal(text,n,5) || !consume(".") ||
       !decimal(text,n,5)) return Result::Invalid;
    if(consume("-dev") && consume(".") && !decimal(text,n,8)) return Result::Invalid;
    result.version=start.substr(0,start.size()-text.size());
    if(!consume("\nsize=") || !decimal(text,n) || n!=dll.size() || !consume("\nsha256=") ||
       text.size()!=65 || text.back()!='\n') return Result::Invalid;
    if(!BytesHash(dll.data(),dll.size(),result.digest)) return Result::Io;
    for(uint8_t x:result.digest) {
        if(text[0]!=hex[x>>4] || text[1]!=hex[x&15]) return Result::Integrity;
        text.remove_prefix(2);
    }
    if(crc32(dll)!=u32(local,14)) return Result::Integrity;
    return Result::Ok;
}

// Inspect the signed image without loading it. In particular reject x64
// builds, truncated sections, forwarded exports and unrelated L4N plugins.
bool braceletImage(View bytes,const Package& package) {
    auto dos=read<IMAGE_DOS_HEADER>(bytes,0);
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<64) return false;
    auto nt=read<IMAGE_NT_HEADERS32>(bytes,dos.e_lfanew);
    auto& fh=nt.FileHeader;
    auto& oh=nt.OptionalHeader;
    constexpr auto required=IMAGE_FILE_DLL|IMAGE_FILE_EXECUTABLE_IMAGE;
    if(nt.Signature!=IMAGE_NT_SIGNATURE || fh.Machine!=IMAGE_FILE_MACHINE_I386 ||
       (fh.Characteristics & required)!=required || !fh.NumberOfSections || fh.NumberOfSections>96 ||
       fh.SizeOfOptionalHeader!=sizeof(oh) || oh.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
       oh.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_RESOURCE ||
       oh.NumberOfRvaAndSizes>IMAGE_NUMBEROF_DIRECTORY_ENTRIES ||
       oh.SizeOfHeaders>bytes.size()) return false;
    size_t table=size_t(dos.e_lfanew)+sizeof(nt);
    if(table+fh.NumberOfSections*sizeof(IMAGE_SECTION_HEADER)>oh.SizeOfHeaders) return false;
    IMAGE_SECTION_HEADER sections[96]{};
    std::memcpy(sections,bytes.data()+table,fh.NumberOfSections*sizeof(IMAGE_SECTION_HEADER));
    for(unsigned i=0;i<fh.NumberOfSections;++i) {
        auto& s=sections[i];
        if(s.VirtualAddress>=oh.SizeOfImage || s.Misc.VirtualSize>oh.SizeOfImage-s.VirtualAddress ||
           s.PointerToRawData>bytes.size() || s.SizeOfRawData>bytes.size()-s.PointerToRawData ||
           (s.SizeOfRawData && s.PointerToRawData<oh.SizeOfHeaders)) return false;
    }
    auto map=[&](DWORD rva,bool code=false) -> View {
        for(unsigned i=0;i<fh.NumberOfSections;++i) {
            auto& s=sections[i];
            if(rva<s.VirtualAddress || (code && !(s.Characteristics & IMAGE_SCN_MEM_EXECUTE))) continue;
            auto n=rva-s.VirtualAddress;
            if(n<s.SizeOfRawData && n<s.Misc.VirtualSize)
                return bytes.substr(s.PointerToRawData+n,(std::min)(s.SizeOfRawData,s.Misc.VirtualSize)-n);
        }
        return {};
    };
    if(map(oh.AddressOfEntryPoint,true).empty()) return false;

    // The manifest cannot relabel an old, signed build as a newer one.
    // Walk the PE resource tree by numeric type, id, then its one language.
    auto resources=oh.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
    View tree=map(resources.VirtualAddress);
    if(!resources.Size || resources.Size>tree.size()) return false;
    tree=tree.substr(0,resources.Size);
    size_t offset=0;
    for(unsigned id:{10u,104u,0u}) {
        auto folder=read<IMAGE_RESOURCE_DIRECTORY>(tree,offset);
        if(offset>tree.size() || tree.size()-offset<sizeof(folder)) return false;
        offset+=sizeof(folder);
        size_t count=size_t(folder.NumberOfNamedEntries)+folder.NumberOfIdEntries;
        if(!count || count>(tree.size()-offset)/8 || (!id && count!=1)) return false;
        DWORD next=0;
        for(size_t i=folder.NumberOfNamedEntries;i<count;++i) {
            if(id && u32(tree,offset+8*i)!=id) continue;
            auto value=u32(tree,offset+8*i+4);
            if(next || bool(value&0x80000000)!=bool(id)) return false;
            next=value&0x7fffffff;
            if(!next) return false;
        }
        if(!next) return false;
        offset=next;
    }
    auto marker=read<IMAGE_RESOURCE_DATA_ENTRY>(tree,offset);
    std::string expected="IBUP/1\n"+std::to_string(package.build)+"\n"+package.version+"\n";
    if(marker.Size!=expected.size() || map(marker.OffsetToData).substr(0,marker.Size)!=expected)
        return false;

    auto dir=oh.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    View exports=map(dir.VirtualAddress);
    if(dir.Size<sizeof(IMAGE_EXPORT_DIRECTORY) || dir.Size>exports.size()) return false;
    auto info=read<IMAGE_EXPORT_DIRECTORY>(exports,0);
    auto names=map(info.AddressOfNames), ords=map(info.AddressOfNameOrdinals);
    auto funcs=map(info.AddressOfFunctions);
    if(info.NumberOfNames>256 || info.NumberOfNames>names.size()/4 ||
       info.NumberOfNames>ords.size()/2 || info.NumberOfFunctions>funcs.size()/4) return false;
    for(View symbol:{"GetL4NPluginInstance","IB_RequestOutputsV1","IB_GetOutputStatusV1","IB_CancelOutputsV1"}) {
        bool found=false;
        for(DWORD i=0;i<info.NumberOfNames;++i) {
            auto name=map(u32(names,4*i));
            if(name.size()<=symbol.size() || name[symbol.size()] || name.substr(0,symbol.size())!=symbol) continue;
            auto ordinal=u16(ords,2*i);
            if(ordinal>=info.NumberOfFunctions) return false;
            auto addr=u32(funcs,4*ordinal);
            if((addr>=dir.VirtualAddress && addr-dir.VirtualAddress<dir.Size) || map(addr,true).empty()) return false;
            found=true;
            break;
        }
        if(!found) return false;
    }
    return true;
}
} // namespace

bool TrustedKey() noexcept { return publicKey[0]!=0; }
bool BytesHash(const void* bytes,size_t length,Digest& out) noexcept {
    Hash hash;
    return length<=maxDll && hash.write(bytes,ULONG(length)) && hash.finish(out);
}
bool HandleHash(HANDLE file,Digest& out) noexcept {
    DWORD remaining{};
    LARGE_INTEGER pos{},zero{};
    if(!sizeOf(file,remaining) || !remaining || remaining>maxDll ||
       !SetFilePointerEx(file,zero,&pos,FILE_CURRENT) || !SetFilePointerEx(file,zero,nullptr,FILE_BEGIN))
        return false;
    Hash hash;
    uint8_t buffer[32768];
    while(remaining) {
        DWORD readNow=0;
        if(!ReadFile(file,buffer,(std::min)(remaining,DWORD(sizeof(buffer))),&readNow,nullptr) ||
           !readNow || !hash.write(buffer,readNow)) break;
        remaining-=readNow;
    }
    return SetFilePointerEx(file,pos,nullptr,FILE_BEGIN) && !remaining && hash.finish(out);
}
bool FileHash(const wchar_t* path,Digest& out) noexcept {
    if(!path || !*path) return false;
    Reader input(path);
    return input.file!=INVALID_HANDLE_VALUE && HandleHash(input.file,out);
}

PackageResult ReadPackage(const wchar_t* path,Package& out) noexcept {
    out={};
    if(!TrustedKey()) return Result::Disabled;
    if(!path || !*path) return Result::Missing;
    try {
        Reader input(path);
        if(input.file==INVALID_HANDLE_VALUE) {
            const auto error=GetLastError();
            return error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND ? Result::Missing : Result::Io;
        }
        DWORD n=0,got=0;
        if(!sizeOf(input.file,n)) return Result::Io;
        if(!n || n>maxDll+1024) return Result::Invalid;
        Package data;
        data.dll.resize(n);
        if(!ReadFile(input.file,data.dll.data(),n,&got,nullptr) || got!=n) return Result::Io;
        View bytes(reinterpret_cast<const char*>(data.dll.data()),n),dll;
        auto result=unpack(bytes,data,dll);
        if(result!=Result::Ok) return result;
        if(!braceletImage(dll,data)) return Result::Incompatible;
        std::memmove(data.dll.data(),dll.data(),dll.size());
        data.dll.resize(dll.size());
        out=std::move(data);
        return Result::Ok;
    } catch(...) {
        return Result::Io;
    }
}
} // namespace ib::update
