#include "render.h"
#include <d3d9.h>
#include <cstring>

bool PaintPreview(IDirect3DDevice9* device,const void* mdl,const float* bones,
                  const float* projection,const float* zoomed,int mode,bool expectFallback,float time,
                  float progress,bool animate) {
    ib::Frame f{};
    ib::Rig rig;
    if(!f.view.init(projection) || !rig.parse(mdl) ||
        !f.wrist.locate(rig,reinterpret_cast<const ib::Mat34*>(bones),f.view)) return false;
    f.checking=mode>=2 && mode!=24;
    std::memcpy(f.view.m,zoomed,sizeof(f.view.m));
    f.spin=f.checking?88.f:27.f;
    f.pulse=.95f;
    f.revealPhase=progress;
    f.scale=f.checking?ib::inspectScale*ib::ease(progress*(.44f/.25f)):1.f;
    f.settings.panelReveal=animate;
    f.fx={time,std::fmod(time*.68f,1.f),-1,
          f.checking?ib::ease(time/.35f)*ib::ease(f.scale/ib::inspectScale):0.f};
    bool hurt=(mode&1)!=0 || mode==6 || mode==8;
    f.player={hurt?22:100,100,hurt?46:0,hurt?3:27,30,hurt?24:154,1,false};
    f.player.kind=hurt?ib::Throwable::Molotov:ib::Throwable::Pipe;
    f.player.medical=hurt?ib::Medical::Defib:ib::Medical::Kit;
    f.player.medicine=hurt?ib::Medicine::Adrenaline:ib::Medicine::Pills;
    if(mode==4) {
        f.player.throwable=0;
        f.player.kind=ib::Throwable::None;
        f.player.medical=ib::Medical::None;
        f.player.medicine=ib::Medicine::None;
    } else if(f.checking) f.hazards[0]=ib::Hazard::Bile;
    f.health=float(f.player.health);
    f.temporary=float(f.player.temporary);
    f.settings.quality=mode!=6 && mode!=8;
    f.settings.layered=mode!=7 && mode!=8;
    if(mode>=5) {
        f.player.upgrade=ib::Upgrade::Explosive;
        f.hazards[1]=ib::Hazard::Fire;
    }
    if(mode==9) {
        f.settings.details={1.2f,{-.13f,.1f,0},{7,0,0}};
        f.settings.bars={1.1f,{0,0,.05f},{26,2,6}};
        f.settings.outer={1.3f,{.05f,.05f,-.04f},{13,0,2}};
    }
    if(mode==10) f.settings.status=false;
    if(mode==11) f.settings.ammoScale=1.7f;
    if(mode==12) f.settings.ammo=false;
    if(mode==13) f.settings.details.scale=0;
    if(mode==14) f.settings.bars.scale=0;
    if(mode==15) f.settings.outer.scale=0;
    if(mode==16) f.settings.details.scale=f.settings.bars.scale=f.settings.outer.scale=0;
    if(mode==17) {f.health=68;f.temporary=87;}
    if(mode>=18) {
        // Same pose and vitals for the A-layout visual comparison.
        f.player={1,100,f.checking?87:84,f.checking?8:7,24,90};
        f.hazards[0]=f.hazards[1]=ib::Hazard::None;
        f.health=float(f.player.health);
        f.temporary=float(f.player.temporary);
        f.settings.particles=mode==19 || mode>=22;
        f.settings.scanWave=mode==19 || mode==21 || mode>=23;
        f.settings.scanlines=mode==19 || mode==20 || mode>=23;
        f.spin=f.checking?std::fmod(152.f+time*50.f,360.f):27.f;
        f.pulse=std::abs(std::sin(time*2));
        f.fx.wave=time<1.6f && f.settings.scanWave?time/1.6f:-1.f;
        if(mode==23) {
            f.settings.particleDensity=2;
            f.settings.particleSize=2;
            f.settings.particleBrightness=2;
        }
        if(mode==25) {
            f.health=89; f.temporary=11;
            f.player={89,100,11,27,30,129,1};
            f.player.kind=ib::Throwable::Molotov;
            f.player.medical=ib::Medical::Defib;
            f.player.medicine=ib::Medicine::Pills;
        }
    }
    const char* expected=f.settings.quality ?
        (expectFallback?"Compatibility (fallback)":"RmlUi + HLSL") : "Compatibility";
    // Hidden frames intentionally skip device setup. On the first frame of
    // a lift the renderer can still be waiting for its first visible draw.
    return ib::Render(device,f,true) && (f.scale<.1f || !std::strcmp(ib::RenderMode(),expected));
}
void ResetPreview() { ib::ResetGraphics(); }
