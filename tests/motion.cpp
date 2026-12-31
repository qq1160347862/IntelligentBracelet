// Run the real animation clock with synthetic key events.
#include "../src/motion.h"
#include "../src/inspection_sway.h"
#include "../src/hologram.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#undef near // Win32 legacy macro pulled in by d3d9.h

namespace {
#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "motion.cpp:%d: %s\n", __LINE__, #test); \
    std::exit(1); \
} } while (false)

bool near(float a, float b) { return std::abs(a - b) < .001f; }

void inspectionMotion() {
    using namespace ib;
    Frame f{};
    auto turn=[&](float degrees) {
        const float angle=degrees*rad;
        f.view.forward={std::cos(angle),std::sin(angle),0};
        f.view.right={std::sin(angle),-std::cos(angle),0};
        f.view.up={0,0,1};
    };
    turn(0);
    auto gait=[&](float speed,bool duck,bool walk,int fps=120) {
        InspectionSway motion;
        f.player.speed=speed;
        f.player.crouched=duck;
        f.player.walking=walk;
        float total=0;
        for(int i=0;i<=2*fps;++i) {
            const auto pose=motion.target(f,double(i)/fps,{});
            CHECK(pose.eye.valid() && pose.eye.len2()<.09f && near(pose.right.len2(),1));
            CHECK(near(pose.right.dot(pose.up),0) && near(pose.up.len2(),1));
            if(i>fps) total+=pose.eye.len2();
        }
        return total/fps;
    };
    CHECK(gait(0,false,false)==0);
    const float crouch=gait(130,true,false),walk=gait(130,false,true),normal=gait(130,false,false);
    CHECK(crouch>0 && crouch<walk && walk<normal && gait(130,true,true)==crouch);
    const float cap=gait(260,false,false);
    CHECK(cap>normal && cap==gait(2500,false,false) && near(cap,gait(260,false,false,30)));
    f.player.airborne=true;
    CHECK(gait(400,false,false)==0);
    f.player.airborne=false;
    f.player.incapacitated=true;
    CHECK(gait(100,false,false)==0);
    f.player.incapacitated=false;
    f.settings.inspectBob=false;
    CHECK(gait(260,false,false)==0);
    f.settings.inspectBob=true;
    InspectionSway motion;
    for(int i=0;i<=60;++i) motion.target(f,i/60.,{});
    f.player.speed=0;
    CHECK(motion.target(f,1.01,{}).eye.len2()>1e-3f);
    for(int i=1;i<=60;++i) motion.target(f,1.+i/60.,{});
    CHECK(motion.target(f,2.01,{}).eye.len2()==0);

    // Direction history follows elapsed time, independently of stride,
    // frame rate, repeated samples and the +180/-180 degree yaw seam.
    f.settings.inspectBob=false;
    auto turnLag=[&](int fps,ViewSway lag) {
        motion.reset();
        for(int i=0;i<fps;++i) {
            turn(120.f+90.f*i/fps);
            motion.target(f,double(i)/fps,lag);
        }
        turn(-150);
        const Vec delta=motion.target(f,1,lag).eye;
        CHECK((delta-motion.target(f,1,lag).eye).len2()<1e-9f);
        CHECK(delta.len2()<=.337f && delta.dot(f.view.right)>=0);
        return delta.dot(f.view.right);
    };
    const float expected=1.6f*std::sin(9*rad);
    for(int fps:{30,60,144,300}) CHECK(near(turnLag(fps,{.1f,1.6f}),expected));
    CHECK(turnLag(120,{.5f,1.6f})>expected && turnLag(120,{.1f,.8f})<expected);
    CHECK(turnLag(60,{0,1.6f})==0 && turnLag(60,{.1f,0})==0);
    turnLag(60,{.1f,1.6f});
    turn(60);
    CHECK(motion.target(f,1.4,{.1f,1.6f}).eye.len2()==0);
    turn(10);
    CHECK(motion.target(f,.5,{.1f,1.6f}).eye.len2()==0);
    std::puts("PASS: bounded walk/duck/slow gait, stop, air, turn lag and history reset");
}

