// Uses synthetic MDLs by default. Run tools/arm_fixture.py for all eight stock rigs.
#include "../src/inspection.h"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace {
using namespace ib;
using Bones = std::vector<Mat34>;
constexpr float nanValue = std::numeric_limits<float>::quiet_NaN();
const char* model = "synthetic";
float frame = 0;

#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "pose.cpp:%d: %s (model %s frame %.1f)\n", __LINE__, #test, model, frame); \
    std::exit(1); \
} } while (false)

bool close(Vec a, Vec b, float tolerance = .006f) {
    return (a - b).len2() < tolerance * tolerance;
}
float determinant(const Mat34& m) {
    return m.col(0).cross(m.col(1)).dot(m.col(2));
}
Mat34 at(Vec p) {
    return {{{1,0,0,p.x},{0,1,0,p.y},{0,0,1,p.z}}};
}

// Source's row-major world-to-clip matrix, with horizontal FOV specified at 4:3.
View camera(Vec eye = {}, Vec direction = {1,0,0}, float fov = 54) {
    const Vec f = direction.unit(), r = f.cross({0,0,1}).unit(), u = r.cross(f);
    const float sy = (4.f / 3) / std::tan(fov * .5f * rad);
    const Vec rows[] = {r * (sy * 9 / 16), u * sy, f * (4096.f / 4095), f};
    float matrix[16]{};
    for (int i = 0; i < 4; ++i) {
        const Vec row = rows[i];
        std::memcpy(matrix + i * 4, &row, sizeof(row));
        matrix[i * 4 + 3] = -row.dot(eye);
    }
    matrix[11] -= 4096.f / 4095;
    View v;
    CHECK(v.init(matrix) && close(v.eye, eye));
    CHECK(close(v.right, r) && close(v.up, u) && close(v.forward, f));
    return v;
}

// Place the bind-pose forearm in front of the camera. Reflect the entire model
// across the view's vertical plane when testing left-handed viewmodels.
Bones place(const View& v, const Bones& bind, int fore, float sign) {
    Bones result = bind;
    const auto& ref = bind[fore];
    for (auto& b : result) {
        for (int j = 0; j < 4; ++j) {
            Vec local = ref.inverse(b.col(j) - (j == 3 ? ref.col(3) : Vec{}));
            if (j == 3) local = local + Vec{15,4,-4};
            local.y *= sign;
            b.set(j, v.rotate(local) + (j == 3 ? v.eye : Vec{}));
        }
    }
    return result;
}

