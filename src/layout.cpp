#include "layout.h"
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/FontEngineInterface.h>
#include <RmlUi/Core/RenderInterface.h>
#include <algorithm>
#include <iterator>

namespace ib {
namespace {
constexpr const char* documentSource =
#include "bracelet.inc"
;
constexpr const char* sources[]={
    "Ornament","Compass","Temporary","Permanent","Arrow",
    "Emblem","Heart","Warning","Shield","HealthTitle","HealthValue","TempTitle","TempValue",
    "SmallEmblem","Divider","AmmoTitle","Throwable","Medical","Medicine","Upgrade",
    "Magazine","Reserve","FirstHazard","SecondHazard","Reload"
};
static_assert(std::size(sources)==int(Part::Count));

// Retained RmlUi document. Compile only when the visible panel or alert row
// changes. The D3D backend projects the resulting boxes onto three 3D planes
// and substitutes live data, without rebuilding the DOM for each shot or tick.
class Document final : public Rml::RenderInterface {
    Rml::FontEngineInterface fonts; // original Bender glyphs are atlas widgets
    Rml::Context* context=nullptr;
    Rml::ElementDocument* body=nullptr;
    bool started=false,invalid=false;
    Layout layout{};
    unsigned current=layoutCount;
public:
    bool open() {
        Rml::SetRenderInterface(this);
        Rml::SetFontEngineInterface(&fonts);
        started=Rml::Initialise();
        if(!started) return false;
        context=Rml::CreateContext("wrist",{10000,10000});
        if(!context) return false;
        body=context->LoadDocumentFromMemory(documentSource,"bracelet.rml");
        if(!body) return false;
        body->Show(Rml::ModalFlag::None,Rml::FocusFlag::None);
        return true;
    }
    ~Document() override {
        if(started) Rml::Shutdown();
    }
    const Layout* resolve(unsigned key) {
        if(key==current) return &layout;
        current=layoutCount;
        layout={};
        body->SetClass("checking",key%3!=0);
        body->SetClass("vitals",key%3==2);
        body->SetClass("extra",key>=3);
        if(!context->Update() || !context->Render() || invalid) return nullptr;
        for(int i=0;i<int(Part::Count);i++) {
            const auto part=Part(i);
            const bool expected=part==Part::Compass ? key%3!=0 :
                part==Part::SmallEmblem ? key%3==0 :
                (part>=Part::Emblem && part<=Part::TempValue) ? key%3==2 : true;
            if((layout[part].w>0 && layout[part].h>0)!=expected) return nullptr;
        }
        current=key;
        return &layout;
    }
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size,const Rml::String& name) override {
        size={1,1};
        for(unsigned i=0;i<std::size(sources);i++) if(name==sources[i]) return i+1;
        invalid=true;
        return 0;
    }
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> v,
                                                Rml::Span<const int> indices) override {
        // ElementImage emits one quad. RmlUi guarantees immutable vertex
        // storage until ReleaseGeometry; no device resources are retained.
        if(v.size()!=4 || indices.size()!=6) {invalid=true;return 0;}
        return reinterpret_cast<Rml::CompiledGeometryHandle>(v.data());
    }
    void RenderGeometry(Rml::CompiledGeometryHandle handle,Rml::Vector2f offset,
                        Rml::TextureHandle texture) override {
        if(!handle || !texture || texture>std::size(sources)) {invalid=true;return;}
        auto v=reinterpret_cast<const Rml::Vertex*>(handle);
        auto origin=v[0].position+offset;
        auto size=v[2].position-v[0].position;
        layout.boxes[texture-1]={origin.x-5000,origin.y-5000,size.x,size.y};
    }
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    void ReleaseTexture(Rml::TextureHandle) override {}
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>,Rml::Vector2i) override {return 0;}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};
// Lifetime is owned by the plugin's graphics lock, not a static destructor
// running after graphics shutdown in a host process.
Document* document=nullptr;
}
const Layout* RmlLayout(unsigned key) {
    if(key>=layoutCount) return nullptr;
    try {
        if(!document) {
            document=new Document;
            if(!document->open()) { ResetLayout(); return nullptr; }
        }
        return document->resolve(key);
    } catch(...) {
        ResetLayout();
        return nullptr;
    }
}
void ResetLayout() {
    delete document;
    document=nullptr;
}
}