void particleField() {
    using namespace ib;
    Frame f{};
    f.view.forward={1,0,0};
    f.view.right={0,1,0};
    f.view.up={0,0,1};
    Plane p{{14,0,0},f.view.right,f.view.up};
    holo::Exclusion panel;
    struct Sample {
        int count=0,depth=0;
        unsigned tags[holo::limit]{};
        DWORD colors[holo::limit]{};
        Vec centres[holo::limit]{};
    };
    auto draw=[&]() {
        Sample sample;
        holo::field(f,p,2.54f,panel,[&](Vertex a,Vertex b,Vertex c,Vertex d){
            unsigned tag=unsigned(a.h), i=tag&255u;
            CHECK(i<holo::limit && !sample.tags[i] && a.h==b.h && a.h==c.h && a.h==d.h);
            sample.tags[i]=tag+1;
            sample.colors[i]=a.c;
            Vec pos=sample.centres[i]=(a.p+c.p)*.5f;
            CHECK(pos.valid() && (a.c>>24)>0);
            sample.depth+=!near(pos.x,p.o.x);
            ++sample.count;
        });
        return sample;
    };
    f.fx.time=1.16;
    auto held=draw();
    CHECK(held.count>=24 && held.count<=31);
    f.fx.focus=1;
    auto check=draw();
    CHECK(check.count>=72 && check.count<=84 && check.depth>65);
    f.settings.particleDensity=2;
    auto full=draw();
    CHECK(full.count>=144 && full.count<=168);
    for(int i=0;i<holo::limit;++i) if(check.tags[i]) {
        CHECK(check.tags[i]==full.tags[i]);
        CHECK((check.centres[i]-full.centres[i]).len2()<1e-9f);
    }
    // Neither combat events nor the sweeping highlight may alter an
    // autonomous particle's position, color or history slot.
    for(Upgrade upgrade:{Upgrade::Fire,Upgrade::Explosive,Upgrade::None}) {
        f.player.upgrade=upgrade;
        f.player.health=upgrade==Upgrade::Fire?1:100;
        f.player.clip=20;
        f.fx.wave=.8f;
        const auto again=draw();
        for(int i=0;i<holo::limit;++i) if(full.tags[i]) {
            CHECK(full.tags[i]==again.tags[i]);
            CHECK((full.colors[i]&0xffffff)==0xffffff && full.colors[i]==again.colors[i]);
            CHECK((full.centres[i]-again.centres[i]).len2()<1e-9f);
        }
    }
    f.settings.particleColor={78,188,238,255};
    const auto custom=draw();
    for(auto color:custom.colors) if(color) CHECK((color&0xffffff)==0x4ebcee);
    f.settings.particleColor.a=93;
    f.settings.particleBrightness=2;
    f.fx.decoration=.58f;
    const auto dim=draw();
    for(auto color:dim.colors) CHECK((color>>24)<=53);
    f.settings.particleColor.a=255;
    f.settings.particleBrightness=1;
    f.fx.decoration=1;
    f.fx.time+=3;
    auto later=draw();
    int moved=0;
    for(int i=0;i<holo::limit;++i) if(full.tags[i] && later.tags[i]) {
        CHECK((full.tags[i]==later.tags[i])==(i<holo::orbits+holo::motes));
        moved+=(later.centres[i]-full.centres[i]).len2()>.0001f;
    }
    CHECK(moved>full.count*.90f);
    f.settings.layered=false;
    CHECK(draw().depth==0);
    panel.box(f.view,p,-6,-6,6,6);
    CHECK(draw().count==0);
    panel={};
    f.settings.particleDensity=0;
    CHECK(draw().count==0);
    f.settings.particleDensity=1;
    f.settings.bars.scale=0;
    CHECK(draw().count==0);
    f.settings.bars.scale=1;
    f.settings.particleColor.a=0;
    CHECK(draw().count==0);
    f.settings.particleColor.a=255;
    f.settings.particles=false;
    CHECK(draw().count==0);
    std::printf("PASS: particle slots, depth, reuse, exclusion. Held %d, inspect %d, maximum density %d\n",
                held.count,check.count,full.count);
}