void animation(const Rig& rig, const Bones& bind, float fov, BoneOffsets mode=BoneOffsets::Auto) {
    const View view = camera({-7284.25f, 4079, 455.625f}, {.75f,-.25f,.61f}, fov);
    const Bones normal = place(view, bind, rig.fore, 1), flipped = place(view, bind, rig.fore, -1);
    auto reflect = [&](Vec p) { return p - view.right * (2 * view.right.dot(p)); };
    bool left[maxBones]{};
    for (int i = 0; i < rig.count; ++i) {
        const int p = rig.joint[i].parent;
        left[i] = i == rig.upper || (p >= 0 && left[p]);
    }
    CHECK(left[rig.hand] && left[rig.ulna]);
    // Keep the wrist, held grip and displayed bones in the same pose.
    // No pose adjustment may leak to the engine, right arm or camera.
    for(bool dual:{false,true}) {
        Frame sample{};
        sample.settings.boneOffsetMode=mode;
        sample.view=view;
        sample.player.dual=dual;
        sample.player.speed=260;
        Inspection inspect;
        Bones source=normal, output=normal, still=normal;
        CHECK(rig.inspect(view,still.data(),20,dual,nullptr,mode));
        bool visible=false;
        for(int step=0;step<=20;++step) {
            Mat34* data=source.data();
            inspect.apply(sample,rig,123,step*.01,20,true,false,data,output.data(),visible);
            CHECK(visible && data==output.data() && inspect.movingGun==dual);
            if(dual) CHECK(close(inspect.after.col(3),output[rig.hand].col(3)));
        }
        CHECK(!close(output[rig.hand].col(3),still[rig.hand].col(3)));
        CHECK(!std::memcmp(source.data(),normal.data(),rig.count*sizeof(Mat34)));
        CHECK(!std::memcmp(&sample.view,&view,sizeof(View)));
        Wrist wrist;
        CHECK(wrist.locate(rig,output.data(),view) && close(wrist.center,sample.wrist.center));
        for(int i=0;i<rig.count;++i) {
            if(!left[i]) CHECK(!std::memcmp(&output[i],&normal[i],sizeof(Mat34)));
            else if(i!=rig.upper) {
                const int p=rig.joint[i].parent;
                CHECK(close(output[p].inverse(output[i].col(3)-output[p].col(3)),
                            still[p].inverse(still[i].col(3)-still[p].col(3))));
            }
        }
    }
    HeldPose held;
    held.remember(view,rig,normal.data(),123);
    Bones disturbed=normal;
    for(auto& b:disturbed) b.set(3,b.col(3)+Vec{2,1,-1});
    Bones recovered=disturbed;
    CHECK(held.restore(view,rig,recovered.data(),123,rig.upper));
    for(int i=0;i<rig.count;i++)
        CHECK(close(recovered[i].col(3),(left[i]?normal[i]:disturbed[i]).col(3)));
    for (frame = 0; frame <= 38; frame += .5f) {
        Bones a = normal, b = flipped;
        const bool active = frame > 1 && frame < 38;
        CHECK(rig.inspect(view, a.data(), frame, false, nullptr, mode) == active);
        CHECK(rig.inspect(view, b.data(), frame, false, nullptr, mode) == active);
        for (int i = 0; i < rig.count; ++i) {
            if (!active || !left[i]) {
                // Right hand, weapon, spine and camera stay bit-for-bit unchanged.
                CHECK(std::memcmp(&a[i], &normal[i], sizeof(Mat34)) == 0);
                CHECK(std::memcmp(&b[i], &flipped[i], sizeof(Mat34)) == 0);
                continue;
            }
            CHECK(std::abs(determinant(a[i]) - 1) < .002f);
            CHECK(std::abs(determinant(b[i]) + 1) < .002f);
            for (int j = 0; j < 4; ++j) {
                Vec origin = j == 3 ? view.eye : Vec{};
                CHECK(close(reflect(a[i].col(j) - origin), b[i].col(j) - origin));
            }
            if (i == rig.upper) continue;
            const int p = rig.joint[i].parent;
            const Vec original = bind[p].inverse(bind[i].col(3) - bind[p].col(3));
            CHECK(close(a[p].inverse(a[i].col(3) - a[p].col(3)), original));
            CHECK(close(b[p].inverse(b[i].col(3) - b[p].col(3)), original));
            if (rig.joint[i].track >= 15) {
                // The thumb bends toward the curled fingers but never rolls
                // across its bind Y/Z axes, including on entry and release.
                for (int axis : {1,2}) {
                    Vec rest = bind[rig.hand].inverse(bind[i].col(axis));
                    CHECK(a[rig.hand].inverse(a[i].col(axis)).dot(rest) > .35f);
                }
            }
        }
        Wrist wa, wb;
        CHECK(wa.locate(rig, a.data(), view) && wb.locate(rig, b.data(), view));
        CHECK(close(reflect(wa.center - view.eye), wb.center - view.eye));
        CHECK(close(reflect(wa.right), wb.right) && close(reflect(wa.up), wb.up));
        if (frame >= 10 && frame <= 24) {
            const Vec d = wa.center - view.eye;
            const float z = view.forward.dot(d);
            const float sy = (4.f / 3) / std::tan(fov * .5f * rad);
            CHECK(z > 1 && std::abs(d.dot(view.right) * sy * 9 / 16) < z);
            CHECK(std::abs(d.dot(view.up) * sy) < z);
            if (frame == 20) CHECK(!close(a[rig.hand].col(3), normal[rig.hand].col(3), 1));
        }
    }
    frame = 0;
}

struct Bone {
    int name, parent;
    char padding[24];
    Vec offset;
    char rest[172];
};
struct Header {
    int magic = 0x54534449, version = 49, checksum = 0;
    char path[64] = "WEAPONS\\ARMS\\V_ARMS_TEST.mdl";
    int length = sizeof(Header);
    char padding[76]{};
    int count = 7, start = 164;
    Bone bones[7]{};
    char names[7][64] = {
        "ValveBiped.Bip01_L_UpperArm", "ValveBiped.Bip01_L_Forearm",
        "ValveBiped.Bip01_L_Hand", "ValveBiped.Bip01_L_Driven_ulna",
        "ValveBiped.Bip01_L_Finger4", "ValveBiped.Bip01_R_Hand", "ValveBiped.weapon_bone"
    };
    Header() {
        constexpr int parents[] = {-1,0,1,1,2,-1,5};
        for (int i = 0; i < count; ++i) {
            bones[i].name = static_cast<int>(offsetof(Header, names)) + 64*i - start - 216*i;
            bones[i].parent = parents[i];
        }
        bones[1].offset = {11,0,0};
        bones[2].offset = {10,0,0};
    }
};
static_assert(sizeof(Bone) == 216 && offsetof(Header, bones) == 164);

