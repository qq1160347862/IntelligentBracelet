#include "portraits.h"
#include "portrait_vtf.h"
#include "player_abi.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace ib::portraits {
namespace {
using namespace player_abi;
using Path=std::string;
using View=std::string_view;
using Pixels=std::unique_ptr<std::uint32_t[]>;
constexpr const char* roles[]={"gambler","producer","coach","mechanic","namvet","teenangst","biker","manager"};
constexpr View l4ns="models/l4n/s/";
constexpr unsigned side=128;
struct Entry {
    Path material;
    Pixels pixels;
    unsigned id=0;
    std::uint64_t used=0;
    double attempted=0;
    unsigned retrySeconds=0;
};
Entry cache[24];
std::mutex publish;
std::uint64_t serial=0;
unsigned nextId=0;

// All caller-supplied components must stay under the mounted materials tree.
Path normalized(View raw) {
    if(raw.empty() || raw.size()>235) return {};
    Path result(raw);
    for(char& c:result) {
        if(c=='\\') c='/';
        if(c>='A' && c<='Z') c+='a'-'A';
        if((unsigned char)c<32 || std::strchr(":*?\"<>|",c)) return {};
    }
    if(result.front()=='/' || result.back()=='/' || result.find("..")!=Path::npos ||
       result.find("//")!=Path::npos || result.find("/./")!=Path::npos) return {};
    return result;
}
bool starts(View text,View prefix) {return text.substr(0,prefix.size())==prefix;}
bool ends(View text,View suffix) {return text.size()>=suffix.size() && text.substr(text.size()-suffix.size())==suffix;}

struct Choice {
    Path pack;
    int role=-1;
};
Choice identify(const char* path) {
    Choice c;
    if(!path) return c;
    Path model=normalized(path);
    if(!starts(model,"models/")) model="models/"+model;
    if(!ends(model,".mdl")) return c;
    const View file=View(model).substr(model.rfind('/')+1);
    if(starts(file,"v_") || starts(file,"w_") || model.find("/arms/")!=Path::npos) return c;
    if(starts(model,l4ns)) {
        const auto split=model.find('/',l4ns.size());
        if(split==Path::npos || split==l4ns.size()) return c;
        c.pack=model.substr(l4ns.size(),split-l4ns.size());
        if(c.pack==".") c.pack.clear();
    } else if(!starts(model,"models/survivors/")) return c;
    if(starts(file,"survivor_")) {
        auto stem=file.substr(9,file.size()-13);
        if(ends(stem,"_light")) stem.remove_suffix(6);
        for(int i=0;i<8;++i) if(stem==roles[i]) c.role=i;
    }
    return c;
}

// Source KeyValues use quoted or bare paths and allow line comments.
View token(View& text) {
    while(!text.empty()) {
        const auto i=text.find_first_not_of(" \t\r\n{}");
        if(i==View::npos) return {};
        text.remove_prefix(i);
        if(!starts(text,"//")) break;
        const auto next=text.find('\n');
        if(next==View::npos) return {};
        text.remove_prefix(next+1);
    }
    if(text.empty()) return {};
    const bool quote=text.front()=='"';
    if(quote) text.remove_prefix(1);
    auto end=quote?text.find('"'):text.find_first_of(" \t\r\n{}\"");
    if(quote && end==View::npos) return {};
    const auto value=text.substr(0,end);
    text.remove_prefix(value.size()+(quote?1:0));
    return value;
}
Path baseTexture(View text) {
    for(;;) {
        auto name=token(text);
        if(name.empty()) return {};
        if(name.size()!=12 || _strnicmp(name.data(),"$basetexture",12)) continue;
        Path base=normalized(token(text));
        if(starts(base,"materials/")) base.erase(0,10);
        if(ends(base,".vtf")) base.resize(base.size()-4);
        return base;
    }
}
struct Handle {
    Files& fs;
    void* file;
    ~Handle() {if(file) fs.close(file);}
};
using Bytes=std::vector<unsigned char>;
Bytes read(Files& fs,const Path& path,unsigned cap) {
    Handle h{fs,fs.open(path.c_str(),"rb","GAME")};
    if(!h.file) return {};
    // L4D2 packed files clamp Seek(0, TAIL) to the last byte, unlike loose
    // files. Read to EOF without seeking. One extra byte detects oversize data.
    const unsigned limit=cap+1;
    Bytes data(std::min(limit,cap<=65536u?4096u:32768u));
    unsigned used=0;
    for(;;) {
        const int room=int(data.size()-used);
        const int n=fs.read(data.data()+used,room,h.file);
        if(n<0 || n>room) return {};
        if(!n) {
            data.resize(used);
            return data;
        }
        used+=unsigned(n);
        if(used>cap) return {};
        if(used==data.size()) data.resize(std::min(limit,2*used));
    }
}
Pixels decode(Files& fs,const Path& name) {
    const auto data=read(fs,"materials/"+name+".vtf",16u<<20);
    if(data.empty()) return {};
    Pixels out(new std::uint32_t[side*side]);
    if(!DecodePortrait(data.data(),data.size(),out.get())) return {};
    // Bake transparency once over the dark dial backing. Quality draws the
    // circle analytically; fixed function uses this separate coverage channel.
    static const auto coverage=[] {
        std::array<unsigned char,side*side> result{};
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const float dx=x-63.5f,dy=y-63.5f;
            result[y*side+x]=static_cast<unsigned char>(255*std::clamp(62.5f-std::sqrt(dx*dx+dy*dy),0.f,1.f)+.5f);
        }
        return result;
    }();
    bool visible=false;
    for(unsigned i=0;i<side*side;++i) {
        auto& p=out[i];
        const unsigned a=p>>24;
        const unsigned mask=coverage[i];
        if(mask && a) visible=true;
        auto channel=[&](int shift,unsigned bg) {return ((((p>>shift)&255)*a+bg*(255-a)+127)/255)<<shift;};
        p=(mask<<24)|channel(16,23)|channel(8,38)|channel(0,51);
    }
    return visible?std::move(out):Pixels{};
}
struct Loader {
    Files& fs;
    double now;
    bool warming,spent=false,deferred=false;
    unsigned lookup(const Path& material);
    unsigned resolve(int character,const char* path);
};
unsigned Loader::lookup(const Path& material) {
    // A single producer runs on the client side. Only Copy needs to share
    // the pixel store. Never hold the publication lock during I/O or decoding.
    Entry* victim=cache;
    unsigned retry=1;
    for(auto& e:cache) {
        if(e.material==material) {
            e.used=++serial;
            if(!e.retrySeconds || (now>=e.attempted && now-e.attempted<e.retrySeconds)) return e.id;
            // Retry the same entry. Missing mounts and invalid textures use
            // backoff, so a persistent failure rarely touches the filesystem.
            victim=&e;
            retry=std::min(30u,e.retrySeconds*2);
            break;
        }
        if(e.used<victim->used) victim=&e;
    }
    if(warming && spent) {deferred=true;return 0;}
    spent=true;
    const auto vmt=read(fs,"materials/"+material+".vmt",65536);
    Path base;
    if(!vmt.empty()) base=baseTexture({reinterpret_cast<const char*>(vmt.data()),vmt.size()});
    auto pixels=decode(fs,base.empty()?material:base);
    if(pixels) retry=0;
    else if(victim->material==material && victim->id) {
        // A VMT's redirected texture is still unavailable. Keep the direct
        // VTF fallback already uploaded to the atlas until it can be replaced.
        victim->attempted=now;
        victim->retrySeconds=retry;
        return victim->id;
    } else if(!base.empty() && base!=material) pixels=decode(fs,material);
    unsigned id=0;
    if(pixels) {if(!++nextId) ++nextId;id=nextId;}
    Entry value{material,std::move(pixels),id,++serial,now,retry};
    std::lock_guard lock(publish);
    *victim=std::move(value); // cache misses too
    return id;
}
unsigned Loader::resolve(int character,const char* path) {
    deferred=false;
    const auto choice=identify(path);
    if(!choice.pack.empty()) {
        const auto id=lookup("vgui/l4n_s/"+choice.pack);
        if(id || deferred) return id;
    }
    const int role=choice.role>=0?choice.role:character;
    return role>=0 && role<8?lookup(Path("vgui/s_panel_")+roles[role]):0;
}

