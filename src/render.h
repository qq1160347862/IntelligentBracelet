#pragma once
#include "frame.h"
struct IDirect3DDevice9;

namespace ib {
bool QualityFallbackActive();
bool Render(IDirect3DDevice9* device,const Frame& frame,bool useDepth);
bool ResetGraphics();
const char* RenderMode();
}
