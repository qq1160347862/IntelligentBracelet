#pragma once
#include "geometry.h"
#include "sdk/ib_outputs.h"

namespace ib {
// One planar coordinate system per independently moving part. Geometry may
// grow, shrink and reorder between frames, so vertex indices are local only.
enum class SurfacePart { Effects, Ornament, Compass, Temporary, Health, Status, Divider, Ammo,
                         Squad, Rows, Leader, Card0, Card1, Card2, Card3, Card4, Count };
static_assert(int(SurfacePart::Count)-int(SurfacePart::Card0)==TipLayer::limit);
// Both the colour pass and the temporal outputs count exactly the same quads.
// The excluded range is local to one layer, before its shadows are inserted.
struct ShadowFilter {
    unsigned skipBegin=0,skipEnd=0;
    bool casts(unsigned index,const Vertex& v) const {
        if(index>=skipBegin && index<skipEnd) return false;
        return (v.c&0xffffff) && (v.shape>=0 || v.shape==-14) && (v.c>>24)>=64;
    }
};
struct OutputGeometry {
    struct Span {
        SurfacePart part;
        Plane plane;
        unsigned begin, end, shadowBegin, shadowEnd;
        Vec offset;
    };
    Span ranges[static_cast<unsigned>(SurfacePart::Count)];
    unsigned count;
    bool reverse,invalid;
    void start(SurfacePart part,const Plane& p,unsigned index);
    void shadows(unsigned first,unsigned end,const Vertex* vertices,Vec offset,ShadowFilter filter);
};

// All entry points except OutputsActive are serialized by DeviceSession::lock.
int RequestOutputs(const IB_OutputRequestV1& request);
int OutputStatus(IB_OutputStatusV1& status);
int CancelOutputs(uint64_t frameId);
bool OutputsActive();
void EndOutputFrame();
void ResetOutputs();
OutputGeometry* TrackOutputs();
bool OutputsPending();
void DrawOutputs(IDirect3DDevice9* d,const Frame& f,bool useDepth,unsigned layout,
                 const Vertex* vertices,unsigned used);
} // namespace ib
