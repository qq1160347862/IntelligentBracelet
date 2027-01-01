#include "../src/tips.h"
#include "../src/motion.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace ib;
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"tips.cpp:%d: %s\n",__LINE__,#x); std::exit(1); } } while(false)

struct Test {
    Frame f{};
    Tips tips;
    int tick=0;
    void step(int n=1) {
        while(n-->0) {
            tips.update(f,++tick/60.,1.f/60);
            f.player.alerts.count=0;
        }
    }
    void event(Tip type) {f.player.alerts.add(type);}
    const TipLayer::Card& card(int i=0) const {
        CHECK(i<f.tips.count);
        return f.tips.cards[i];
    }
};

void rescue() {
    Test t;
    auto& p=t.f.player;
    p.incapacitated=true;
    p.health=100;
    t.step(30);
    CHECK(!t.f.tips.count);
    --p.health;
    t.step(360);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Rescue && t.card().opacity==1);
    p.biled=true;
    t.step(30);
    CHECK(t.card(1).type==Tip::Bile && t.card(1).row==-1);
    p.incapacitated=false;
    t.step(10);
    CHECK(t.card().slide>0 && t.card().tear && t.card(1).row>-1 && t.card(1).row<0);
    const auto slot=t.card(1).slot;
    t.step(14);
    CHECK(t.f.tips.count==1 && t.card().row==0 && t.card().slot==slot);
    t.step(300);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Bile && t.card().slot==slot);
    p.biled=false;
    t.step(90);
    CHECK(t.card().opacity==1);
    p.alerts.bileActive=true;
    t.event(Tip::Bile);
    t.step(90);
    CHECK(t.f.tips.count==1 && t.card().slot==slot && !t.card().tear);
    p.alerts.bileActive=false;
    t.step(119);
    CHECK(t.card().opacity<1 && t.card().slide>0);
    t.step(3);
    CHECK(!t.f.tips.count);
}

void acid() {
    Test t;
    auto& p=t.f.player;
    p.alerts.acidUntil=2.;
    t.event(Tip::Acid);
    t.step(30);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Acid);
    const auto slot=t.card().slot;
    for(int i=0;i<20;++i) {
        p.alerts.acidUntil=t.tick/60.+2.;
        t.step(15);
        CHECK(t.f.tips.count==1 && t.card().slot==slot && t.card().opacity==1);
    }
    p.onFire=true;
    t.step(30);
    CHECK(t.f.tips.count==2 && t.card(1).type==Tip::Fire);
    t.step(70); // 115 frames after the last damage tick.
    CHECK(t.card().type==Tip::Acid && t.card().opacity<1 && t.card().slide>0);
    t.step(6);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Fire);
    t.event(Tip::Acid); // Late dispatch must not revive an expired alert.
    t.step(30);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Fire);
    p.alerts.acidUntil=t.tick/60.+2.; // Recover even if the event queue overflowed.
    t.step(30);
    CHECK(t.f.tips.count==2 && t.card(1).type==Tip::Acid);
    p.alerts.acidUntil=0;
    t.step();
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Fire);
}

void bileGap() {
    Motion motion;
    Frame frame{};
    auto& p=frame.player;
    p.biled=true;
    p.alerts.bileUntil=0;
    auto draw=[&](double now){motion.update(frame,now,false);};
    draw(100.);
    draw(100.2);
    CHECK(frame.tips.count==1);
    p.biled=false;
    p.alerts.bileUntil=102.25;
    draw(100.25);
    draw(101.25); // restarts the pose after the hand was hidden
    draw(101.5);
    CHECK(frame.tips.count==1 && frame.tips.cards[0].type==Tip::Bile);
    CHECK(frame.tips.cards[0].opacity==1);
    draw(101.75);
    draw(102.);
    draw(102.2);
    CHECK(frame.tips.count==1 && frame.tips.cards[0].slide>0);
    draw(102.25);
    CHECK(!frame.tips.count);
    p.alerts.add(Tip::Bile); // a delayed start must not restart an expired tail
    draw(103.);
    draw(103.2);
    CHECK(!frame.tips.count);
}

