#pragma once

namespace ib {
// Sources in bracelet.rml are named widgets, never filesystem paths.
enum class Part {
    Ornament, Compass, Temporary, Permanent, Arrow,
    Emblem, Heart, Warning, Shield, HealthTitle, HealthValue, TempTitle, TempValue,
    SmallEmblem, Divider, AmmoTitle, Throwable, Medical, Medicine, Upgrade,
    Magazine, Reserve, FirstHazard, SecondHazard, Reload, Count
};
struct Box {
    float x,y,w,h;
    float right() const {return x+w;}
    float bottom() const {return y+h;}
};
struct Layout {
    Box boxes[int(Part::Count)];
    const Box& operator[](Part part) const {return boxes[int(part)];}
};
constexpr unsigned LayoutKey(bool checking,bool status,bool extra) {
    return (checking?(status?2u:1u):0u)+(extra?3u:0u);
}
constexpr unsigned layoutCount=6;
const Layout* RmlLayout(unsigned key);
void ResetLayout();
}
