#pragma once
#include "pose.h"
#include "settings.h"
#include "player.h"
#include "tip_types.h"
#include <type_traits>

namespace ib {
// Input for the current game-side sample only. No virtual keys reach the rig.
struct InspectionInput {
    bool pressed=false, weaponLook=false, shove=false;
    bool walking=false, crouched=false;
};

inline constexpr double adrenalineSpeed=260.;  // Stock adrenaline_run_speed, also the visual speed limit.
inline constexpr float inspectScale=.7f;
enum class Hazard { None, Fire, Bile };
struct Effects {
    double time=0;        // Local simulation seconds, includes speed changes.
    float lines=0;        // Wrapped phase of the fine raster.
    float wave=-1;        // Normalised sweep age, negative between sweeps.
    float focus=0;        // Ramp in as the inspection dial becomes visible.
    float decoration=1;   // Idle attenuation of nonessential visuals only.
    unsigned glitch=0;   // 0 is steady, 1..4 select a short detail-layer tear.
    float radius() const {return wave*3.76f;}
    float strength() const {return ease(wave*8)*ease((1-wave)*5);}
};
// The hot part of a snapshot has no team rows or engine-owned pointers.
struct FrameData {
    View view;
    Wrist wrist;
    Player player;
    Settings settings;
    float health,temporary,spin,pulse;
    float scale=1;
    bool checking=false;
    Hazard hazards[2]{};
    float flash=1;
    int modelChecksum=0;
    Effects fx;
    TipLayer tips;
    Tip updateNotice=Tip::Count;
    float revealPhase=1; // Inspection only, independent of the arm's final pose.
    float team=0, detail=1, scroll=0;
    // Read the renderer's last published capability once at capture. Never
    // overwrite the INI preference, which also requests recovery after Reset.
    bool qualityFallback=false;
    bool qualityActive() const { return settings.quality && !qualityFallback; }
};
struct Frame : FrameData {
    Roster roster{};
    void beginSample() {
        static_cast<FrameData&>(*this)=FrameData{};
        roster.count=0;
    }
    // Rows past count are private scratch storage. Every consumer is bounded
    // by count. Copy the active prefix only, with no allocation or refcount.
    void copySample(const Frame& source) {
        static_cast<FrameData&>(*this)=source;
        roster.count=std::clamp(source.roster.count,0,Roster::capacity);
        if(roster.count) std::copy_n(source.roster.rows,roster.count,roster.rows);
    }
};
static_assert(std::is_trivially_copyable_v<Frame>);
} // namespace ib
