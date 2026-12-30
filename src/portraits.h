#pragma once
#include "player.h"

namespace ib::portraits {
// VBaseFileSystem012 prefix. Only sequential reads are needed for mounted files.
struct Files {
    virtual int read(void*,int,void*)=0;
    virtual int write(const void*,int,void*) {return 0;}
    virtual void* open(const char* path,const char* mode,const char* group)=0;
    virtual void close(void*)=0;
    virtual void seek(void*,int offset,int origin)=0;
    virtual unsigned tell(void*)=0;
};

// Game side. Resolve reads mounted GAME assets on a cache miss or retry.
unsigned Resolve(Files& files,int character,const char* externalPath);
void Observe(int index,const void* renderable,const void* model,void* modelInfo);
// During a hidden panel transition, prefetch at most one new material per call.
// Visible rows are always resolved immediately, even on the first frame.
void Update(Roster& roster,float scroll,double now,void* entityList,void* modelInfo,void* files,
            bool warming=false);
void Clear();

// Renderer side. A missed or expired key always maps to the anonymous icon.
bool Copy(unsigned key,void* bgra);
}
