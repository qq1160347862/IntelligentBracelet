#pragma once
#include "bone_offsets.h"
#include <cmath>
#include <algorithm>
#include <cstdint>

namespace ib {
constexpr float rad = 0.017453292519943295f;
inline float sat(float t) { return std::clamp(t,0.f,1.f); }
inline float ease(float t) { t = sat(t); return t*t*(3-2*t); }

struct Vec {
    float x,y,z;
    Vec operator+(Vec b) const { return {x+b.x,y+b.y,z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x,y-b.y,z-b.z}; }
    Vec operator*(float k) const { return {x*k,y*k,z*k}; }
    float dot(Vec b) const { return x*b.x+y*b.y+z*b.z; }
    Vec cross(Vec b) const { return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x}; }
    float len2() const { return dot(*this); }
    Vec unit() const { return *this*(1.f/std::sqrt(std::max(1e-14f,len2()))); }
    bool valid() const { return len2()<1e11f; }
};
inline Vec mix(Vec a,Vec b,float t) { return a+(b-a)*t; }
struct Mat34 {
    float m[3][4];
    Vec col(int j) const { return {m[0][j],m[1][j],m[2][j]}; }
    void set(int j,Vec a) { m[0][j]=a.x; m[1][j]=a.y; m[2][j]=a.z; }
    Vec rotate(Vec v) const { return col(0)*v.x+col(1)*v.y+col(2)*v.z; }
    Vec inverse(Vec v) const { return {col(0).dot(v),col(1).dot(v),col(2).dot(v)}; }
};
struct View {
    float m[4][4];
    Vec eye,right,up,forward;
    bool init(const float* matrix);
    Vec rotate(Vec v) const { return forward*v.x-right*v.y+up*v.z; }
};
constexpr int maxBones = 256;
enum class Action { Other, Interrupt, Shove };
Action weaponAction(const void* header,int sequence);
struct Rig {
    int count=0, upper=-1, fore=-1, ulna=-1, hand=-1, offhand=-1;
    short mainhand=-1;
    bool separate=false, preferRuntime=false, usableBind=false;
    float sleeve=1.f;
    Vec bindFore{},bindHand{};
    struct Joint { short parent,track; } joint[maxBones];
    bool parse(const void* header,const char* drawPath=nullptr);
    bool inspect(const View& view,Mat34* bones,float frame,bool keepGrip=false,
                 const Mat34* unblended=nullptr,BoneOffsets mode=BoneOffsets::Auto) const;
    bool moveOffhand(Mat34* bones,const Mat34& before,const Mat34& after) const;
    bool offhandStowed(const Mat34* bones) const;
};
// A draw-only snapshot. Both models are reprojected into the current view,
// so moving or turning never leaves a hand or a pistol behind.
struct HeldPose {
    View view{};
    Mat34 saved[maxBones]{};
    int count=0, checksum=0;
    void remember(const View& camera,const Rig& rig,const Mat34* bones,int model);
    bool restore(const View& camera,const Rig& rig,Mat34* bones,int model,int root=-1,float weight=1) const;
};
struct Wrist {
    Vec center,fwd,right,up;
    float sleeve=1.f;
    bool locate(const Rig& rig,const Mat34* bones,const View& view);
};
} // namespace ib