void poseAndSession() {
    Motion motion;
    Frame f{};
    auto& events=f.player.alerts;
    auto sample=[&](double now) {
        motion.update(f,now,false);
        events.count=0; // Dispatch is destructive. The HUD gets no second copy.
    };
    events.add(Tip::KillTank);
    events.add(Tip::Kit);
    sample(10.);
    sample(10.31); // The kill is live and the heal was still pending.
    CHECK(f.tips.count==1 && f.tips.cards[0].type==Tip::KillTank);
    const auto slot=f.tips.cards[0].slot;
    f.settings.key='V';
    sample(10.4);
    f.settings.toggle=!f.settings.toggle;
    sample(10.54);
    CHECK(f.tips.count==2 && f.tips.cards[0].slot==slot);
    CHECK(f.tips.cards[0].opacity==1 && f.tips.cards[1].type==Tip::Kit);
    motion.resetPose();
    sample(10.65);
    CHECK(f.tips.count==2);
    sample(13.1);
    CHECK(f.tips.count==2 && f.tips.cards[0].slide>0);
    sample(13.25);
    CHECK(f.tips.count==1 && f.tips.cards[0].type==Tip::Kit);
    motion.clear();
    sample(13.26);
    CHECK(!f.tips.count);
    f.player.onFire=true;
    sample(15.);
    f.player.onFire=false;
    sample(15.2);
    sample(16.1);
    CHECK(f.tips.count==1 && f.tips.cards[0].type==Tip::Fire);
    sample(17.1);
    CHECK(f.tips.count==1 && f.tips.cards[0].slide>0);
    sample(17.25);
    CHECK(!f.tips.count);
    events.add(Tip::KillWitch);
    sample(18.);
    sample(18.2);
    CHECK(f.tips.count==1);
    sample(1.); // A different time origin is a new session.
    sample(1.25);
    CHECK(!f.tips.count);
}

void visibilityAndFallback() {
    Test hidden;
    hidden.f.settings.details.scale=0;
    hidden.event(Tip::KillHunter);
    hidden.step(60);
    CHECK(!hidden.f.tips.count);
    hidden.f.settings.details.scale=1;
    hidden.step();
    CHECK(hidden.f.tips.count==1 && hidden.card().opacity==1);
    hidden.f.settings.details.scale=0;
    hidden.step(180);
    hidden.f.settings.details.scale=1;
    hidden.step();
    CHECK(!hidden.f.tips.count);

    Test manual,automatic,quality;
    manual.f.settings.quality=false;
    automatic.f.qualityFallback=true;
    for(auto t:{&manual,&automatic,&quality}) {
        t->f.checking=true;
        t->f.revealPhase=.4f;
        t->event(Tip::Pills);
    }
    for(int i=0;i<30;++i) {
        manual.step(); automatic.step(); quality.step();
        CHECK(manual.f.tips.line==automatic.f.tips.line);
        CHECK(manual.f.tips.count==automatic.f.tips.count);
        CHECK(!quality.f.tips.count && !quality.f.tips.line);
    }
    CHECK(automatic.f.settings.quality && automatic.card().type==Tip::Pills);
    CHECK(automatic.card().opacity==manual.card().opacity);
}

void fire() {
    Test t;
    auto& p=t.f.player;
    p.onFire=true;
    t.step(600);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Fire && !t.card().tear);
    p.onFire=false;
    t.step(80);
    p.onFire=true;
    t.step();
    CHECK(t.f.tips.count==1 && !t.card().tear);
    p.onFire=false;
    t.step(114);
    CHECK(t.card().slide>0 && t.card().opacity<1);
    t.step(8);
    CHECK(!t.f.tips.count);
}

void inspect() {
    Test t;
    t.f.checking=true;
    t.f.player.onFire=true;
    t.f.player.tongue=true;
    t.event(Tip::Tongue);
    t.step();
    t.f.player.alerts.witchActive=true;
    t.event(Tip::Witch);
    t.step(5);
    CHECK(t.f.tips.line>0 && t.f.tips.line<1 && !t.f.tips.count);
    t.step(10);
    CHECK(t.f.tips.line==1 && t.card().tear && !t.card().slide);
    t.step(44);
    CHECK(t.card().type==Tip::Tongue && t.card().row==0);
    CHECK(t.card(1).type==Tip::Fire && t.card(1).row==-1);
    CHECK(t.card(2).type==Tip::Witch && t.card(2).row==1);
    t.f.player.onFire=false;
    t.step(202);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Witch && t.card().row==0);
    t.step(900);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Witch && t.card().opacity==1);
    t.f.player.alerts.witchActive=false;
    t.step(19);
    CHECK(!t.f.tips.count && t.f.tips.line>0 && t.f.tips.line<1);
    t.step(15);
    CHECK(!t.f.tips.line && !t.f.tips.count);
}

void successes() {
    Test t;
    t.f.player.alerts.serial=42; // Already observed before enabling.
    t.step();
    for(auto kind:{Tip::Defib,Tip::Explosive,Tip::Pills,Tip::Incendiary,Tip::Kit,Tip::Adrenaline})
        t.event(kind);
    t.step(45);
    CHECK(t.f.tips.count==5 && t.card().type==Tip::Defib && t.card(1).type==Tip::Explosive && t.card(2).type==Tip::Pills);
    CHECK(t.card(3).type==Tip::Incendiary && t.card(4).type==Tip::Kit && t.card(4).row==-4);
    t.f.checking=true;
    t.step(5);
    CHECK(t.f.tips.line>0 && !t.f.tips.count);
    t.step(30);
    CHECK(t.card(1).row==-1 && t.card(2).row==1 && t.card(3).row==-2 && t.card(4).row==2);
    t.f.checking=false;
    t.step(20);
    CHECK(t.card(2).row==-2 && !t.f.tips.line);
    t.step(170);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Adrenaline);
    t.step(275);
    CHECK(!t.f.tips.count);
}