void customArms() {
    struct Custom {
        int magic=0x54534449,version=49,checksum=0;
        char path[64]="survivors/custom/skin/1.mdl";
        int length=sizeof(Custom);
        char padding[76]{};
        int count=10,start=408;
        char reserved[24]{};
        int sequences=1;
        char rest[216]{};
        Bone bones[10]{};
        char names[10][64]={
            "ValveBiped.Bip01_L_UpperArm","ValveBiped.Bip01_L_Forearm",
            "ValveBiped.Bip01_L_Driven_ulna","ValveBiped.Bip01_L_Hand",
            "ValveBiped.Bip01_R_UpperArm","ValveBiped.Bip01_R_Forearm",
            "ValveBiped.Bip01_R_Driven_ulna","ValveBiped.Bip01_R_Hand",
            "ValveBiped.Camera","custom_cuff"
        };
        Custom() {
            constexpr int parents[]={-1,0,1,1,-1,4,5,5,-1,3};
            for(int i=0;i<count;++i) {
                bones[i].name=int(offsetof(Custom,names))+64*i-start-216*i;
                bones[i].parent=parents[i];
            }
        }
    } h;
    static_assert(offsetof(Custom,bones)==408 && offsetof(Custom,sequences)==188);
    Rig rig;
    CHECK(rig.parse(&h,"models/custom/other/mesh.mdl") && rig.separate);
    CHECK(rig.upper==0 && rig.fore==1 && rig.ulna==2 && rig.hand==3);
    CHECK(!rig.parse(&h,"models/survivors/survivor_gambler.mdl"));
    CHECK(!rig.parse(&h,"models/weapons/w_rifle.mdl"));
    CHECK(rig.parse(&h,"models/v_models/v_rifle.mdl") && !rig.separate);
    h.sequences=23;
    CHECK(!rig.parse(&h));
    h.sequences=0;
    CHECK(!rig.parse(&h));
    h.sequences=2;
    strcpy_s(h.names[8],"sleeve");
    CHECK(rig.parse(&h) && rig.separate);
    h.bones[6].parent=4;
    CHECK(!rig.parse(&h));
    h=Custom{};
    strcpy_s(h.names[2],"sleeve_L");
    strcpy_s(h.names[6],"sleeve_R");
    CHECK(rig.parse(&h) && rig.separate && rig.ulna<0);
    h.bones[7].parent=4;
    CHECK(!rig.parse(&h));
    h=Custom{};
    h.bones[3].parent=0;
    CHECK(!rig.parse(&h));
    h=Custom{};
    for(auto part:{"Pelvis","Head1","Neck1","L_Thigh","R_Calf","L_Foot"}) {
        sprintf_s(h.names[9],"ValveBiped.Bip01_%s",part);
        CHECK(!rig.parse(&h) && !rig.count && !rig.separate);
        CHECK(!rig.parse(&h,"models/weapons/arms/v_arms_custom.mdl") && !rig.count);
    }
    h=Custom{};
    std::memset(h.path,'x',64);
    CHECK(rig.parse(&h) && rig.separate);
    h.sequences=4;
    CHECK(!rig.parse(&h));
    CHECK(rig.parse(&h,"MODELS\\WEAPONS\\ARMS\\V_ARMS_CUSTOM.MDL") && rig.separate);
}