struct Draw {
    const void* renderable=nullptr;
    const void* model=nullptr;
    char path[260]{};
    unsigned change=0;
};
struct Assignment {
    bool active=false;
    int user=0,character=-1,index=-1;
    double checked=-1;
    unsigned seen=0,id=0;
    bool deferred=false;
};
Draw observed[65];
Assignment assigned[65];
unsigned changes=0;
void modelPath(ModelInfoClient* info,const void* model,char* dest) {
    if(!model || !info) return;
    const char* path=info->GetModelName(model);
    if(!path) return;
    const auto size=strnlen_s(path,260);
    if(size && size<260) std::memcpy(dest,path,size+1);
}
template<class T> T call(void* obj,int slot) {
    using Method=T(__thiscall*)(void*);
    Method fn;
    std::memcpy(&fn,(*static_cast<void***>(obj))+slot,sizeof(fn));
    return fn?fn(obj):nullptr;
}
struct Sample {
    const void* renderable=nullptr;
    char path[260]{};
};
void sample(Sample& out,EntityList* entities,ModelInfoClient* models,const Teammate& row) {
    __try {
        if(!models) return;
        auto net=entities?entities->GetClientNetworkable(row.index):nullptr;
        auto unknown=net?net->GetIClientUnknown():nullptr;
        auto renderable=unknown?call<void*>(unknown,5):nullptr;
        out.renderable=renderable;
        if(renderable) modelPath(models,call<const void*>(renderable,8),out.path);
        if(!out.path[0] && row.modelIndex>0) modelPath(models,models->GetModel(row.modelIndex),out.path);
    } __except(EXCEPTION_EXECUTE_HANDLER) {out={};}
}
} // namespace

