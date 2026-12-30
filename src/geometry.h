#pragma once
#include "frame.h"
#include <d3d9.h>

namespace ib {
struct Plane {
    Vec o,x,y;
    Vec at(float a,float b) const {return o+x*a+y*b;}
    void lift(Vec eye) {
        // Keep the inspection plane clear of bulky sleeves while retaining
        // projected size, perspective and depth testing.
        constexpr float k=.84f;
        o=mix(eye,o,k); x=x*k; y=y*k;
    }
    void turn(float deg) {
        const float c=std::cos(deg*rad),s=std::sin(deg*rad);
        Vec xx=x*c+y*s;
        y=y*c-x*s; x=xx;
    }
    void scale(float k) { x=x*k; y=y*k; }
    Vec facing(Vec eye) const {
        Vec n=x.cross(y).unit();
        return n.dot(eye-o)<0?n*(-1.f):n;
    }
    void rotate(Offset r) {
        turn(r.x);
        auto z=x.cross(y).unit();
        x=x*std::cos(r.y*rad)+z*std::sin(r.y*rad);
        y=y*std::cos(r.z*rad)+x.cross(y).unit()*std::sin(r.z*rad);
    }
    // X/Y offsets follow the unrotated layer axes. Positive Z is toward
    // the viewer, independent of the handedness of a model's wrist rig.
    void adjust(const Layer& layer,Vec eye,float unit) {
        o=o+(x*layer.pos.x+y*layer.pos.y+facing(eye)*layer.pos.z)*unit;
        rotate(layer.rot);
        scale(layer.scale*unit);
    }
};
// One pivot for all layers, including their relative offsets. The original
// model/wrist space stays intact, so this never changes the hand animation.
struct DialTransform {
    Vec origin,shift,x,y,z;
    const View& view;
    bool active;
    DialTransform(const View& v,Vec anchor,const Layer& layer) :
        origin(anchor),view(v),active(layer.scale!=1 || layer.pos.x || layer.pos.y ||
            layer.pos.z || layer.rot.x || layer.rot.y || layer.rot.z) {
        if(!active) return;
        Plane basis{anchor,v.right,v.up*(-1)};
        shift=basis.at(layer.pos.x,layer.pos.y)-v.forward*layer.pos.z;
        const float sign=basis.x.cross(basis.y).dot(v.forward)<0?-1.f:1.f;
        basis.rotate(layer.rot);
        x=basis.x*layer.scale;
        y=basis.y*layer.scale;
        z=basis.x.cross(basis.y)*(sign*layer.scale);
    }
    Vec rotate(Vec a) const {
        return x*a.dot(view.right)-y*a.dot(view.up)+z*a.dot(view.forward);
    }
    void apply(Plane& p) const {
        if(active) p={shift+rotate(p.o-origin),rotate(p.x),rotate(p.y)};
    }
};
struct Vertex {
    Vec p;
    DWORD c;
    float u,v;
    float shape=0,a=0,b=0,h=0;
};

} // namespace ib