// The engine's merged arm and its separate pistol model are drawn in two
// passes. A replacement can have usable matrices but placeholder MDL offsets.
void mergedArms(const Rig& pistols, const Bones& weapon) {
    Header h;
    for (auto& b : h.bones) b.offset = {1,1,4};
    Rig arms;
    CHECK(arms.parse(&h) && arms.separate);
    CHECK(arms.preferRuntime && arms.usableBind);
    const Bones rest = {at({3.6683f,4,-4}), at({14.5757f,4,-4}), weapon[pistols.hand],
                        at({21.444f,4,-4}), at({25,6,-3}), weapon[0], weapon[3]};
    animation(arms,rest,54);
    auto relative = [](const Mat34& parent, const Mat34& child, int axis) {
        return parent.inverse(child.col(axis) - (axis == 3 ? parent.col(3) : Vec{}));
    };
    for (bool dual : {false,true}) {
        Frame f{};
        f.view = camera();
        f.player.dual = dual;
        // Flip the menu preference during a single inspection. The cached
        // rig, hand target and original animation must survive both changes.
        CHECK(f.settings.boneOffsetMode==BoneOffsets::Auto);
        Inspection switching;
        Bones first, raw = rest;
        for (int pass = 0; pass < 4; ++pass) {
            f.settings.boneOffsetMode = pass==1 ? BoneOffsets::Legacy :
                                        pass==2 ? BoneOffsets::Runtime : BoneOffsets::Auto;
            Bones out = rest;
            Mat34* data = raw.data();
            bool visible = false;
            switching.apply(f,arms,123,pass*.01,20,true,false,data,out.data(),visible);
            CHECK(visible && data == out.data() && switching.movingGun == dual);
            if (!pass) first = out;
            for (int i : {arms.fore,arms.hand}) {
                const int p = arms.joint[i].parent;
                CHECK(close(relative(out[p],out[i],3), pass==1 ? h.bones[i].offset : relative(rest[p],rest[i],3)));
            }
            for (int i : {arms.hand,4,5,6})
                CHECK(!std::memcmp(&first[i],&out[i],sizeof(Mat34)));
            if (pass>=2) CHECK(!std::memcmp(first.data(),out.data(),out.size()*sizeof(Mat34)));
            CHECK(!std::memcmp(raw.data(),rest.data(),raw.size()*sizeof(Mat34)));
        }
        Inspection inspect;
        int sequence = -1;
        Action action = Action::Other;
        double now = 0;
        for (float step : {2.f,5.f,20.f,33.5f,38.f}) {
            frame = step;
            now += .05;
            const bool active = step < 38, shove = step == 20;
            Bones source = rest, output = rest, gun = weapon, moved = weapon;
            if (shove || (!dual && (step == 5 || step == 33.5f))) {
                // A 90-degree turn keeps the same local bone lengths, but
                // interpolating the two endpoints in world space shortens them.
                auto turn = [&](Mat34& m) {
                    for (int j = 0; j < 4; ++j) {
                        Vec pivot = j == 3 ? rest[arms.upper].col(3) : Vec{};
                        Vec v = m.col(j) - pivot;
                        m.set(j,pivot + Vec{-v.y,v.x,v.z});
                    }
                };
                for (int i : {0,1,2,3,4}) turn(source[i]);
                for (int i : {1,2,4,5,6}) turn(gun[i]);
            }
            const Bones input = source, gunInput = gun;
            Mat34 *pose = source.data(), *pistol = gun.data();
            bool visible = false;
            inspect.apply(f,arms,123,now,step,active,shove,pose,output.data(),visible);
            if (dual)
                inspect.weaponPass(nullptr,pistols,456,sequence,action,now,pistol,moved.data());
            CHECK(!std::memcmp(source.data(),input.data(),input.size()*sizeof(Mat34)));
            CHECK(!std::memcmp(gun.data(),gunInput.data(),gun.size()*sizeof(Mat34)));
            CHECK(inspect.movingGun == (dual && active));
            CHECK(pistol == (dual && active ? moved.data() : gun.data()));
            CHECK(pose == (active ? output.data() : source.data()));
            if (!active) continue;
            CHECK(visible);
            for (int i : {arms.fore,arms.hand,arms.ulna}) {
                const int p = arms.joint[i].parent;
                CHECK(close(relative(pose[p],pose[i],3),relative(rest[p],rest[i],3)));
            }
            if (!dual && step == 5) {
                // 1.5.1 used the blended ulna, even when a locked pose existed.
                Bones held = source;
                CHECK(inspect.arms.restore(f.view,arms,held.data(),123,arms.upper,inspect.lockWeight));
                Vec expected = relative(held[arms.fore],held[arms.ulna],3);
                CHECK(!close(expected,relative(rest[arms.fore],rest[arms.ulna],3)));
                CHECK(arms.inspect(f.view,held.data(),step,false,inspect.arms.saved,BoneOffsets::Legacy));
                CHECK(close(relative(held[arms.fore],held[arms.ulna],3),expected));
            }
            if (!dual) continue;
            for (int i : {2,4,5,6}) for (int j = 0; j < 4; ++j)
                CHECK(close(relative(pose[arms.hand],pistol[i],j),
                            relative(rest[arms.hand],weapon[i],j)));
            CHECK(!std::memcmp(&pistol[3],&weapon[3],sizeof(Mat34)));
        }
    }
    frame = 0;
}

