#pragma once
#include "frame_queue.h"
#include "input_router.h"
#include "inspection.h"
#include "motion.h"
#include "player_events.h"

namespace ib {
// Client-side state. The only handoff to D3D is a bounded value snapshot.
class FrameBuilder {
    struct ModelCache {
        const void* key=nullptr;
        const void* model=nullptr;
        int checksum=0, sequence=-1;
        Action action=Action::Other;
        Rig rig;
    } models[128]{};
    double lastArms=-1, nextLanguageRead=0;
    Frame scratch{};
    Motion motion;
    Inspection inspection;
    TipEvents tipEvents;
    void close(FrameQueue& pending,bool temporary=false);
public:
    InputRouter input;
    void resetLevel();
    void stop() { tipEvents.stop(); CancelMenuKey(); }
    enum class Result { Ignored, Published, InvalidView };
    Result capture(const host::Interfaces& game,FrameQueue& pending,const void* hdr,
                   const void* model,Mat34*& bones);
};
} // namespace ib
