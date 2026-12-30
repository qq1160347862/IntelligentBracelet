#pragma once

#include <cstddef>
#include <cstdint>

// Read-only x86 layouts used by player.cpp and its in-memory fixtures.
namespace ib::player_abi {

struct RecvTable;
enum PropType : int { Integer = 0, Float = 1, Array = 5, DataTable = 6 };

struct RecvProp {
    const char* name;
    PropType type;
    int flags, stringLength;
    bool insideArray;
    const void* extra;
    const RecvProp* element;
    void* lengthProxy;
    void* proxy;
    void* tableProxy;
    const RecvTable* table;
    int offset, stride, count;
    const char* arrayName;
};

struct RecvTable {
    const RecvProp* props;
    int count;
    void* decoder;
    const char* name;
    bool initialized, listed;
};

struct ClientClass {
    void* create;
    void* createEvent;
    const char* name;
    const RecvTable* table;
    const ClientClass* next;
    int id;
};

// No virtual destructors in the Source interfaces. The handle lookups check the
// serial number too, so a recycled entity index cannot resurrect an old item.
struct Networkable {
    virtual void* GetIClientUnknown() = 0;
    virtual const ClientClass* GetClientClass() = 0;
};

struct EntityList {
    virtual Networkable* GetClientNetworkable(int index) = 0;
    virtual Networkable* GetClientNetworkableFromHandle(std::uint32_t handle) = 0;
    virtual void* GetClientUnknownFromHandle(std::uint32_t handle) = 0;
    virtual void* GetClientEntity(int index) = 0;
    virtual void* GetClientEntityFromHandle(std::uint32_t handle) = 0;
};

struct ConVar {
    void* vptr;
    void* next;
    int registered;
    const char* name;
    const char* help;
    int flags;
    void* iconvar;
    const ConVar* parent;
    const char* defaultValue;
    const char* text;
    int stringLength;
    float value;
};

// L4D2 player_info_t starts with a network XUID and a 32-byte name. Keep
// ample space for the unused remainder written by IVEngineClient.
struct PlayerInfo {
    std::uint64_t xuid;
    char name[32];
    int userId;
    std::uint8_t unused[468];
};
static_assert(offsetof(PlayerInfo, name) == 8 && sizeof(PlayerInfo) == 512);

// Only the indicated slots of VEngineClient013 and VEngineCvar007 are used.
#define IB_PAD4(n) virtual void pad##n##a() {} virtual void pad##n##b() {} \
                   virtual void pad##n##c() {} virtual void pad##n##d() {}
struct EngineClient {
    IB_PAD4(0) IB_PAD4(4)
    virtual bool GetPlayerInfo(int, PlayerInfo*) { return false; }
    virtual int GetPlayerForUserID(int) { return 0; }
    virtual void pad10() {}
    virtual void pad11() {}
    virtual int GetLocalPlayer() { return 0; }
    virtual void pad13() {}
    virtual void pad14() {}
    virtual float GetLastTimeStamp() = 0;
    IB_PAD4(16)
    virtual void pad20() {}
    virtual int GetMaxClients() { return 0; }
};
struct ModelInfoClient {
    virtual ~ModelInfoClient() = default;
    virtual const void* GetModel(int index) const = 0;
    virtual int GetModelIndex(const char* name) const = 0;
    virtual const char* GetModelName(const void* model) const = 0;
};
struct CvarSystem {
    IB_PAD4(0) IB_PAD4(4) IB_PAD4(8)
    virtual const ConVar* FindVar(const char* name) = 0;
};
#undef IB_PAD4

static_assert(sizeof(void*) == 4 && sizeof(RecvProp) == 60);
static_assert(offsetof(RecvProp, table) == 40 && offsetof(RecvProp, offset) == 44);
static_assert(sizeof(RecvTable) == 20 && offsetof(ClientClass, table) == 12);
static_assert(offsetof(ConVar, parent) == 28 && offsetof(ConVar, value) == 44);

} // namespace ib::player_abi