void dualPistols() {
    Header h;
    strcpy_s(h.path, "v_models\\v_dual_pistolA.mdl");
    model = h.path;
    h.checksum = static_cast<int>(0xfa403844u);
    // Interleave the two weapons to distinguish subtree traversal from an
    // index range. The left slide has a child of its own, as on the stock MDL.
    constexpr int parents[] = {-1,-1,1,0,2,2,5};
    constexpr const char* names[] = {
        "ValveBiped.Bip01_R_Hand", "ValveBiped.Bip01_L_Hand",
        "ValveBiped.weapon_bone_l", "ValveBiped.weapon_bone",
        "magazine_l", "slide_l", "slide_helper_l"
    };
    for (int i = 0; i < h.count; ++i) {
        h.bones[i].parent = parents[i];
        strcpy_s(h.names[i], names[i]);
    }
    Rig rig;
    CHECK(rig.parse(&h) && !rig.separate && rig.offhand == 2 && rig.hand == 1);
    const Mat34 before = {{{0,-1,0,25},{1,0,0,4},{0,0,1,-4}}};
    const Mat34 after = {{{1,0,0,18},{0,0,-1,-2},{0,1,0,0}}};
    const Bones original = {at({25,-4,-4}), before, at({26,5,-3}), at({26,-5,-3}),
                            at({26,5,-5}), at({28,5,-2}), at({29,5,-2})};
    mergedArms(rig,original);
    // The pickup overlay keeps the idle sequence. The left weapon is
    // already in the right hand, so moving it with the palm makes it float.
    CHECK(rig.mainhand==3 && !rig.offhandStowed(original.data()));
    Bones reaching=original;
    reaching[2]=at({26,-5,-5.34f});
    CHECK(rig.offhandStowed(reaching.data()));
    Bones farGrip=reaching;
    farGrip[3]=at({26,-15,-5.34f});
    CHECK(!rig.offhandStowed(farGrip.data()));
    Bones closeGrip=original;
    closeGrip[3]=at({26,4,-3});
    CHECK(!rig.offhandStowed(closeGrip.data()));
    Frame f{};
    f.player.dual=true;
    f.view=::camera();
    Inspection inspection;
    int seq=0;
    Action action=Action::Other;
    for (int step=0;step<3;step++) {
        bool active=step!=1;
        inspection.begin(f,10+.01*step,active?20.f:0.f,active,false);
        inspection.before=before; inspection.after=after;
        inspection.movingGun=active;
        Bones input=step==2 ? original : reaching, output(input.size());
        Mat34* ptr=input.data();
        inspection.weaponPass(nullptr,rig,h.checksum,seq,action,inspection.last,ptr,output.data());
        CHECK(ptr==(step==2 ? output.data() : input.data()));
        CHECK(inspection.interrupted(f.player,inspection.last,active,{true})==(step!=2));
        if(step!=2) CHECK(!inspection.gun.count);
    }
    HeldPose grip;
    View camera{};
    camera.forward={1,0,0}; camera.right={0,-1,0}; camera.up={0,0,1};
    grip.remember(camera,rig,original.data(),h.checksum);
    Bones shoved=original;
    shoved[3]=after; shoved[6]=after;
    camera.eye={10,5,0}; camera.forward={0,1,0}; camera.right={1,0,0};
    CHECK(!grip.restore(camera,rig,shoved.data(),0,2));
    CHECK(grip.restore(camera,rig,shoved.data(),h.checksum,2));
    CHECK(close(shoved[3].col(3),after.col(3)));
    CHECK(close(shoved[6].col(3),{5,34,-2}));
    for (float sign : {1.f,-1.f}) {
        auto mirror = [sign](Mat34 m) {
            for (float& value : m.m[1]) value *= sign;
            return m;
        };
        Bones bind = original;
        for (auto& b : bind) b = mirror(b);
        Bones moved = bind;
        CHECK(rig.moveOffhand(moved.data(),mirror(before),mirror(after)));
        for (int i = 0; i < rig.count; ++i) {
            if (i != 2 && i != 4 && i != 5 && i != 6) {
                CHECK(!std::memcmp(&moved[i],&bind[i],sizeof(Mat34)));
                continue;
            }
            // +90° around X after undoing the old hand's +90° around Z.
            Mat34 expected{};
            for (int j = 0; j < 4; ++j) {
                const Vec v = original[i].col(j) - (j == 3 ? before.col(3) : Vec{});
                expected.set(j, Vec{v.y,-v.z,-v.x} + (j == 3 ? after.col(3) : Vec{}));
            }
            expected = mirror(expected);
            for (int j = 0; j < 4; ++j) CHECK(close(moved[i].col(j),expected.col(j)));
        }
    }

    auto reject = [&](const Bones& input, const Mat34& from, const Mat34& to) {
        Bones b = input;
        CHECK(!rig.moveOffhand(b.data(),from,to));
        CHECK(!std::memcmp(b.data(),input.data(),b.size()*sizeof(Mat34)));
    };
    CHECK(!rig.moveOffhand(nullptr,before,after));
    reject(original,at({nanValue,0,0}),after);
    reject(original,before,Mat34{});
    Bones broken = original;
    broken[2] = {};
    reject(broken,before,after);
    strcpy_s(h.names[2], "ValveBiped.weapon_bone_l_helper");
    CHECK(rig.parse(&h) && rig.offhand == -1);
    reject(original,before,after);
    // Workshop Taran 2011: left tag underneath a non-Valve wrist,
    // with an independent right tag and an interleaved left slide.
    strcpy_s(h.names[1], "j_wrist_le");
    strcpy_s(h.names[2], "tag_weapon_left");
    strcpy_s(h.names[3], "tag_weapon_right");
    strcpy_s(h.names[5], "j_gun1");
    strcpy_s(h.names[6], "j_slide1");
    CHECK(rig.parse(&h) && rig.offhand==2 && rig.mainhand<0);
    Bones custom=original;
    CHECK(rig.moveOffhand(custom.data(),before,after));
    for(int i=0;i<rig.count;++i) {
        bool left=i==2 || i==4 || i==5 || i==6;
        CHECK(left == !close(custom[i].col(3),original[i].col(3)));
    }
    strcpy_s(h.names[1], names[1]);
    strcpy_s(h.names[2], names[2]);
    h.bones[6].parent = 6;
    CHECK(!rig.parse(&h) && rig.count == 0);
    reject(original,before,after);
    model = "synthetic";
}

