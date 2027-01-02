#include "pose.h"
#include <cstring>
#include <cctype>

namespace ib {
namespace {
#include "sequence.inc"

template<class T> T load(const char* data,int i) {
    T result;
    std::memcpy(&result,data+i,sizeof(result));
    return result;
}
bool sane(const Mat34& m) {
    if (!m.col(3).valid()) return false;
    for(int j=0;j<3;++j) {
        const float d=m.col(j).len2();
        if (!(d>.1f && d<5.f)) return false;
    }
    return std::abs(m.col(0).cross(m.col(1)).dot(m.col(2)))>.05f;
}

bool usableOffset(Vec v) {
    float d=v.len2();
    return d>.01f && d<64*64;
}

// The MDL also stores model-to-bone transforms for skinning. Only trust a
// rigid pair with a meaningful separation. Missing matrices in custom MDLs
// must not turn an otherwise ordinary hand into a runtime-offset rig.
bool inconsistentBind(const Mat34& parent,const Mat34& child,Vec offset) {
    auto rigid=[](const Mat34& m) {
        if(!sane(m)) return false;
        for(int i=0;i<3;++i) {
            Vec axis=m.col(i);
            if(std::abs(axis.len2()-1)>.002f ||
               std::abs(axis.dot(m.col((i+1)%3)))>.002f) return false;
        }
        return true;
    };
    if(!rigid(parent) || !rigid(child)) return false;
    const Vec origin=child.inverse(child.col(3)*-1.f);
    const Vec rest=parent.rotate(origin)+parent.col(3);
    // Require a large contradiction (>25% of the rest segment). Small
    // differences and weapon-specific translations should keep 1.5.1.
    return usableOffset(rest) && (rest-offset).len2()>.0625f*rest.len2();
}

// Interpolate rigid rotations on the shortest quaternion arc. A viewmodel may
// have a reflected basis, so factor its handedness out before interpolation.
struct Quat { float x,y,z,w; };
Quat rotation(const Mat34& a,float sign) {
    Vec x=a.col(0),y=a.col(1)*sign,z=a.col(2);
    float t=x.x+y.y+z.z;
    if (t>0) return {y.z-z.y,z.x-x.z,x.y-y.x,t+1};
    if(x.x>y.y && x.x>z.z) return {1+x.x-y.y-z.z,x.y+y.x,x.z+z.x,y.z-z.y};
    if(y.y>z.z) return {x.y+y.x,1+y.y-x.x-z.z,y.z+z.y,z.x-x.z};
    return {x.z+z.x,y.z+z.y,1+z.z-x.x-y.y,x.y-y.x};
}
float dot(Quat a,Quat b) { return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w; }
Mat34 blend(const Mat34& a,const Mat34& b,float t,float sign) {
    if(t>=1) return b;
    if(t<=0) return a;
    Quat p=rotation(a,sign),q=rotation(b,sign);
    float l=(1-t)/std::sqrt(dot(p,p)),r=(dot(p,q)<0?-t:t)/std::sqrt(dot(q,q));
    const float x=p.x*l+q.x*r,y=p.y*l+q.y*r,z=p.z*l+q.z*r,w=p.w*l+q.w*r;
    const float s=2/(x*x+y*y+z*z+w*w);
    Mat34 v;
    v.set(0,{1-s*(y*y+z*z),s*(x*y+w*z),s*(x*z-w*y)});
    v.set(1,Vec{s*(x*y-w*z),1-s*(x*x+z*z),s*(y*z+w*x)}*sign);
    v.set(2,{s*(x*z+w*y),s*(y*z-w*x),1-s*(x*x+y*y)});
    v.set(3,mix(a.col(3),b.col(3),t));
    return v;
}
}

bool View::init(const float* matrix) {
    if(!matrix) return false;
    std::memcpy(m,matrix,sizeof(m));
    for(const auto& row:m) for(float n:row) if(!std::isfinite(n)) return false;
    Vec r{m[0][0],m[0][1],m[0][2]},u{m[1][0],m[1][1],m[1][2]};
    forward={m[3][0],m[3][1],m[3][2]};
    if (r.len2()<.01f || u.len2()<.01f || std::abs(forward.len2()-1)>.02f) return false;
    right=r.unit(); up=u.unit();
    eye=r*(-m[0][3]/r.len2())-u*(m[1][3]/u.len2())-forward*m[3][3];
    return eye.valid() && std::abs(right.dot(up))<.02f &&
           std::abs(right.dot(forward))<.02f && std::abs(up.dot(forward))<.02f;
}

// Resolve the current viewmodel sequence, including replacement MDLs whose
// activities are numbered differently. Never retain an engine string pointer.
Action weaponAction(const void* header,int index) {
    if(!header || index<0) return Action::Other;
    auto data=static_cast<const char*>(header);
    const int bytes=load<int>(data,76);
    if(bytes<196 || bytes>64*1024*1024) return Action::Other;
    const int count=load<int>(data,188),base=load<int>(data,192);
    constexpr int stride=212;
    if(index>=count || count>65536 || base<196 || base>bytes-count*stride) return Action::Other;
    const int desc=base+index*stride;
    for(int field:{4,8}) {
        const int rel=load<int>(data,desc+field);
        if(rel<=0 || rel>=bytes-desc) continue;
        char name[96]{};
        for(int i=0;i<95 && i<bytes-desc-rel && data[desc+rel+i];i++)
            name[i]=char(std::tolower(static_cast<unsigned char>(data[desc+rel+i])));
        if(std::strstr(name,"melee") || std::strstr(name,"shove")) return Action::Shove;
        for(auto token:{"reload","fidget","helping","pickup","pick_up","lookat","look_at","inspect"})
            if(std::strstr(name,token)) return Action::Interrupt;
    }
    return Action::Other;
}

namespace {
enum class ModelKind { Unknown, Arms, Weapon, World };

// The model selected for this draw and studiohdr_t::name need not agree.
// Only the latter is restricted to 64 bytes, including truncated names.
ModelKind modelKind(const char* name,int limit) {
    if(!name) return ModelKind::Unknown;
    char path[261]{};
    for(int i=0;i<limit && name[i];++i) {
        unsigned char c=name[i];
        path[i]=c=='\\'?'/':char(std::tolower(c));
    }
    const char* p=!std::strncmp(path,"models/",7)?path+7:path;
    const char* leaf=std::strrchr(p,'/');
    leaf=leaf?leaf+1:p;
    if(!std::strncmp(p,"survivors/survivor_",19) && !std::strchr(p+10,'/'))
        return ModelKind::World;
    if(!std::strncmp(p,"w_models/",9) || !std::strncmp(p,"weapons/w_",10))
        return ModelKind::World;
    if(!std::strncmp(leaf,"v_arms_",7) || std::strstr(p,"/arms/v_"))
        return ModelKind::Arms;
    if(std::strstr(p,"weapons/v_") || std::strstr(p,"v_models/") ||
       std::strstr(p,"/melee/v_") || std::strstr(p,"weapons/arms/"))
        return ModelKind::Weapon;
    return ModelKind::Unknown;
}
}

bool Rig::parse(const void* header,const char* drawPath) {
    count=0; upper=fore=ulna=hand=offhand=mainhand=-1; separate=false;
    preferRuntime=usableBind=false;
    bindFore=bindHand={};
    if (!header) return false;
    auto data=static_cast<const char*>(header);
    if(load<int>(data,0)!=0x54534449 || load<int>(data,4)<48 || load<int>(data,4)>49) return false;
    // The stock Nick mesh has a flared jacket cuff. Match only its MDL
    // checksum so workshop replacements keep the normal radius.
    sleeve=load<unsigned>(data,8)==0x4fb93204u ? 1.44f : 1.f;
    auto kind=modelKind(drawPath,260);
    if(kind==ModelKind::Unknown) kind=modelKind(data+12,64);
    if(kind==ModelKind::World) return false;
    constexpr int stride=216;
    int bytes=load<int>(data,76),n=load<int>(data,156),base=load<int>(data,160);
    if(n<1 || n>maxBones || bytes>64*1024*1024 || base<164 || bytes<164 || base>bytes-stride*n) return false;
    const bool infer=kind==ModelKind::Unknown;
    if(infer) {
        // Reject props cheaply. Separate arms are driven by the weapon and
        // normally have just an idle sequence. Weapons share many arm bones.
        if(n<7 || base<196) return false;
        const int sequences=load<int>(data,188);
        if(sequences<1 || sequences>3) return false;
    }
    int rightUpper=-1,rightFore=-1,rightHand=-1,rightUlna=-1;
    bool camera=false,customGrip=false;
    for(int i=0;i<n;i++) {
        int b=base+i*stride, rel=load<int>(data,b),p=load<int>(data,b+4);
        if(p>=i || p< -1 || rel<0 || rel>=bytes-b) return false;
        auto name=data+b+rel;
        if(!std::memchr(name,0,std::min(bytes-b-rel,128))) return false;
        // Reject a whole survivor even when a replacement has a misleading
        // arm filename or adds viewmodel helper bones to its world rig.
        constexpr char body[]="ValveBiped.Bip01_";
        if(!_strnicmp(name,body,sizeof(body)-1)) {
            auto part=name+sizeof(body)-1;
            if(!_stricmp(part,"Pelvis") || !_stricmp(part,"Head1") ||
               !_stricmp(part,"Head") || !_stricmp(part,"Neck1") ||
               !_stricmp(part,"L_Thigh") || !_stricmp(part,"R_Thigh") ||
               !_stricmp(part,"L_Calf") || !_stricmp(part,"R_Calf") ||
               !_stricmp(part,"L_Foot") || !_stricmp(part,"R_Foot")) return false;
        }
        auto& j=joint[i];
        j={short(p),-1};
        const Vec bind=load<Vec>(data,b+32);
        constexpr char prefix[]="ValveBiped.Bip01_L_";
        if (!_strnicmp(name,prefix,sizeof(prefix)-1)) {
            name+=sizeof(prefix)-1;
            for(short k=0;k<18;++k) if(!_stricmp(name,trackNames[k])) { j.track=k;break; }
            if (j.track==0) upper=i;
            if (j.track==1) fore=i;
            if (j.track==2) hand=i;
            if (!_stricmp(name,"Driven_ulna")) ulna=i;
        } else {
            // The Taran 2011 uses a separate animation rig. Its left gun,
            // slide, magazine and muzzle descend from tag_weapon_left, not
            // from the ValveBiped hand used to draw the survivor arms.
            if(kind==ModelKind::Weapon) {
                if(!_stricmp(name,"tag_weapon_left")) { offhand=i; customGrip=true; }
                else if(offhand<0 && !_stricmp(name,"ValveBiped.weapon_bone_l")) offhand=i;
                else if(!_stricmp(name,"ValveBiped.weapon_bone")) mainhand=short(i);
            }
            if(infer) {
                if(!_stricmp(name,"ValveBiped.Camera")) camera=true;
                if(!_stricmp(name,"ValveBiped.Bip01_R_UpperArm")) rightUpper=i;
                if(!_stricmp(name,"ValveBiped.Bip01_R_Forearm")) rightFore=i;
                if(!_stricmp(name,"ValveBiped.Bip01_R_Hand")) rightHand=i;
                if(!_stricmp(name,"ValveBiped.Bip01_R_Driven_ulna")) rightUlna=i;
            } else {
                if(fore<0 && !_stricmp(name,"L Forearm")) fore=i;
                if(hand<0 && !_stricmp(name,"L Hand")) hand=i;
            }
        }
        // Only these two MDL offsets are used by the 1.5.1 solver.
        if(i==fore) bindFore=bind;
        if(i==hand) bindHand=bind;
        if(!bind.valid() && (kind==ModelKind::Weapon || (i!=fore && i!=hand))) return false;
    }
    if(customGrip) mainhand=-1;
    if(fore<0 && hand<0 && ulna<0 && offhand<0) return false;
    if(infer) {
        auto child=[&](int bone,int parent) {
            return bone>=0 && parent>=0 && joint[bone].parent==parent;
        };
        if(!child(fore,upper) || !child(hand,fore) ||
           !child(rightFore,rightUpper) || !child(rightHand,rightFore)) return false;
        if(!camera && !(child(ulna,fore) && child(rightUlna,rightFore))) return false;
    }
    separate=kind==ModelKind::Arms || infer;
    if(separate && upper>=0 && fore>=0 && hand>=0) {
        // Cached with the parsed model. Never switch policies as the
        // weapon animation, inspection progress or camera changes.
        usableBind=usableOffset(bindFore) && usableOffset(bindHand);
        auto repeats=[&](int i) {
            return i>=0 && (load<Vec>(data,base+i*stride+32)-bindHand).len2()<1e-8f;
        };
        // Equal segment lengths alone are valid. Repeated XYZ on a third
        // joint is evidence of a placeholder table, even if its values vary
        // between mods. Do not identify models by filename or checksum.
        const bool repeated=repeats(fore) && (repeats(upper) || repeats(ulna));
        auto rest=[&](int i){return load<Mat34>(data,base+i*stride+96);};
        preferRuntime=!usableBind || repeated ||
            inconsistentBind(rest(upper),rest(fore),bindFore) ||
            inconsistentBind(rest(fore),rest(hand),bindHand);
        if(!usableBind) bindFore=bindHand={};
    }
    count=n;
    return true;
}

void HeldPose::remember(const View& camera,const Rig& rig,const Mat34* bones,int model) {
    count=0;
    if(!bones || rig.count<=0 || rig.count>maxBones) return;
    view=camera; checksum=model; count=rig.count;
    std::memcpy(saved,bones,sizeof(Mat34)*count);
}

bool HeldPose::restore(const View& camera,const Rig& rig,Mat34* bones,int model,int root,float weight) const {
    if(!bones || !count || count!=rig.count || model!=checksum || root>=count || root< -1) return false;
    bool follow[maxBones]{};
    auto rotate=[&](Vec v) {
        return camera.forward*view.forward.dot(v)+camera.right*view.right.dot(v)+camera.up*view.up.dot(v);
    };
    for(int i=0;i<count;i++) {
        int p=rig.joint[i].parent;
        if(root>=0 && i!=root && !(p>=0 && p<i && follow[p])) continue;
        follow[i]=true;
        if(!sane(saved[i]) || (saved[i].col(3)-view.eye).len2()>256*256) continue;
        Mat34 locked;
        for(int k=0;k<3;k++) locked.set(k,rotate(saved[i].col(k)));
        locked.set(3,camera.eye+rotate(saved[i].col(3)-view.eye));
        if(weight<1 && sane(bones[i])) {
            float sign=locked.col(0).cross(locked.col(1)).dot(locked.col(2))<0?-1.f:1.f;
            bones[i]=blend(bones[i],locked,weight,sign);
        } else bones[i]=locked;
    }
    return true;
}

bool Rig::offhandStowed(const Mat34* bones) const {
    if(!bones || mainhand<0 || offhand<0 || hand<0 ||
       mainhand>=count || offhand>=count || hand>=count) return false;
    // Item reach can overlay idle without changing the sequence. The left
    // pistol parks beside the right one while the palm moves away. A large
    // custom grip offset alone is not evidence of this handoff.
    const Vec left=bones[offhand].col(3);
    const float pair=(left-bones[mainhand].col(3)).len2();
    if(!(pair<3.5f*3.5f)) return false;
    const float grip=(left-bones[hand].col(3)).len2();
    return grip>std::max(pair,2.25f*2.25f) &&
           sane(bones[offhand]) && sane(bones[mainhand]) && sane(bones[hand]);
}

bool Rig::moveOffhand(Mat34* bones,const Mat34& before,const Mat34& after) const {
    if(!bones || separate || offhand<0 || offhand>=count || count>maxBones ||
       !sane(before) || !sane(after) || !sane(bones[offhand])) return false;
    // The left gun has its own root next to the arm. Transform only its
    // subtree, preserving the slide and magazine animation in hand space.
    bool follows[maxBones]{};
    for(int i=offhand;i<count;i++) {
        const int p=joint[i].parent;
        if(i!=offhand && (p<0 || p>=i || !follows[p])) continue;
        follows[i]=true;
        if(!sane(bones[i])) continue;
        for(int k=0;k<3;k++)
            bones[i].set(k,after.rotate(before.inverse(bones[i].col(k))));
        bones[i].set(3,after.col(3)+after.rotate(before.inverse(bones[i].col(3)-before.col(3))));
    }
    return true;
}

bool Rig::inspect(const View& view, Mat34* bones,float frame,bool keepGrip,
                  const Mat34* unblended,BoneOffsets mode) const {
    if(!separate || !bones || !(frame>0 && frame<38) || upper<0 || fore<0 || hand<0 ||
       upper>=count || fore>=count || hand>=count || count>maxBones ||
       joint[fore].parent!=upper || joint[hand].parent!=fore || !sane(bones[fore]) ||
       !sane(bones[upper]) || !sane(bones[hand])) return false;
    const float weight=ease((frame-1)/8)*ease((38-frame)/9);
    if(weight<.001f) return false;
    // The weapon and arms have already been merged by the game. MDL bind
    // offsets can be placeholders. Measure before the world-space hold blend
    // so a rotating arm keeps its full length during both transitions.
    const Mat34* src=unblended ? unblended : bones;
    const bool legacyBoneOffsets=mode==BoneOffsets::Legacy ||
                                (mode==BoneOffsets::Auto && !preferRuntime);
    if(legacyBoneOffsets && !usableBind) return false;
    if(src!=bones && (!sane(src[upper]) || !sane(src[fore]) || !sane(src[hand]))) return false;
    auto localOffset=[&](int p,int i,Vec& offset) {
        Vec delta=src[i].col(3)-src[p].col(3);
        float length2=delta.len2();
        if(!(length2>.01f && length2<64*64)) return false;
        offset=src[p].inverse(delta);
        // Preserve the measured distance even on uniformly scaled rigs.
        float local2=offset.len2();
        if(!(local2>1e-8f)) return false;
        if(std::abs(local2-length2)>.0001f*length2)
            offset=offset*std::sqrt(length2/local2);
        return true;
    };
    Vec foreOffset=bindFore,handOffset=bindHand;
    if(!legacyBoneOffsets) {
        if(!localOffset(upper,fore,foreOffset) || !localOffset(fore,hand,handOffset)) return false;
    } else if(mode==BoneOffsets::Auto) {
        // A collapsed first draw must not be retained in the pose lock.
        if(!usableOffset(src[fore].col(3)-src[upper].col(3)) ||
           !usableOffset(src[hand].col(3)-src[fore].col(3))) return false;
    }
    int k=int(frame);
    float sign=bones[fore].col(0).cross(bones[fore].col(1)).dot(bones[fore].col(2))<0?-1.f:1.f;
    auto fromView=[&](Vec p){p.y*=sign; return view.rotate(p);};
    Mat34 dst[maxBones];
    bool moved[maxBones]{};
    Vec target=mix(sequence[k][2].col(3),sequence[k+1][2].col(3),frame-k);
    // Keep the display visible at both narrow and wide viewmodel FOVs.
    target.y-=1.55f;
    if(keepGrip) target.y+=1.20f;
    target.x+=std::max(0.f, std::sqrt(view.m[1][0]*view.m[1][0]+view.m[1][1]*view.m[1][1]+view.m[1][2]*view.m[1][2])-1.96f)*5;
    for(int i=upper;i<count;i++) {
        const auto& j=joint[i];
        int p=j.parent;
        if(i!=upper && (p<0 || !moved[p])) continue;
        if(!sane(bones[i])) continue;
        moved[i]=true;
        if(!keepGrip && j.track>=thumbTrack) {
            // Interpolate in the parent's frame. World-space blending can
            // turn the thumb through the palm during a large wrist rotation.
            Mat34 local{};
            for(int a=0;a<3;a++) local.set(a,bones[p].inverse(bones[i].col(a)));
            Mat34 pose=blend(sequence[k][j.track],sequence[k+1][j.track],frame-k,1);
            local=blend(local,pose,weight,1);
            for(int a=0;a<3;a++) dst[i].set(a,dst[p].rotate(local.col(a)));
        } else if(j.track>=0 && (!keepGrip || j.track<=2)) {
            Mat34 pose=blend(sequence[k][j.track],sequence[k+1][j.track],frame-k,1);
            for(int a=0;a<3;a++) {
                Vec axis=pose.col(a);
                if(keepGrip && i==hand) {
                    // Aim the left barrel forward and down, clear of the
                    // right wrist. Work in view space before mirroring.
                    constexpr float yaw=32*rad,pitch=15*rad;
                    float x=axis.x*std::cos(yaw)-axis.y*std::sin(yaw);
                    float y=axis.x*std::sin(yaw)+axis.y*std::cos(yaw);
                    axis={x*std::cos(pitch)+axis.z*std::sin(pitch),y,
                          axis.z*std::cos(pitch)-x*std::sin(pitch)};
                }
                pose.set(a,fromView(axis));
            }
            pose.set(3,bones[i].col(3));
            dst[i]=blend(bones[i],pose,weight,sign);
        } else {
            // Roll helpers and fingers gripping a pistol keep their local rotation.
            for(int a=0;a<3;a++) dst[i].set(a,dst[p].rotate(bones[p].inverse(bones[i].col(a))));
        }
        if(i==hand) {
            dst[i].set(3,mix(bones[i].col(3),view.eye+fromView(target),weight));
            dst[fore].set(3,dst[i].col(3)-dst[fore].rotate(handOffset));
            dst[upper].set(3,dst[fore].col(3)-dst[upper].rotate(foreOffset));
        }
    }
    // Rebuild children in parent order, including the driven ulna. Never edit
    // the weapon, right arm, entity bone cache or animation sequence.
    for(int i=upper;i<count;i++) if(moved[i]) {
        if (i!=upper && i!=fore && i!=hand) {
            const auto& j=joint[i];
            Vec offset;
            if(i!=ulna || legacyBoneOffsets || j.parent!=fore || !sane(src[i]) || !localOffset(fore,i,offset))
                offset=bones[j.parent].inverse(bones[i].col(3)-bones[j.parent].col(3));
            dst[i].set(3,dst[j.parent].col(3)+dst[j.parent].rotate(offset));
        }
        if(!sane(dst[i])) return false;
    }
    for(int i=upper;i<count;i++) if(moved[i]) bones[i]=dst[i];
    return true;
}

bool Wrist::locate(const Rig& rig,const Mat34* bones,const View& view) {
    auto usable=[&](int i){return i>=0 && i<rig.count && sane(bones[i]) &&
        (bones[i].col(3)-view.eye).len2()<96*96;};
    if(!bones) return false;
    bool elbow=usable(rig.fore),hand=usable(rig.hand),driven=usable(rig.ulna);
    if(!elbow && !hand && !driven) return false;
    sleeve=rig.sleeve;
    const Mat34& arm=bones[elbow?rig.fore:(driven?rig.ulna:rig.hand)];
    Vec h=hand?bones[rig.hand].col(3):Vec{},u=driven?bones[rig.ulna].col(3):Vec{};
    Vec dir=hand?h-arm.col(3):Vec{};
    fwd=(dir.len2()>1 && dir.len2()<24*24)?dir.unit():arm.col(0).unit();
    up=(arm.col(2)-fwd*fwd.dot(arm.col(2))).unit();
    right=fwd.cross(up);
    if(right.dot(arm.col(1))>0) right=right*(-1);
    if(hand && driven && (h-u).len2()>.25f && (h-u).len2()<10*10) center=mix(u,h,.62f);
    else if(hand && elbow) center=mix(arm.col(3),h,.871f);
    else if(driven) center=u+fwd*2.2f;
    else if(hand) center=h-fwd*1.35f;
    else center=arm.col(3)+fwd*9.1f;
    return right.len2()>.95f && (center-view.eye).dot(view.forward)>1.f;
}
} // namespace ib
