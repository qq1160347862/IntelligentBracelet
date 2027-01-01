#include "capture.h"
#include "update.h"
#include "render.h"
#include "portraits.h"

namespace ib {
void FrameBuilder::close(FrameQueue& pending,bool temporary) {
    inspection.clear();
    if(temporary) motion.resetPose();
    else motion.clear();
    input.team.close();
    pending.clear();
}

void FrameBuilder::resetLevel() {
    tipEvents.stop();
    motion.clear();
    input.reset();
    inspection.clear();
    for(auto& entry:models) entry.key=nullptr;
    lastArms=-1;
    nextLanguageRead=0;
    ResetPlayerCache();
    portraits::Clear();
}

static const char* drawModelName(const host::Interfaces& game,const void* model) {
    if(!game.modelInfo || !model) return nullptr;
    using GetName=const char* (__thiscall*)(void*,const void*);
    auto getName=host::function<GetName>((*static_cast<void***>(game.modelInfo))[3]);
    return getName?getName(game.modelInfo,model):nullptr;
}

FrameBuilder::Result FrameBuilder::capture(const host::Interfaces& game,FrameQueue& pending,
                                           const void* hdr,const void* model,Mat34*& bones) {
    const auto key=reinterpret_cast<std::uintptr_t>(hdr);
    auto& entry=models[((key>>5)^(key>>12))%128];
    int checksum;
    std::memcpy(&checksum,static_cast<const char*>(hdr)+8,sizeof(checksum));
    if(hdr!=entry.key || model!=entry.model || checksum!=entry.checksum) {
        entry.key=nullptr;
        entry.sequence=-1;
        entry.action=Action::Other;
        entry.rig.parse(hdr,drawModelName(game,model));
        entry.model=model;
        entry.checksum=checksum;
        entry.key=hdr;
    }
    const Rig& rig=entry.rig;
    if(!rig.count) return Result::Ignored;
    double now=host::seconds();
    // Only substitute matrices in the draw call. Leave cached viewmodel
    // poses intact for the engine's attachments and any later passes.
    thread_local Mat34 pose[maxBones];
    if(!rig.separate && now-lastArms<.15) {
        inspection.weaponPass(hdr,rig,checksum,entry.sequence,entry.action,now,bones,pose);
        return Result::Ignored;
    }
    Frame& f=scratch;
    f.beginSample();
    f.modelChecksum=checksum;
    f.settings=GetSettings();
    f.qualityFallback=QualityFallbackActive();
    if(!f.settings.enabled || !f.settings.tips) tipEvents.stop();
    if(!f.settings.enabled || !game.visible()) {
        close(pending,f.settings.enabled);
        return Result::Ignored;
    }
    if(!f.view.init(host::call<const float*>(game.api,37))) return Result::InvalidView;
    // A shove can move the unmodified wrist behind the near plane for
    // several frames. Test the displayed wrist after restoring the arm.
    bool visible=f.wrist.locate(rig,bones,f.view);
    if(!visible && !(rig.separate && inspection.active && inspection.arms.count==rig.count &&
                      inspection.arms.checksum==checksum && now-inspection.last<.3)) return Result::Ignored;
    if(rig.separate) lastArms=now;
    if(f.settings.language==Language::Auto && now>=nextLanguageRead) {
        RefreshGameLanguage(game.cvars);
        nextLanguageRead=now+2;
    }
    const int local=host::call<int>(game.api,12);
    if(!ReadPlayer(game.entities,game.api,game.cvars,local,f.player)) {
        tipEvents.stop();
        close(pending);
        return Result::Ignored;
    }
    if(f.settings.tips && game.events) {
        tipEvents.start(game.events,game.api);
        tipEvents.sample(f.player,local,now,game.entities,game.modelInfo);
    }
    if(f.settings.tips && visible) f.updateNotice=update::TakeNotice();
    const auto keys=input.sample(game,f,now,motion.inspecting());
    const bool interrupt=inspection.interrupted(f.player,now,motion.inspecting(),keys);
    const float sample=motion.update(f,now,keys.pressed,interrupt);
    ViewSway lag{};
    if(sample>0 && rig.separate) {
        f.player.walking|=keys.walking;
        f.player.crouched|=keys.crouched;
        if(f.settings.viewLag==ViewLag::Sync)
            ReadViewSway(game.cvars,lag.seconds,lag.scale);
        else if(f.settings.viewLag==ViewLag::Custom)
            lag={f.settings.viewLagTime,1.6f};
    }
    inspection.apply(f,rig,checksum,now,sample,motion.inspecting(),keys.shove,bones,pose,visible,lag);
    if(!visible) { input.team.close(); return Result::Ignored; }
    if(input.team.update(f,now,motion.acceptingInput())) {
        ReadRoster(game.entities,game.api,game.cvars,local,now,f.roster);
        input.team.scroll(f,now);
        portraits::Update(f.roster,f.scroll,now,game.entities,game.modelInfo,game.files,f.team<=0);
    }
    pending.push(f,now,{f.player.health,f.player.temporary,f.player.clip,f.player.reserve,
                        rig.fore,rig.ulna,rig.hand,rig.separate});
    return Result::Published;
}
} // namespace ib