unsigned Resolve(Files& fs,int character,const char* path) {
    using namespace std::chrono;
    return Loader{fs,duration<double>(steady_clock::now().time_since_epoch()).count(),false}.resolve(character,path);
}
void Observe(int index,const void* renderable,const void* model,void* modelInfo) {
    if(index<1 || index>64 || !renderable || !model || !modelInfo) return;
    auto& d=observed[index];
    if(d.model==model && d.renderable==renderable) return;
    // Do not resolve the internal studiohdr name. Converted bodies may
    // deliberately use the same internal name as a stock survivor.
    Draw next{renderable,model};
    modelPath(static_cast<ModelInfoClient*>(modelInfo),model,next.path);
    next.change=++changes;
    d=next;
}
void Update(Roster& roster,float scroll,double now,void* entities,void* models,void* files,bool warming) {
    if(!files) return;
    Loader loader{*static_cast<Files*>(files),now,warming};
    const int first=std::clamp(int(scroll),0,std::max(0,roster.count-3));
    bool present[65]{};
    for(int n=0;n<roster.count;++n) {
        auto& row=roster.rows[n];
        const int i=row.index;
        if(i<1 || i>64) continue;
        present[i]=true;
        auto& a=assigned[i];
        auto& d=observed[i];
        if(a.active && (a.user!=row.userId || a.character!=row.character || a.index!=row.modelIndex)) {
            // A reused slot must not inherit a previous occupant's last draw.
            if(a.seen==d.change) d={};
            a={};
        }
        if(n<first || n>=first+4) continue;
        if(!a.active || a.deferred || a.seen!=d.change || now<a.checked || now-a.checked>=.1) {
            Sample s;
            sample(s,static_cast<EntityList*>(entities),static_cast<ModelInfoClient*>(models),row);
            unsigned id=0;
            try {
                const char* path=s.path;
                if(d.path[0]) {
                    // An off-screen survivor can be reassigned before their next
                    // draw. Never let an older pack override a known live one.
                    if(s.renderable && s.renderable!=d.renderable) d={};
                    else {
                        const auto draw=identify(d.path);
                        if(!draw.pack.empty()) {
                            const auto current=identify(path);
                            if(current.pack.empty()) path=d.path;
                            else if(current.pack!=draw.pack) d={};
                        } else if(!*path && draw.role>=0) path=d.path;
                    }
                }
                id=loader.resolve(row.character,path);
            }
            catch(...) {id=0;loader.deferred=false;}
            a={true,row.userId,row.character,row.modelIndex,now,d.change,id,loader.deferred};
        }
        row.portrait=a.id;
    }
    for(int i=1;i<=64;++i) if(!present[i] && assigned[i].active) {
        assigned[i]={};
        observed[i]={};
    }
}
bool Copy(unsigned key,void* bgra) {
    if(!key || !bgra) return false;
    std::lock_guard lock(publish);
    for(const auto& e:cache) if(e.id==key) {
        std::memcpy(bgra,e.pixels.get(),side*side*4);
        return true;
    }
    return false;
}
void Clear() {
    for(auto& a:assigned) a={};
    for(auto& d:observed) d={};
    std::lock_guard lock(publish);
    for(auto& e:cache) e={};
}
} // namespace ib::portraits