// Optional, CPU only. Both cases keep the particle field itself on and feed
// identical snapshots to the real motion clock. Include writing the quads.
void benchmark() {
    using namespace ib;
    using Clock=std::chrono::steady_clock;
    constexpr int frames=6000, rounds=7;
    Vertex vertices[6*holo::limit];
    volatile unsigned checksum=0;
    for(int mode:{0,1,2}) {
        const bool inspect=mode!=0;
        auto run=[&](bool enabled) {
            Motion motion;
            Frame f{};
            f.view.forward={1,0,0};
            f.view.right={0,1,0};
            f.view.up={0,0,1};
            Plane ring{{14,0,0},f.view.right,f.view.up};
            holo::Exclusion panel;
            panel.box(f.view,ring,-1,-1,1,1);
            f.settings.dynamicOpacity=f.settings.digitalGlitch=enabled;
            f.settings.particleDensity=mode==2?2.f:1.f;
            f.player={90,100,0,25,30,120};
            for(int i=0;i<480;++i) motion.update(f,i/120.,inspect);
            auto start=Clock::now();
            for(int i=0;i<frames;++i) {
                if(inspect) {
                    f.player.health=(i/90)%2?90:60;
                    f.player.upgrade=(i/90)%2?Upgrade::Fire:Upgrade::Explosive;
                }
                motion.update(f,4.+i/120.,inspect);
                unsigned n=0;
                holo::field(f,ring,2.54f,panel,[&](Vertex a,Vertex b,Vertex c,Vertex d){
                    for(auto v:{a,b,c,c,d,a}) vertices[n++]=v;
                });
                CHECK(n && n<=6*holo::limit);
                const auto& sample=vertices[(i*13u)%n];
                checksum+=sample.c+unsigned((sample.p.y+8)*1000);
            }
            return std::chrono::duration<double,std::micro>(Clock::now()-start).count()/frames;
        };
        double off[rounds],on[rounds];
        for(int i=0;i<rounds;++i) {
            if(i%2) { on[i]=run(true); off[i]=run(false); }
            else { off[i]=run(false); on[i]=run(true); }
        }
        std::sort(off,off+rounds);
        std::sort(on,on+rounds);
        std::printf("Motion + particle field (%s) median us/frame off %.3f on %.3f\n",
                    mode==0?"idle":mode==1?"inspect active":"max active",
                    off[rounds/2],on[rounds/2]);
    }
    CHECK(checksum!=0);
}

struct Run {
    ib::Motion motion;
    ib::Frame f{};
    int now = 0;
    float sample = 0;

    explicit Run(bool toggle = false) {
        f.settings.toggle = toggle;
        f.player.health = 90;
        f.player.temporary = 10;
        f.player.clip = 30;
        f.player.capacity = 40;
    }

    void tick(int ms, bool pressed) {
        CHECK(ms >= now);
        now = ms;
        sample = motion.update(f, ms / 1000., pressed);
        CHECK(sample >= 0 && sample <= 38);
        CHECK(f.scale >= 0 && f.scale <= 1);
        CHECK(f.spin >= 0 && f.spin < 360 && f.pulse >= 0 && f.pulse <= 1);
    }
    void until(int ms, bool pressed) {
        while (now + 10 < ms) tick(now + 10, pressed);
        tick(ms, pressed);
    }
    bool idle() const { return !f.checking && near(f.scale, 1) && near(sample, 0); }
    bool open() const {
        return f.checking && near(f.scale, .7f) && sample >= 20 && sample <= 22;
    }
    void reverse() {
        // Samples 20..22 of checkbracelet have identical wrist transforms.
        // At a key edge 1 ms later, neither the hand nor the ring should snap.
        auto pose = [](float k) { return k <= 20 ? k : std::max(20.f, k - 2.f); };
        float before = sample, scale = f.scale;
        tick(now + 1, true);
        if (std::abs(pose(before) - pose(sample)) > .2f || std::abs(scale - f.scale) > .04f) {
            std::fprintf(stderr, "Discontinuity at %d ms: pose %.3f -> %.3f, scale %.3f -> %.3f\n",
                         now, before, sample, scale, f.scale);
            std::exit(1);
        }
    }
};

