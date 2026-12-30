// Bake the RML layout on the build machine for the independent fixed-function
// path. This also rejects broken templates before publishing a new DLL.
#include "layout.h"
#include <cstdio>
#include <fstream>
#include <iomanip>
using namespace ib;

int main() {
    std::ofstream out("build/layout.inc");
    out<<"static constexpr Layout baked[] = {\n"<<std::fixed<<std::setprecision(4);
    for(unsigned key=0;key<layoutCount;key++) {
        auto p=RmlLayout(key);
        if(!p) {std::fprintf(stderr,"RML document failed for layout %u\n",key);ResetLayout();return 1;}
        const Box& bar=(*p)[Part::Divider];
        const Box& warning=(*p)[Part::Warning];
        if((key%3==2 && warning.x<bar.right()+6) || bar.bottom()!=80 ||
           bar.y!=(key%3==2?-121:-20) || (*p)[Part::Reload].y!=(key>=3?(key%3?81:85):59) ||
           (*p)[Part::Upgrade].right()>=(*p)[Part::Magazine].x ||
           (*p)[Part::FirstHazard].right()>=(*p)[Part::SecondHazard].x ||
           (*p)[Part::Medicine].right()>bar.x ||
           (*p)[Part::Ornament].w+196>=(*p)[Part::Temporary].w ||
           (*p)[Part::Temporary].w+560>=(*p)[Part::Permanent].w ||
           (*p)[Part::Permanent].w!=-2*((*p)[Part::Arrow].y+22) ||
           (key%3 && (*p)[Part::Compass].w<1.5f*(*p)[Part::Permanent].w)) {
            std::fprintf(stderr,"RML placement check failed, layout %u, separator %.1f %.1f %.1f %.1f\n",
                         key,bar.x,bar.y,bar.w,bar.h);
            ResetLayout();return 1;
        }
        out<<"{{\n";
        for(auto b:p->boxes) out<<"{"<<b.x<<"f,"<<b.y<<"f,"<<b.w<<"f,"<<b.h<<"f},\n";
        out<<"}},\n";
    }
    out<<"};\nstatic_assert(sizeof(baked)/sizeof(baked[0])==layoutCount);\n";
    out.close();
    ResetLayout();
    return out.good()?0:1;
}