void synthetic() {
    Header h;
    Rig rig;
    CHECK(rig.parse(&h) && rig.separate && rig.count == 7);
    CHECK(rig.upper == 0 && rig.fore == 1 && rig.hand == 2 && rig.ulna == 3);
    const View view = camera();
    const Bones bind = {at({4,4,-4}), at({15,4,-4}), at({25,4,-4}), at({20,2,-4}),
                        at({28,3,-5}), at({20,-4,-5}), at({24,-3,-5})};
    animation(rig, bind, 54);
    // Ordinary-looking metadata can differ from the live proportions too.
    // Preserve the whole local vector, including both transverse components.
    Bones custom = bind;
    custom[rig.upper] = at({3.25f,4.3f,-4.5f});
    custom[rig.hand] = at({24.5f,4.4f,-4.2f});
    animation(rig,custom,54,BoneOffsets::Runtime);
    CHECK(!rig.preferRuntime && rig.usableBind);
    // An animated weapon can translate the palm even with a correct MDL.
    // Compare the actual output (including the cuff) with both forced paths.
    for(bool dual:{false,true}) for(float t:{3.f,20.f,35.f}) {
        Bones automatic=custom,legacy=custom,runtime=custom;
        CHECK(rig.inspect(view,automatic.data(),t,dual));
        CHECK(rig.inspect(view,legacy.data(),t,dual,nullptr,BoneOffsets::Legacy));
        CHECK(rig.inspect(view,runtime.data(),t,dual,nullptr,BoneOffsets::Runtime));
        CHECK(!std::memcmp(automatic.data(),legacy.data(),legacy.size()*sizeof(Mat34)));
        CHECK(!close(automatic[rig.fore].col(3),runtime[rig.fore].col(3)));
        CHECK(close(automatic[rig.hand].col(3),runtime[rig.hand].col(3)));
    }
    // The separate arm model must keep its existing finger curl around the left gun.
    Bones grip = bind;
    CHECK(rig.joint[4].track > 2 && rig.inspect(view,grip.data(),20,true));
    CHECK(!close(grip[2].col(3),bind[2].col(3)));
    for (int j = 0; j < 3; ++j)
        CHECK(close(grip[2].inverse(grip[4].col(j)),bind[2].inverse(bind[4].col(j))));
    CHECK(close(grip[2].inverse(grip[4].col(3)-grip[2].col(3)),bind[4].col(3)-bind[2].col(3)));
    Wrist wrist;
    Bones b = bind;
    auto expect = [&](Vec p) {
        CHECK(wrist.locate(rig, b.data(), view) && close(wrist.center, p));
        CHECK(close(wrist.fwd,{1,0,0}) && close(wrist.up,{0,0,1}));
    };
    expect({23.1f,3.24f,-4}); // A lateral ulna offset must affect the wrist.
    b[3] = {};
    expect({23.71f,4,-4});
    b[2] = {};
    expect({24.1f,4,-4});
    b[1] = {};
    CHECK(!wrist.locate(rig, b.data(), view));
    b[2] = bind[2];
    expect({23.65f,4,-4});
    b[2] = {};
    b[3] = bind[3];
    expect({22.2f,2,-4});
    b[3] = at({150,0,0});
    CHECK(!wrist.locate(rig, b.data(), view));
    b[3] = at({-10,0,0});
    CHECK(!wrist.locate(rig, b.data(), view));
    b[3] = at({nanValue,0,0});
    CHECK(!wrist.locate(rig, b.data(), view));
    CHECK(!wrist.locate(rig, nullptr, view));
    b = bind;
    CHECK(!rig.inspect(view, b.data(), nanValue) && !rig.inspect(view, nullptr, 20));
    b[1].set(1, b[1].col(0));
    CHECK(!rig.inspect(view, b.data(), 20));

    // A corrupt first frame must neither move a single bone nor poison
    // the inspection lock for the remaining frames of this inspection.
    for (auto d : {0.f,.001f,200.f,nanValue}) {
        Frame f{};
        f.view=view;
        Inspection inspect;
        Bones source=bind, output=bind;
        source[rig.hand].set(3,source[rig.fore].col(3)+Vec{d,0,0});
        Mat34* data=source.data();
        bool visible=false;
        inspect.apply(f,rig,42,0,20,true,false,data,output.data(),visible);
        CHECK(data==source.data() && !inspect.arms.count);
        source[rig.hand]=bind[rig.hand];
        inspect.apply(f,rig,42,.01,20,true,false,data,output.data(),visible);
        CHECK(visible && data==output.data() && inspect.arms.count==rig.count);
        CHECK(!std::memcmp(source.data(),bind.data(),bind.size()*sizeof(Mat34)));
    }
    b=bind;
    for (auto& bone:b) for(int c=0;c<4;++c) bone.set(c,bone.col(c)*1.25f);
    const Bones scaled=b;
    CHECK(rig.inspect(view,b.data(),20,false,nullptr,BoneOffsets::Runtime));
    for(int i:{rig.fore,rig.hand,rig.ulna}) {
        const int p=rig.joint[i].parent;
        CHECK(close(b[p].inverse(b[i].col(3)-b[p].col(3)),scaled[i].col(3)-scaled[p].col(3)));
    }

    b = bind;
    strcpy_s(h.path, "weapons/v_rifle.mdl");
    CHECK(rig.parse(&h) && !rig.separate && !rig.inspect(view, b.data(), 20));
    expect({23.1f,3.24f,-4});
    strcpy_s(h.names[1], "L Forearm");
    strcpy_s(h.names[2], "L Hand");
    strcpy_s(h.names[3], "ValveBiped.Bip01_R_Driven_ulna");
    CHECK(rig.parse(&h) && rig.ulna == -1 && rig.fore == 1 && rig.hand == 2);
    expect({23.71f,4,-4});
    strcpy_s(h.path, "survivors/survivor_test.mdl");
    CHECK(!rig.parse(&h) && rig.count == 0);

    CHECK(!rig.parse(nullptr));
    h = Header{};
    h.version = 51;
    CHECK(!rig.parse(&h));
    h.version = 48;
    CHECK(rig.parse(&h));
    h.length = 200;
    CHECK(!rig.parse(&h));
    h = Header{};
    h.count = maxBones + 1;
    CHECK(!rig.parse(&h));
    h = Header{};
    h.bones[6].parent = 6;
    CHECK(!rig.parse(&h) && !rig.inspect(view, b.data(), 20));
    h = Header{};
    h.bones[0].name = h.length;
    CHECK(!rig.parse(&h));
    h = Header{};
    std::memset(h.names[6], 'a', 64);
    CHECK(!rig.parse(&h));
    h = Header{};
    h.bones[3].offset.x = nanValue;
    CHECK(!rig.parse(&h));
    for(float invalid:{0.f,.01f,100.f,nanValue}) {
        h=Header{};
        h.bones[2].offset.x=invalid;
        CHECK(rig.parse(&h) && rig.preferRuntime && !rig.usableBind);
        b=bind;
        CHECK(!rig.inspect(view,b.data(),20,false,nullptr,BoneOffsets::Legacy));
        CHECK(!std::memcmp(b.data(),bind.data(),b.size()*sizeof(Mat34)));
        CHECK(rig.inspect(view,b.data(),20));
    }
    // Independent inverse bind transforms take precedence over a single
    // damaged segment. Equal-length segments are valid on their own.
    h=Header{};
    h.bones[1].offset=h.bones[2].offset;
    CHECK(rig.parse(&h) && !rig.preferRuntime);
    for(int i=0;i<3;++i) {
        const Mat34 inv=at({float(-10*i),0,0});
        std::memcpy(reinterpret_cast<char*>(&h.bones[i])+96,&inv,sizeof(inv));
    }
    CHECK(rig.parse(&h) && !rig.preferRuntime);
    h.bones[2].offset={1,3,2};
    CHECK(rig.parse(&h) && rig.preferRuntime);
    h.bones[2].offset={10,.01f,.02f};
    CHECK(rig.parse(&h) && !rig.preferRuntime);
    for(auto& joint:h.bones) joint.offset={2,-2,6};
    CHECK(rig.parse(&h) && rig.preferRuntime);
    h=Header{};
    CHECK(rig.parse(&h) && !rig.preferRuntime);
    View invalid;
    float m[16]{};
    CHECK(!invalid.init(nullptr) && !invalid.init(m));
    m[1] = m[5] = m[12] = 1;
    CHECK(!invalid.init(m));
    std::memcpy(m, view.m, sizeof(m));
    m[10] = nanValue;
    CHECK(!invalid.init(m));
}