void digitalGlitch() {
    struct Case { float speed; bool down; int period; double duration; };
    const Case cases[]={{0,false,6,.2},{130,false,4,.3},{260,false,2,.4},
                        {4000,false,2,.4},{4000,true,6,.2}};
    for(int hz:{30,60,144}) for(bool inspect:{false,true}) for(auto c:cases) {
        Run r(true);
        auto& p=r.f.player;
        auto& s=r.f.settings;
        s.dynamicOpacity=s.scanWave=s.particles=false;
        p.speed=c.speed;
        p.incapacitated=c.down;
        unsigned phases=0;
        int bursts=0,frames=0;
        unsigned prior=0;
        for(int i=0;i<13*hz;++i) {
            double time=i/double(hz);
            if(c.down && i%hz==0) --p.health;
            r.motion.update(r.f,time,inspect);
            auto step=r.f.fx.glitch;
            CHECK(step<=4);
            if(step) {
                CHECK(inspect?r.f.checking && near(r.f.scale,ib::inspectScale):!r.f.checking);
                phases|=1u<<step;
                if(!prior) CHECK(i==++bursts*c.period*hz);
                ++frames;
            }
            r.motion.update(r.f,time,inspect);
            CHECK(step==r.f.fx.glitch);
            prior=step;
        }
        CHECK(phases==30 && bursts==12/c.period);
        CHECK(std::abs(frames/double(hz)-bursts*c.duration)<=bursts/double(hz));
    }
    // Acceleration halfway through an idle cycle consumes the remaining
    // half in one second. Braking mid-tear must not truncate it.
    Run ramp;
    ramp.tick(0,false);
    ramp.until(3000,false);
    ramp.f.player.speed=900;
    ramp.tick(3000,false);
    ramp.until(3999,false);
    CHECK(!ramp.f.fx.glitch);
    ramp.tick(4000,false);
    CHECK(ramp.f.fx.glitch==1);
    ramp.f.player.speed=0;
    ramp.tick(4000,false);
    ramp.until(4399,false);
    CHECK(ramp.f.fx.glitch==4);
    ramp.tick(4400,false);
    CHECK(!ramp.f.fx.glitch);
    ramp.until(9999,false);
    CHECK(!ramp.f.fx.glitch);
    ramp.tick(10000,false);
    CHECK(ramp.f.fx.glitch==1);

    for(int i=0;i<7;++i) {
        Run r;
        r.tick(0,false);
        r.until(6020,false);
        CHECK(r.f.fx.glitch==1);
        auto& s=r.f.settings;
        switch(i) {
        case 0: s.quality=false; break;
        case 1: s.digitalGlitch=false; break;
        case 2: s.details.scale=0; break;
        case 3: s.ammo=false; break;
        case 4: r.f.player.reloading=true; break;
        case 5: case 6: break; // Weapon action or hold input.
        }
        r.motion.update(r.f,6.04,i==6,i==5);
        CHECK(!r.f.fx.glitch);
        s.quality=s.digitalGlitch=s.ammo=true;
        s.details.scale=1;
        r.f.player.reloading=false;
        r.motion.update(r.f,6.09,false);
        CHECK(!r.f.fx.glitch);
    }
    Run r(true);
    r.tick(0,true);
    r.until(6080,false);
    CHECK(r.open() && r.f.fx.glitch);
    r.tick(6081,true);
    CHECK(!r.f.fx.glitch);
    r.tick(6800,false);
    CHECK(r.idle() && !r.f.fx.glitch);
    std::puts("PASS: glitch cadence and duration at idle, downed, mid-speed, adrenaline, overspeed and interruptions");
}

