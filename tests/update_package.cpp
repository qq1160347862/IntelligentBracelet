#include "update_package.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace ib::update;
using Result = PackageResult;

namespace {
void check(bool condition,const char* label) {
    if(!condition) {
        std::fprintf(stderr,"Update package check failed: %s\n",label);
        std::exit(1);
    }
}
constexpr wchar_t fixtures[]=L"build\\update-tests\\";

void negative(const wchar_t* name,Result expected) {
    Package package{17,"old",{}, {1,2,3}};
    auto status=ReadPackage((std::wstring(fixtures)+name).c_str(),package);
    if(status!=expected) {
        std::fprintf(stderr,"Unexpected status %d (expected %d): %ls\n",int(status),int(expected),name);
        std::exit(1);
    }
    check(package.version.empty() && package.dll.empty() && package.build==0 &&
          package.digest==Digest{},"failure must clear stale package");
}

void altered(const std::string& data,Result expected,const char* label) {
    wchar_t temp[MAX_PATH]{};
    check(GetTempFileNameW(fixtures,L"ibp",0,temp)!=0,"create test input");
    HANDLE input=CreateFileW(temp,GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(input!=INVALID_HANDLE_VALUE,"open test input");
    DWORD written=0;
    bool ok=WriteFile(input,data.data(),DWORD(data.size()),&written,nullptr) && written==data.size();
    CloseHandle(input);
    Package package;
    auto result=ReadPackage(temp,package);
    DeleteFileW(temp);
    check(ok && result==expected && package.dll.empty(),label);
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    const wchar_t* dll=argc>1?argv[1]:L"build\\IntelligentBracelet.dll";
    Digest hash{};
    constexpr Digest abc={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,
                          0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
                          0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,
                          0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    check(BytesHash("abc",3,hash) && hash==abc,"SHA-256 test vector");
    check(!BytesHash(nullptr,1,hash) && !FileHash(nullptr,hash) &&
          !HandleHash(INVALID_HANDLE_VALUE,hash),"invalid hash input");
    check(TrustedKey(),"missing package-test key");
    Package package;
    check(ReadPackage(L"build\\update-tests\\good.zip",package)==Result::Ok,"valid fixture");
    check(package.version=="1.5.1" && package.build==1501003,"identity");
    check(FileHash(dll,hash) && hash==package.digest,"installed file hash");
    check(BytesHash(package.dll.data(),package.dll.size(),hash) && hash==package.digest,"payload hash");
    HANDLE file=CreateFileW(dll,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    LARGE_INTEGER pos{},zero{};
    check(file!=INVALID_HANDLE_VALUE && SetFilePointer(file,17,nullptr,FILE_BEGIN)==17 &&
          HandleHash(file,hash) && hash==package.digest &&
          SetFilePointerEx(file,zero,&pos,FILE_CURRENT) && pos.QuadPart==17,"preserve file cursor");
    CloseHandle(file);
    file=CreateFileW(L"build\\update-tests\\good.zip",GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    check(file!=INVALID_HANDLE_VALUE,"lock package");
    negative(L"good.zip",Result::Io);
    CloseHandle(file);
    negative(L"missing.zip",Result::Missing);
    negative(L"legacy.zip",Result::Invalid);
    negative(L"workshop.zip",Result::Invalid);
    negative(L"target.zip",Result::Invalid);
    negative(L"signature.zip",Result::Signature);
    negative(L"invalid.zip",Result::Incompatible);
    negative(L"truncated.zip",Result::Incompatible);
    negative(L"export.zip",Result::Incompatible);
    negative(L"identity.zip",Result::Incompatible);
    negative(L"machine.zip",Result::Incompatible);

    std::ifstream input("build\\update-tests\\good.zip",std::ios::binary|std::ios::ate);
    check(input && input.tellg()>1024,"read archive");
    std::string bytes(size_t(input.tellg()),'\0');
    check(bool(input.seekg(0).read(bytes.data(),bytes.size())),"read archive bytes");
    auto flip=[&](size_t index,Result status,const char* label) {
        bytes.at(index)^=1;
        altered(bytes,status,label);
        bytes.at(index)^=1;
    };
    auto end=bytes.rfind("PK\x05\x06");
    auto central=bytes.rfind("PK\x01\x02");
    check(end!=bytes.npos && central!=bytes.npos && central+46<end &&
          end+22<bytes.size() && bytes.compare(end+22,7,"IBUP/1\n")==0,"archive comment");
    flip(end+22,Result::Signature,"modified manifest");
    flip(bytes.size()-1,Result::Signature,"modified signature suffix");
    flip(end+20,Result::Invalid,"comment length");
    flip(bytes.size()/2,Result::Integrity,"modified DLL");
    flip(6,Result::Invalid,"encryption flags");
    flip(8,Result::Invalid,"compression");
    flip(21,Result::Invalid,"untrusted entry size");
    flip(end-1,Result::Invalid,"central directory name");
    flip(end+8,Result::Invalid,"entry count");
    // Both ZIP copies of the CRC must match each other and the contents.
    bytes.at(14)^=1;
    flip(central+16,Result::Integrity,"CRC");
    bytes.at(14)^=1;
    bytes.append("x");
    altered(bytes,Result::Invalid,"suffix");
    bytes.pop_back();
    auto comment=bytes.substr(end+20);
    bytes.resize(end+22);
    bytes[end+20]=bytes[end+21]=0;
    altered(bytes,Result::Signature,"unsigned single-entry stored ZIP");
    bytes.replace(end+20,2,comment);
    bytes.replace(30,3,"../");
    altered(bytes,Result::Invalid,"entry path traversal");
    bytes.resize(10);
    altered(bytes,Result::Invalid,"truncated header");
    std::puts("PASS update package signatures, ZIP layout, digest, PE exports and build binding");
    return 0;
}
