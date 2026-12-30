#pragma once
// IntelligentBracelet 1.1.1, optional D3D9 producer API. Resolve by name on the loaded DLL.
// See OUTPUTS.md for the render-thread lifetime, ownership and coordinate conventions.
#include <stdint.h>
#include <d3d9.h>

#ifdef __cplusplus
extern "C" {
#endif

enum IB_OutputChannel { IB_MOTION = 1, IB_REACTIVE = 2, IB_UI = 4 };
enum IB_OutputFlags { IB_RESET_HISTORY = 1 };
enum IB_OutputResult {
    IB_OK = 0, IB_PENDING = 1, IB_SKIPPED = 2, IB_CANCELLED = 3,
    IB_INVALID_ARGUMENT = -1, IB_BUSY = -2, IB_UNAVAILABLE = -3,
    IB_BAD_TARGET = -4, IB_GPU_ERROR = -5
};

#pragma pack(push, 8)
typedef struct IB_OutputRequestV1 {
    uint32_t size;               // sizeof(IB_OutputRequestV1)
    uint32_t flags;              // 0 or IB_RESET_HISTORY
    uint64_t frameId;            // nonzero, increment for every presented frame
    IDirect3DDevice9* device;
    IDirect3DSurface9* motion;   // optional G16R16F, RG = previous UV - current UV
    IDirect3DSurface9* reactive; // optional A8R8G8B8, R = reactivity
    IDirect3DSurface9* ui;       // optional A8R8G8B8, R = UI coverage
} IB_OutputRequestV1;

typedef struct IB_OutputStatusV1 {
    uint32_t size;               // set to sizeof(IB_OutputStatusV1) before calling
    int32_t result;
    uint64_t frameId;
    uint32_t written;            // IB_OutputChannel bits, valid only for IB_OK
    uint32_t historyValid;       // 1 if the motion pass used a preceding frame
} IB_OutputStatusV1;
#pragma pack(pop)

typedef int32_t (__cdecl *IB_RequestOutputsV1Fn)(const IB_OutputRequestV1*);
typedef int32_t (__cdecl *IB_GetOutputStatusV1Fn)(IB_OutputStatusV1*);
typedef int32_t (__cdecl *IB_CancelOutputsV1Fn)(uint64_t frameId);

#ifdef __cplusplus
}
#endif