void feedback() {
    using ib::Upgrade;
    Run r;
    auto& f=r.f;
    auto& p=f.player;
    const auto& fx=f.fx;
    r.tick(0,false);
    r.until(2500,false);
    CHECK(fx.decoration==1);
    r.until(3125,false);
    CHECK(near(fx.decoration,.79f));
    --p.temporary;
    r.until(4000,false);
    CHECK(near(fx.decoration,.58f));
    --p.clip;
    r.tick(4010,false);
    CHECK(near(fx.decoration,.58f));
    r.until(4080,false);
    CHECK(near(fx.decoration,.79f));
    --p.clip;
    r.tick(4080,false);
    r.until(4160,false);
    CHECK(fx.decoration==1);
    r.until(8100,false);
    CHECK(near(fx.decoration,.58f));
    r.until(13200,true);
    CHECK(r.open() && fx.decoration==1);
    r.until(18000,false);
    CHECK(r.idle() && near(fx.decoration,.58f));
    p.health-=15;
    p.upgrade=Upgrade::Fire;
    r.tick(18010,false);
    r.until(18200,false);
    CHECK(fx.decoration==1);
    r.until(22200,false);
    CHECK(near(fx.decoration,.58f));
    p.upgrade=Upgrade::None;
    r.until(22400,false);
    CHECK(fx.decoration==1);
    p.incapacitated=true;
    p.health=300;
    r.until(26700,false);
    CHECK(fx.decoration==1);
    p.incapacitated=false;
    p.health=1;
    r.until(31000,false);
    CHECK(fx.decoration==1);
    p.health=80;
    p.temporary=0;
    r.until(35500,false);
    CHECK(near(fx.decoration,.58f));
    p.biled=true;
    r.until(38000,false);
    CHECK(fx.decoration==1);
    p.biled=false;
    p.clip=1;
    r.until(42000,false);
    CHECK(fx.decoration==1);
    p.clip=30;
    f.settings.dynamicOpacity=false;
    r.until(47000,false);
    p.temporary=20;
    r.until(47110,false);
    CHECK(fx.decoration==1);
    f.settings.quality=false;
    r.tick(47120,false);
    CHECK(fx.decoration==1);
    f.settings.quality=f.settings.dynamicOpacity=true;
    p.temporary-=5;
    r.until(47340,false);
    CHECK(fx.decoration==1);
    r.tick(47800,false); // gap resets the clock
    r.until(47900,false);
    CHECK(fx.decoration==1);
    p.upgrade=Upgrade::Explosive;
    r.until(51035,false);
    CHECK(near(fx.decoration,.79f));
    p.onFire=true;
    r.tick(51035,false);
    CHECK(near(fx.decoration,.79f));
    r.until(51105,false);
    CHECK(near(fx.decoration,.895f));
    r.until(55800,false);
    CHECK(fx.decoration==1);

    for(int fps:{30,60,144}) {
        ib::Motion m;
        ib::Frame frame{};
        frame.player.health=90;
        for(int i=0;i<=fps*4;++i) m.update(frame,double(i)/fps,false);
        CHECK(near(frame.fx.decoration,.58f));
        frame.player.health=70;
        for(int i=0;i<=fps/2;++i) m.update(frame,4.+double(i)/fps,false);
        CHECK(frame.fx.decoration==1);
    }
    std::puts("PASS: idle/wake, critical HUD, damage, healing, upgraded ammo, duplicate passes, resets and 30/60/144 Hz");
}

