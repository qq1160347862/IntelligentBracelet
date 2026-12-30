#pragma once
#include "canvas.h"
#include "hologram.h"

namespace ib::ui {
// Common anchors for panel drawing and particle exclusion. Keep the
// item selection shared so both pages respect the same icon settings.
inline Plane ammoPlane(Plane p,const Frame& f) {
    if(!f.checking) {
        // Rotate before the user scale, retaining the legacy ammo-only controls.
        const float size=std::sqrt(p.x.len2());
        p.scale(1.f/size);
        p.rotate(f.settings.ammoRot);
        p.scale(size);
    }
    p.scale((f.checking || f.settings.ammoEye?.014f:.020f)*f.scale);
    return p;
}
inline Plane rosterPlane(Plane p,const Frame& f,float k) {
    p.scale(.014f*f.scale);
    p.o=p.at(-48.2f,-7+25*(1-k))+f.view.forward*(.8f*(1-k));
    return holo::Reveal::unfold(p,k,0,0);
}
inline const Sprite* throwable(Throwable kind,bool show) {
    if(show && kind==Throwable::Pipe) return &tex_pipe;
    if(show && kind==Throwable::Bile) return &tex_bile;
    if(show && kind==Throwable::Molotov) return &tex_molotov;
    return &tex_frag;
}
inline const Sprite* packIcon(Medical kind) {
    if(kind==Medical::Defib) return &tex_defib;
    if(kind==Medical::Fire) return &tex_firepack;
    if(kind==Medical::Explosive) return &tex_explosivepack;
    return &tex_medkit;
}
} // namespace ib::ui