void stack() {
    Test t;
    t.f.checking=true;
    auto& p=t.f.player;
    p.onFire=p.biled=p.incapacitated=p.alerts.witchActive=true;
    p.health=30;
    t.event(Tip::Fire);
    t.event(Tip::Witch);
    t.event(Tip::Bile);
    t.event(Tip::Rescue);
    t.event(Tip::KillWitch);
    t.event(Tip::KillCharger);
    t.step(95);
    CHECK(t.f.tips.count==5 && t.card().row==0 && t.card(1).row==-1 && t.card(2).row==1);
    CHECK(t.card(3).row==-2 && t.card(4).row==2);
    p.alerts.witchActive=false;
    t.step(48);
    CHECK(t.f.tips.count==5 && t.card(1).row==1 && t.card(2).row==-1);
    CHECK(t.card(3).row==2 && t.card(4).row==-2 && t.card(4).type==Tip::KillCharger);
    p.onFire=false;
    t.step(140);
    CHECK(t.card().type==Tip::Bile && t.card().row==0);
    CHECK(t.card(1).type==Tip::Rescue && t.card(1).row==-1);
    CHECK(t.card(2).type==Tip::KillCharger && t.card(2).row==-2);
}

void backlog() {
    Test t;
    for(int i=0;i<6;++i) t.event(Tip::KillHunter);
    t.f.player.alerts.witchActive=true;
    t.f.player.biled=true;
    t.step(45);
    t.f.player.alerts.witchActive=false;
    t.f.player.biled=false;
    bool seen[TipLayer::limit]{};
    for(int i=0;i<240;++i) {
        t.step();
        CHECK(t.f.tips.count<=5);
        for(auto& v:seen) v=false;
        for(int j=0;j<t.f.tips.count;++j) {
            const auto& card=t.card(j);
            CHECK(card.type==Tip::KillHunter);
            CHECK(card.slot<TipLayer::limit && !seen[card.slot]);
            seen[card.slot]=true;
        }
    }
}

void updateNotices() {
    CHECK(Settings{}.updateTipSeconds==30);
    for(Tip tip:{Tip::UpdateFound,Tip::Restart,Tip::UpdateError}) {
      for(int seconds:{5,30,120}) {
        Test t;
        t.f.settings.infoTips=false;
        t.f.settings.updateTipSeconds=seconds;
        t.f.updateNotice=tip;
        t.step();
        t.f.updateNotice=Tip::Count;
        t.step(seconds*60-16);
        CHECK(t.f.tips.count==1 && t.card().type==tip && t.card().opacity==1);
        t.step(10);
        CHECK(t.card().opacity>0 && t.card().opacity<1);
        t.step(7);
        CHECK(t.f.tips.count==0);
      }
    }
    Test t;
    t.f.updateNotice=Tip::UpdateFound;
    t.step();
    t.f.updateNotice=Tip::Count;
    t.step(240);
    t.f.updateNotice=Tip::Restart;
    t.step();
    t.f.updateNotice=Tip::Count;
    t.event(Tip::KillTank);
    t.step(30);
    CHECK(t.f.tips.count==2 && t.card().type==Tip::Restart && t.card(1).type==Tip::KillTank);
    t.f.settings.updateTipSeconds=5;
    t.step(220);
    CHECK(t.f.tips.count==1 && t.card().type==Tip::Restart);
    t.step(51);
    CHECK(!t.f.tips.count);
    // A later notice replaces even an update that is still waiting to enter.
    Test q;
    q.event(Tip::Kit);
    q.f.updateNotice=Tip::UpdateFound;
    q.step();
    q.f.updateNotice=Tip::UpdateError;
    q.step();
    q.f.updateNotice=Tip::Count;
    q.step(40);
    CHECK(q.f.tips.count==2 && q.card(1).type==Tip::UpdateError);
}

void quiet() {
    Test t;
    t.step(1799);
    CHECK(!t.f.tips.count);
    while(!t.f.tips.count && t.tick<3310) t.step();
    CHECK(t.card().type>=Tip::StayClose && t.card().type<=Tip::Alarm);
    t.f.settings.infoTips=false;
    t.step(3600);
    CHECK(!t.f.tips.count);
    t.f.player.alerts.witchActive=true;
    t.event(Tip::Witch);
    t.step(32);
    CHECK(t.card().type==Tip::Witch);
    t.f.settings.tips=false;
    t.step();
    CHECK(!t.f.tips.count && !t.f.tips.line);
    t.f.settings.tips=true;
    t.f.player.alerts.witchActive=false;
    t.step(30);
    CHECK(!t.f.tips.count);
}
}
int main() {
    rescue();
    acid();
    bileGap();
    poseAndSession();
    visibilityAndFallback();
    fire();
    inspect();
    successes();
    stack();
    backlog();
    quiet();
    updateNotices();
    std::puts("PASS: tip order, timings, pose/session lifetime, fallback, hidden layers, hints and reflow");
}