void panelReveal() {
    using ib::holo::Reveal;
    Run r(true);
    auto panel=[&] {return Reveal::sample(r.f,true);};
    r.tick(0,true);
    r.until(490,false);
    CHECK(!r.f.checking && panel().ammo==1);
    float prev=0;
    for(int ms=500;ms<=960;ms+=5) {
        r.tick(ms,false);
        if(!r.f.checking) continue;
        auto a=panel();
        CHECK(a.ammo>=prev && a.ammo<=a.status && a.status<=a.divider && a.divider<=1);
        prev=a.ammo;
        if(ms==580) CHECK(a.outer>0 && !a.bars && !a.divider);
        if(ms==625) {
            CHECK(a.outer>a.bars && a.bars>0 && !a.divider && !a.status && !a.ammo);
            CHECK(Reveal::sample(r.f,false).bars==1);
        }
        if(ms==790) {
            CHECK(a.outer==1 && a.bars>a.divider);
            CHECK(a.ammo>0 && a.status<1 && a.divider>a.status && a.status>a.ammo);
            CHECK(Reveal::sample(r.f,false).ammo==1);
            r.f.settings.panelReveal=false;
            CHECK(panel().ammo==1 && panel().status==1 && panel().divider==1 && panel().bars==1);
            r.f.settings.panelReveal=true;
            r.f.settings.status=false;
            CHECK(near(panel().ammo,a.status));
            r.f.settings.status=true;
        }
    }
    CHECK(r.open() && prev==1);
    r.tick(961,true);
    r.until(1005,false);
    const auto before=panel();
    CHECK(before.ammo>0 && before.status<1);
    r.tick(1006,true);
    r.tick(1007,false);
    CHECK(near(panel().ammo,before.ammo));
    r.until(1190,false);
    CHECK(r.open() && panel().ammo==1);
    r.f.player.reloading=true;
    r.tick(1191,false);
    r.tick(1207,false);
    CHECK(panel().ammo>0 && panel().ammo<1);
    r.until(1450,false);
    CHECK(r.idle() && panel().ammo==1);
    ib::Plane p{{4,2,3},{.2f,.6f,.8f},{.4f,.4f,-.4f}};
    for(bool line:{true,false}) {
        auto a=Reveal::unfold(p,.41f,10,-26,line);
        CHECK((p.at(10,-26)-a.at(10,-26)).len2()<1e-8f);
    }
    std::puts("PASS: panel reveal order, anchor, reversal, reload, fallback and switch");
}

void hold() {
    Run r;
    r.tick(0, true);
    r.until(399, true);
    CHECK(r.idle());
    r.until(401, true);
    r.tick(401, true); // A second model pass in the same frame.
    r.until(500, true);
    CHECK(!r.f.checking && r.sample > 1 && r.f.scale > 0 && r.f.scale < 1);
    r.until(850, true);
    CHECK(!r.f.checking && near(r.f.scale, 0));
    r.until(950, true);
    CHECK(r.f.checking && r.f.scale > 0 && r.f.scale < .7f);
    r.until(1250, true);
    CHECK(r.open());
    r.tick(1251, false);
    r.until(1500, false);
    CHECK(!r.f.checking && r.sample > 22);
    r.until(1950, false);
    CHECK(r.idle());
}

void shortHold() {
    Run r;
    r.tick(0, true);
    r.until(350, true);
    r.tick(351, false);
    r.tick(400, true);
    r.until(780, true);
    CHECK(r.idle());
    r.until(1020, true);
    float before = r.sample;
    CHECK(before > 4 && !r.f.checking);
    r.tick(1021, false);
    CHECK(std::abs(r.sample - before) < .2f);
    r.until(1100, false);
    CHECK(r.sample > 0 && r.sample < before);
    r.until(1450, false);
    CHECK(r.idle());
}

void holdAgain() {
    Run r;
    r.tick(0, true);
    r.until(1250, true);
    CHECK(r.open());
    r.tick(1251, false);
    r.until(1289, false);
    r.tick(1290, true);
    // The second press also requires a 400 ms hold. By the time it activates,
    // the arm is close to the end of the lowering sequence.
    r.until(1689, true);
    CHECK(r.sample > 34 && r.sample < 36);
    float before = r.sample, scale = r.f.scale;
    r.tick(1691, true);
    CHECK(std::abs(r.sample - before) < .1f && std::abs(r.f.scale - scale) < .04f);
    r.until(1750, true);
    CHECK(r.sample < before && r.sample > 22 && r.f.scale < scale);
    r.until(2250, true);
    CHECK(r.open());
    r.tick(2251, false);
    r.until(3000, false);
    CHECK(r.idle());
}

