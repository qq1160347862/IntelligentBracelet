#pragma once

namespace ib {
enum class Tip : unsigned char {
    Rescue, Tongue, Bile, Fire, Witch, Acid,
    Adrenaline, Pills, Kit, Explosive, Incendiary, Defib,
    KillSmoker, KillBoomer, KillHunter, KillSpitter, KillJockey, KillCharger, KillTank, KillWitch,
    StayClose, Light, Shove, Crouch, BileJar, Alarm,
    UpdateFound, Restart, UpdateError, Count
};

// Events consumed since the last visible hand sample, in dispatch order.
struct TipBatch {
    static constexpr unsigned capacity=16;
    Tip items[capacity]{};
    unsigned count=0, serial=0;
    // Persistent event state also survives gaps in visible hand samples.
    bool witchActive=false, bileActive=false;
    // Absolute steady-clock deadline. A negative value denotes a standalone
    // snapshot (e.g. offline preview) without the event listener.
    double bileUntil=-1;
    double acidUntil=0; // Two seconds from the latest local spit damage tick.
    void add(Tip type) {
        if(count<capacity) {
            items[count++]=type;
            ++serial;
        }
    }
};

// A render snapshot contains only visible cards. Keep each identity stable
// while neighbouring rows leave, even across a switch of camera pose.
struct TipLayer {
    static constexpr int limit=5;
    struct Card {
        Tip type{};
        unsigned slot=0, tear=0;
        float row=0, opacity=0, slide=0;
    } cards[limit];
    int count=0;
    float line=0;
};
}
