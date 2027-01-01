#pragma once
#include "tip_types.h"

namespace ib {

enum class Throwable { None, Pipe, Molotov, Bile };
enum class Upgrade { None, Fire, Explosive };
enum class Medical { None, Kit, Defib, Fire, Explosive };
enum class Medicine { None, Pills, Adrenaline };

// Value-only data crosses the game/render boundary. Never retain an entity,
// Steam identifier or pointer to the engine's player_info_t.
struct Teammate {
    int index = 0, character = -1; // m_survivorCharacter, 0..7 or unknown.
    int health = 0, maxHealth = 100, temporary = 0;
    bool incapacitated = false, dead = false;
    Throwable kind = Throwable::None;
    Medical medical = Medical::None;
    Medicine medicine = Medicine::None;
    char name[64]{}; // UTF-8
    int userId=0, modelIndex=-1; // Session identity and fallback for dormant entities.
    unsigned portrait=0; // Opaque texture key, never an engine or D3D pointer.
};

struct Roster {
    static constexpr int capacity = 63;
    int count = 0;
    Teammate rows[capacity];
};

struct Player {
    int health = 0;
    int maxHealth = 100;
    int temporary = 0;
    int clip = -1;       // Negative for items without a magazine.
    int capacity = 0;
    int reserve = -1;    // Negative if unavailable or unlimited.
    int throwable = 0;   // A single slot for a pipe bomb, Molotov or bile jar.
    bool infinite = false;
    bool dual = false;
    bool incapacitated = false;
    unsigned weapon = 0;
    Throwable kind = Throwable::None;
    Upgrade upgrade = Upgrade::None;
    bool reloading = false;
    int sequence = -1;
    bool onFire = false;
    bool biled = false;
    float bileAge = -1;  // Seconds since the IT timer started, or -1 if unavailable.
    Medical medical = Medical::None;  // Carried packs are independent of loaded upgraded ammo.
    Medicine medicine = Medicine::None;
    float speed = 0;  // Horizontal units per second, independent of jumping and falling.
    bool crouched = false, walking = false, airborne = false;
    bool tongue = false;
    TipBatch alerts;
    bool lowMagazine() const { return clip>=0 && clip<=capacity/4; }
};

// Call on the game thread. Only a living local survivor yields a valid snapshot.
bool ReadPlayer(void* entityList, void* engineClient, void* cvarSystem,
                int localIndex, Player& out) noexcept;
void ReadViewSway(void* cvarSystem, float& seconds, float& scale) noexcept;
void RefreshGameLanguage(void* cvarSystem) noexcept;
// Request only for the team page. now is a monotonic clock in seconds.
void ReadRoster(void* entityList, void* engineClient, void* cvarSystem,
                int localIndex, double now, Roster& out) noexcept;
int ReadZombieClass(void* entityList, int index) noexcept;
Medical ReadDeployedPack(void* entityList, void* modelInfo, int index) noexcept;
void ResetPlayerCache() noexcept;

} // namespace ib