void toggleAndReverse() {
    Run r(true);
    r.tick(0, true);
    r.until(1350, true);
    CHECK(r.open());
    r.until(1400, false);
    CHECK(r.open()); // Releasing a toggle key must leave the display open.
    r.reverse();
    r.until(1480, false);
    CHECK(r.sample > 22 && r.f.scale < .7f);
    r.reverse();
    r.until(2400, false);
    CHECK(r.open());
    r.reverse();
    r.until(3000, true);
    CHECK(r.idle());

    // Cancel before the hologram opens, just as it lights, and as it expands.
    for (int when : {100, 320, 510, 630, 710, 749, 751}) {
        Run interrupted(true);
        interrupted.tick(0, true);
        interrupted.until(when, false);
        interrupted.reverse();
        interrupted.until(when + 40, false);
        interrupted.reverse();
        interrupted.until(when + 1200, false);
        CHECK(interrupted.open());
    }
}

void hazards() {
    using ib::Hazard;
    Run late;
    late.f.player.onFire=late.f.player.biled=true;
    late.f.player.bileAge=2;
    late.tick(0,false);
    CHECK(late.f.hazards[0]==Hazard::Bile);
    for(bool fireFirst:{false,true}) {
        Run r;
        auto& f=r.f;
        auto& p=f.player;
        auto earlier=fireFirst?Hazard::Fire:Hazard::Bile;
        auto later=fireFirst?Hazard::Bile:Hazard::Fire;
        r.tick(0,false);
        CHECK(f.hazards[0]==Hazard::None);
        p.onFire=fireFirst; p.biled=!fireFirst;
        r.tick(10,false);
        CHECK(f.hazards[0]==earlier && f.hazards[1]==Hazard::None);
        p.onFire=p.biled=true;
        r.tick(20,false);
        float bright=f.flash;
        r.until(300,true);
        CHECK(f.flash<bright && f.flash>.25f);
        CHECK(f.hazards[0]==earlier && f.hazards[1]==later);
        p.onFire=!fireFirst; p.biled=fireFirst;
        r.tick(310,true);
        CHECK(f.hazards[0]==later && f.hazards[1]==Hazard::None);
        p.onFire=p.biled=true;
        r.tick(320,true);
        CHECK(f.hazards[0]==later && f.hazards[1]==earlier);
        p.onFire=p.biled=false;
        r.tick(340,true);
        CHECK(f.hazards[0]==Hazard::None && f.hazards[1]==Hazard::None);
    }
}

void resetsAndHealth() {
    Run r(true);
    r.tick(0, true);
    CHECK(near(r.f.health, 90) && near(r.f.temporary, 10));
    r.f.player.health = 40;
    r.f.player.temporary = 50;
    r.tick(100, false);
    CHECK(near(r.f.health, 40 + 50 * std::exp(-1.f)));
    CHECK(near(r.f.temporary, 50 - 40 * std::exp(-1.f)));
    r.until(850, false);
    CHECK(r.open());
    r.f.settings.key = 'V';
    r.tick(860, false);
    CHECK(r.idle());
    r.tick(870, true);
    r.until(1700, false);
    CHECK(r.open());
    r.f.player.health = 99;
    r.f.player.temporary = 0;
    r.f.player.clip = 2;
    r.tick(2050, false); // No samples for more than 300 ms.
    CHECK(r.idle());
    CHECK(near(r.f.health, 99) && near(r.f.temporary, 0));
    r.f.settings.toggle = false;
    r.tick(2060, true);
    r.until(2400, true);
    CHECK(r.idle());
    r.f.settings.inspection = false;
    r.until(3600, true);
    CHECK(r.idle());
}