void fixture(const char* name) {
    model = name;
    std::ifstream file(std::string("build/fixtures/v_arms_") + name + ".dat",
                       std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamsize>(file.tellg());
    CHECK(size > 164 && size < 16*1024*1024);
    std::vector<char> data(static_cast<size_t>(size));
    CHECK(file.seekg(0).read(data.data(), size));
    int length;
    std::memcpy(&length, data.data() + 76, sizeof(length));
    CHECK(length >= 164 && length <= size);
    Rig rig;
    CHECK(rig.parse(data.data()) && rig.separate);
    CHECK(rig.usableBind && !rig.preferRuntime);
    CHECK(rig.upper >= 0 && rig.fore >= 0 && rig.ulna >= 0 && rig.hand >= 0);
    const Rig stock=rig;
    std::memset(data.data()+12,0,64);
    std::memcpy(data.data()+12,"custom/model.mdl",sizeof("custom/model.mdl"));
    CHECK(rig.parse(data.data(),"models/l4n/s/alternate/mesh.mdl") && rig.separate);
    CHECK(rig.upper==stock.upper && rig.fore==stock.fore && rig.ulna==stock.ulna &&
          rig.hand==stock.hand && rig.count==stock.count && rig.sleeve==stock.sleeve);
    Bones bind(rig.count);
    const auto bytes = bind.size() * sizeof(Mat34);
    CHECK(length + bytes <= data.size());
    std::memcpy(bind.data(), data.data() + length, bytes);
    const Vec origin = bind[rig.fore].col(3);
    auto distance = [&](int i) { return std::sqrt((bind[i].col(3) - origin).len2()); };
    CHECK(std::abs(distance(rig.ulna) - 6.868f) < .02f);
    CHECK(std::abs(distance(rig.hand) - 10.424f) < .02f);
    for (float fov : {40.f, 54.f, 80.f}) animation(rig, bind, fov);
    std::printf("pose %s: %d bones, forearm %d ulna %d hand %d\n",
                name, rig.count, rig.fore, rig.ulna, rig.hand);
}
} // namespace