void visualClockIsolation() {
    Run r(true);
    r.tick(0,false);
    r.until(4010,false);
    CHECK(near(r.f.fx.decoration,.58f));
    r.f.settings.key='V';
    r.tick(4020,false);
    r.f.settings.toggle=false;
    r.tick(4030,false);
    CHECK(near(r.f.fx.decoration,.58f) && near(float(r.f.fx.time),4.03f));
    r.until(6020,false);
    CHECK(r.f.fx.glitch==1); // Changing keys never restarts an idle cycle.
    r.f.qualityFallback=true;
    r.tick(6030,false);
    CHECK(r.f.settings.quality && !r.f.qualityActive() && !r.f.fx.glitch);
    CHECK(r.f.fx.decoration==1 && r.f.fx.wave<0);
    r.until(7040,false);
    r.f.qualityFallback=false;
    r.tick(7050,false);
    CHECK(r.f.qualityActive() && near(float(r.f.fx.time),6.03f));

    Run manual(true),automatic(true);
    manual.f.settings.quality=false;
    automatic.f.qualityFallback=true;
    for(int i=0;i<=7000;i+=10) {
        manual.tick(i,i==0 || i==3000);
        automatic.tick(i,i==0 || i==3000);
        const auto& a=manual.f;
        const auto& b=automatic.f;
        CHECK(manual.sample==automatic.sample && a.scale==b.scale && a.checking==b.checking);
        CHECK(a.fx.time==b.fx.time && a.fx.wave==b.fx.wave && a.fx.focus==b.fx.focus);
        CHECK(a.fx.decoration==b.fx.decoration && a.fx.glitch==b.fx.glitch);
    }
    std::puts("PASS: independent inspection/FX clocks, automatic fallback and quality recovery");
}
} // namespace

int main(int argc,char** argv) {
    if(argc==2 && !std::strcmp(argv[1],"-bench")) { benchmark(); return 0; }
    inspectionMotion();
    {
        Run r;
        r.tick(0,false);
        CHECK(r.f.fx.wave<0 && r.f.fx.focus==0);
        r.until(3400,false);
        CHECK(near(r.f.fx.wave,.125f) && near(float(r.f.fx.time),3.4f));
        r.f.settings.particleSpeed=0;
        r.until(4600,true);
        CHECK(r.open() && r.f.fx.wave>.1f && r.f.fx.wave<.2f && near(float(r.f.fx.time),3.4f));
        r.f.settings.particleSpeed=2;
        r.until(4900,true);
        CHECK(near(r.f.fx.focus,1) && near(float(r.f.fx.time),4.f));
        r.until(6900,true);
        CHECK(r.f.fx.wave<0 && near(r.f.fx.focus,1));
        r.until(10900,true);
        CHECK(r.f.fx.wave>.08f && r.f.fx.wave<.15f && near(r.f.fx.focus,1));
        r.f.settings.scanWave=false;
        r.tick(10910,true);
        CHECK(r.f.fx.wave<0);
        r.tick(11500,false);
        CHECK(r.idle() && r.f.fx.focus==0 && r.f.fx.time==0);
    }
    for(bool toggle:{false,true}) {
        Run r(toggle);
        r.tick(0,true); r.until(1300,true);
        CHECK(r.open());
        r.f.player.reloading=true;
        r.tick(1301,true);
        CHECK(r.open());
        r.until(1410,true);
        CHECK(!r.open() && !r.idle());
        r.f.player.reloading=false;
        r.until(2300,true);
        CHECK(r.idle());
        r.tick(2301,false); r.until(3650,true);
        CHECK(r.open());
        r.motion.update(r.f,3.651,true,true);
        r.until(4500,true);
        CHECK(r.idle());
    }
    {
        Run a;
        a.tick(0,true); a.until(390,true);
        CHECK(!a.motion.inspecting());
        a.f.player.incapacitated=true; a.f.player.health=300;
        a.tick(410,true);
        CHECK(a.motion.inspecting() && near(a.f.health,300));
        a.f.player.incapacitated=false; a.f.player.health=1;
        a.tick(420,false);
        CHECK(near(a.f.health,1));
        a.until(1020,false);
        CHECK(!a.motion.inspecting());
    }
    particleField();
    digitalGlitch();
    feedback();
    panelReveal();
    hold();
    shortHold();
    holdAgain();
    hazards();
    resetsAndHealth();
    visualClockIsolation();
    toggleAndReverse();
    std::puts("PASS: hold/toggle, reversals, health, hazard order and flashing and timing resets");
}