int main() {
    {
        char header[512]{};
        auto field=[&](int offset,int n){std::memcpy(header+offset,&n,sizeof(n));};
        field(76,sizeof(header)); field(188,1); field(192,200); field(204,220);
        for(auto label:{"ItemPickup","helping_hand_retract","ACT_VM_FIDGET","reload_empty","inspect"}) {
            std::memcpy(header+420,label,std::strlen(label)+1);
            CHECK(weaponAction(header,0)==Action::Interrupt);
        }
        std::memcpy(header+420,"melee",6);
        CHECK(weaponAction(header,0)==Action::Shove);
        std::memcpy(header+420,"fire_left",10);
        CHECK(weaponAction(header,0)==Action::Other);
        CHECK(weaponAction(header,1)==Action::Other);
        field(204,9999);
        CHECK(weaponAction(header,0)==Action::Other);
    }
    synthetic();
    customArms();
    dualPistols();
    namespace fs = std::filesystem;
    bool fixtures = false;
    if (fs::is_directory("build/fixtures")) {
        for (const auto& item : fs::directory_iterator("build/fixtures"))
            if (item.path().extension() == ".dat") fixtures = true;
    }
    if (fixtures) {
        for (auto name : {"bill","francis","louis","zoey","producer_new","mechanic_new",
                          "gambler_new","coach_new"}) fixture(name);
    }
    std::puts(fixtures ? "pose tests passed (synthetic + 8 stock rigs)" :
                         "pose tests passed (synthetic only)");
    return 0;
}
