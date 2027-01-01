#include "player.h"
#include "player_abi.h"
#include "language.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <excpt.h>

namespace ib {
namespace {
using namespace player_abi;
using Handle = std::uint32_t;

// L4D2's RecvPropArray3 stores the base on the parent and one integer
// property per element ("000", "001", ...), relative to that base.
struct IntArray {
    int offset = -1;
    int count = 0;
};

struct Fields {
    int team = -1, life = -1, observer = -1, health = -1, maximum = -1;
    int buffer = -1, bufferTime = -1, simulationTime = -1;
    int effect = -1, bileEnd = -1, bileDuration = -1;
    int active = -1, clip = -1, ammoType = -1, dual = -1, incapacitated = -1;
    int upgrades = -1, special = -1, reload = -1, viewModel = -1, sequence = -1;
    int velocityX = -1, velocityY = -1, tongueOwner = -1, modelIndex = -1;
    int flags = -1, ducked = -1, walking = -1;
    int character = -1, zombieClass = -1;
    IntArray weapons, ammo;
};

struct Binding {
    const char* name;
    PropType type;
    int Fields::* field;
};

constexpr Binding bindings[] = {
    {"m_iTeamNum", Integer, &Fields::team},
    {"m_lifeState", Integer, &Fields::life},
    {"m_iObserverMode", Integer, &Fields::observer},
    {"m_iHealth", Integer, &Fields::health},
    {"m_survivorCharacter", Integer, &Fields::character},
    {"m_zombieClass", Integer, &Fields::zombieClass},
    {"m_isIncapacitated", Integer, &Fields::incapacitated},
    {"m_iMaxHealth", Integer, &Fields::maximum},
    {"m_healthBuffer", Float, &Fields::buffer},
    {"m_healthBufferTime", Float, &Fields::bufferTime},
    {"m_flSimulationTime", Integer, &Fields::simulationTime}, // Decoded into a float by the client.
    {"m_hEffectEntity", Integer, &Fields::effect},
    {"m_hActiveWeapon", Integer, &Fields::active},
    {"m_iClip1", Integer, &Fields::clip},
    {"m_iPrimaryAmmoType", Integer, &Fields::ammoType},
    {"m_isDualWielding", Integer, &Fields::dual},
    {"m_upgradeBitVec", Integer, &Fields::upgrades},
    {"m_nUpgradedPrimaryAmmoLoaded", Integer, &Fields::special},
    {"m_bInReload", Integer, &Fields::reload},
    {"m_hViewModel[0]", Integer, &Fields::viewModel},
    {"m_nSequence", Integer, &Fields::sequence},
    {"m_vecVelocity[0]", Float, &Fields::velocityX},
    {"m_vecVelocity[1]", Float, &Fields::velocityY},
    {"m_fFlags", Integer, &Fields::flags},
    {"m_bDucked", Integer, &Fields::ducked},
    {"m_bIsWalking", Integer, &Fields::walking},
    {"m_fIsWalking", Integer, &Fields::walking},
    {"m_tongueOwner", Integer, &Fields::tongueOwner},
    {"m_nModelIndex", Integer, &Fields::modelIndex},
};

IntArray ReadArray(const RecvTable* table, int offset, int limit) {
    if (!table || !table->props || table->count <= 0 || table->count > limit) return {};
    for (int i = 0; i < table->count; ++i) {
        const auto& p = table->props[i];
        if (p.type != Integer || p.offset != i * 4) return {};
    }
    return {offset, table->count};
}

void Scan(const RecvTable* table, Fields& fields, int base, int depth, int& budget,
          bool itTimer = false) {
    if (!table || !table->props || depth > 16 || table->count <= 0 ||
        table->count > 2048 || table->count > budget) return;
    budget -= table->count;
    for (int i = 0; i < table->count; ++i) {
        const auto& prop = table->props[i];
        if (!prop.name || prop.offset < 0 || prop.offset > 0x40000 - base) continue;
        const int offset = base + prop.offset;
        if (itTimer) {
            // Many sibling countdowns have fields with exactly these names.
            if (prop.type != Float) continue;
            if (!std::strcmp(prop.name, "m_timestamp")) fields.bileEnd = offset;
            if (!std::strcmp(prop.name, "m_duration")) fields.bileDuration = offset;
        } else if (prop.type == DataTable) {
            if (std::strcmp(prop.name, "m_hMyWeapons") == 0)
                fields.weapons = ReadArray(prop.table, offset, 64);
            else if (std::strcmp(prop.name, "m_iAmmo") == 0)
                fields.ammo = ReadArray(prop.table, offset, 32);
            else
                Scan(prop.table, fields, offset, depth + 1, budget,
                     !std::strcmp(prop.name, "m_itTimer"));
        } else if (prop.type == Array && prop.element &&
                   !std::strcmp(prop.name, "m_hViewModel") && prop.element->type == Integer &&
                   prop.element->offset > 0 && prop.element->offset < 0x40000 - base) {
            fields.viewModel = base + prop.element->offset;
        } else {
            for (const auto& b : bindings) {
                if (prop.type == b.type && std::strcmp(prop.name, b.name) == 0) {
                    fields.*b.field = offset;
                    break;
                }
            }
        }
    }
}

// Stock clip_size from the installed weapon scripts. The replicated data
// contains the current magazine but no capacity field.
struct Gun {
    const char* name;
    int capacity;
    bool infinite = false;
};
constexpr Gun guns[] = {
    {"CAssaultRifle", 50}, {"CAutoShotgun", 10}, {"CChainsaw", 30},
    {"CGrenadeLauncher", 1}, {"CMagnumPistol", 8, true}, {"CPistol", 15, true},
    {"CPumpShotgun", 8}, {"CRifle_AK47", 40}, {"CRifle_Desert", 60},
    {"CRifle_M60", 150}, {"CRifle_SG552", 50}, {"CSMG_MP5", 50},
    {"CSMG_Silenced", 50}, {"CShotgun_Chrome", 8}, {"CShotgun_SPAS", 10},
    {"CSniperRifle", 15}, {"CSniper_AWP", 20}, {"CSniper_Military", 30},
    {"CSniper_Scout", 15}, {"CSubMachinegun", 50},
};

struct Layout {
    const ClientClass* cls = nullptr;
    Fields fields;
    const Gun* gun = nullptr;
    Throwable kind = Throwable::None;
    Medical medical = Medical::None;
    Medicine medicine = Medicine::None;
};

struct CachedVar {
    CvarSystem* cvars = nullptr;
    const ConVar* var = nullptr;
};

// Human players, SurvivorBot and special infected bots use distinct tables.
// No entity pointers are cached across calls.
struct Cache {
    Layout survivor, bot, viewModel;
    Layout items[48];
    int used = 0;
    CachedVar decay, incapHealth, sway, swayInterp, swayScale;
    EntityList* list = nullptr;
    EngineClient* engine = nullptr;
    int local = 0;
    double sampled = 0;
    Roster roster;
} cache;

Layout Describe(const ClientClass* cls, bool survivor) {
    Layout layout;
    layout.cls = cls;
    if (!survivor && cls->name) {
        const char* name = cls->name;
        if (!std::strcmp(name, "CPipeBomb")) layout.kind = Throwable::Pipe;
        else if (!std::strcmp(name, "CMolotov")) layout.kind = Throwable::Molotov;
        else if (!std::strcmp(name, "CItem_VomitJar")) layout.kind = Throwable::Bile;
        else if (!std::strcmp(name, "CFirstAidKit")) layout.medical = Medical::Kit;
        else if (!std::strcmp(name, "CItemDefibrillator")) layout.medical = Medical::Defib;
        else if (!std::strcmp(name, "CItemUpgradePackIncendiary")) layout.medical = Medical::Fire;
        else if (!std::strcmp(name, "CItemUpgradePackExplosive")) layout.medical = Medical::Explosive;
        else if (!std::strcmp(name, "CPainPills")) layout.medicine = Medicine::Pills;
        else if (!std::strcmp(name, "CItem_Adrenaline")) layout.medicine = Medicine::Adrenaline;
        for (const Gun& gun : guns) {
            if (std::strcmp(name, gun.name) == 0) {
                layout.gun = &gun;
                break;
            }
        }
    }
    if (survivor || layout.gun) {
        int budget = 8192;
        Scan(cls->table, layout.fields, 0, 0, budget);
    }
    return layout;
}

const Layout* FindItem(EntityList& list, Handle handle) {
    if (!handle || handle == UINT32_MAX) return nullptr;
    auto* net = list.GetClientNetworkableFromHandle(handle);
    const auto* cls = net ? net->GetClientClass() : nullptr;
    if (!cls) return nullptr;
    for (int i = 0; i < cache.used; ++i) {
        if (cache.items[i].cls == cls) return &cache.items[i];
    }
    if (cache.used == 48) cache.used = 0;
    cache.items[cache.used] = Describe(cls, false);
    return &cache.items[cache.used++];
}

template<class T>
T Load(const void* entity, int offset, T fallback) {
    if (offset < 0) return fallback;
    T value;
    std::memcpy(&value, static_cast<const char*>(entity) + offset, sizeof(value));
    return value;
}

float ReadVariable(CvarSystem* cvars, CachedVar& entry, const char* name, float fallback) {
    if (!cvars) return fallback;
    __try {
        if (entry.cvars != cvars) {
            const ConVar* var = cvars->FindVar(name);
            if (var && var->parent) var = var->parent;
            entry.var = var && var->name && !std::strcmp(var->name, name) ? var : nullptr;
            entry.cvars = cvars;
        }
        if (entry.var) {
            const float value = entry.var->value;
            if (std::isfinite(value) && value >= 0) return value;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        entry.var = nullptr;
    }
    return fallback;
}

int TemporaryHealth(const void* player, const Fields& f, float now, float buffer, CvarSystem* cvars) {
    if (!(buffer > 0 && buffer <= 9999)) return 0;
    const float start = Load(player, f.bufferTime, 0.0f);
    if (f.bufferTime >= 0 && std::isfinite(now) && std::isfinite(start) && now > start)
        buffer -= (now - start) * ReadVariable(cvars, cache.decay, "pain_pills_decay_rate", 0.27f);
    // TeamDisplayPlayer truncates the float returned by GetHealthBuffer().
    return buffer > 0 ? static_cast<int>(buffer) : 0;
}

void ReadConditions(EntityList& list, const void* player, const Fields& f,
                    EngineClient* engine, CvarSystem* cvars, Player& out) {
    constexpr int onGround = 1, ducking = 2;
    const int flags = Load(player, f.flags, onGround);
    out.airborne = !(flags & onGround);
    out.crouched = (flags & ducking) || Load<std::uint8_t>(player, f.ducked, 0) == 1;
    out.walking = Load<std::uint8_t>(player, f.walking, 0) == 1;
    if (f.velocityX >= 0 && f.velocityY >= 0) {
        const float x = Load(player, f.velocityX, 0.f);
        const float y = Load(player, f.velocityY, 0.f);
        const float speed = std::sqrt(x * x + y * y);
        if (std::isfinite(speed)) out.speed = speed;
    }
    const Handle owner = Load<Handle>(player, f.tongueOwner, 0);
    out.tongue = owner && owner != UINT32_MAX && list.GetClientNetworkableFromHandle(owner);
    // FL_ONFIRE is outside the bits in the player flags send proxy. Infernos
    // and direct ignition both attach a flame. m_burnPercent can persist.
    const Handle effect = Load<Handle>(player, f.effect, 0);
    if (effect && effect != UINT32_MAX) {
        auto* net = list.GetClientNetworkableFromHandle(effect);
        const auto* cls = net ? net->GetClientClass() : nullptr;
        out.onFire = cls && cls->name && !std::strcmp(cls->name, "CEntityFlame");
    }
    const float end = Load(player, f.bileEnd, -1.0f);
    const float buffer = Load(player, f.buffer, 0.0f);
    const bool hasBuffer = buffer > 0 && buffer <= 9999;
    if (!hasBuffer && !(end > 0)) return;
    const float now = engine ? engine->GetLastTimeStamp() : Load(player, f.simulationTime, -1.0f);
    // Match C_TerrorPlayer::IsIT(), including short or extended server timers.
    if (std::isfinite(end) && now >= 0 && now < end) {
        out.biled = true;
        const float duration = Load(player, f.bileDuration, -1.0f);
        if (duration > 0 && std::isfinite(duration))
            out.bileAge = std::max(0.0f, now - end + duration);
    }
    out.temporary = TemporaryHealth(player, f, now, buffer, cvars);
}

void ReadMagazine(EntityList& list, Handle handle, const Layout& item,
                  const void* player, const IntArray& ammo, Player& out) {
    const auto* weapon = list.GetClientEntityFromHandle(handle);
    if (!weapon) return;
    const auto& f = item.fields;
    const int clip = Load(weapon, f.clip, -1);
    if (clip < 0 || clip > 9999) return;
    out.clip = clip;
    out.reloading = Load<std::uint8_t>(weapon, f.reload, 0) == 1;
    if (clip && Load<std::uint8_t>(weapon, f.special, 0)) {
        // SurvivorUpgradeType bits 0/1 select ammunition. Bit 2 is a laser.
        const int bits = Load<std::uint8_t>(weapon, f.upgrades, 0) & 3;
        if (bits == 1) out.upgrade = Upgrade::Fire;
        if (bits == 2) out.upgrade = Upgrade::Explosive;
    }
    const bool dual = Load<std::uint8_t>(weapon, f.dual, 0) == 1;
    out.dual = dual;
    out.capacity = item.gun->capacity * (dual ? 2 : 1);
    out.infinite = item.gun->infinite;
    if (out.infinite) return;
    const int type = Load(weapon, f.ammoType, -1);
    if (type >= 0 && type < ammo.count) {
        const int reserve = Load(player, ammo.offset + type * 4, -1);
        if (reserve >= 0 && reserve <= 9999) out.reserve = reserve;
    }
}

// L4D2 replicates m_hMyWeapons to the entire team. During a pickup the active
// item can arrive first. Prefer it over an older entry in the sparse array.
template<class T>
void ReadInventory(EntityList& list, const void* player, const Fields& f, Handle active,
                   const Layout* item, T& out) {
    auto collect = [&out](const Layout& held) {
        if (out.kind == Throwable::None) out.kind = held.kind;
        if (out.medical == Medical::None) out.medical = held.medical;
        if (out.medicine == Medicine::None) out.medicine = held.medicine;
    };
    if (item) collect(*item);
    for (int i = 0; i < f.weapons.count; ++i) {
        if (out.kind != Throwable::None && out.medical != Medical::None && out.medicine != Medicine::None)
            break;
        const Handle held = Load<Handle>(player, f.weapons.offset + 4 * i, 0);
        if (held == active) continue;
        if (const auto* other = FindItem(list, held)) collect(*other);
    }
}

bool Snapshot(EntityList& list, EngineClient* engine, CvarSystem* cvars, int index, Player& out) {
    auto* net = list.GetClientNetworkable(index);
    const auto* cls = net ? net->GetClientClass() : nullptr;
    const auto* player = list.GetClientEntity(index);
    if (!cls || !player) return false;
    if (cache.survivor.cls != cls) cache.survivor = Describe(cls, true);
    const auto& f = cache.survivor.fields;
    // m_lifeState is a one-byte field despite the integer wire type.
    if (Load(player, f.team, 0) != 2 || Load<std::uint8_t>(player, f.life, 1) != 0 ||
        Load(player, f.observer, 0) != 0) return false;
    out.health = Load(player, f.health, 0);
    out.incapacitated = Load<std::uint8_t>(player, f.incapacitated, 0) == 1;
    if (out.health <= 0 || out.health > 9999) return false;
    const int maxHealth = Load(player, f.maximum, 100);
    if (maxHealth > 0 && maxHealth <= 9999) out.maxHealth = maxHealth;
    ReadConditions(list, player, f, engine, cvars, out);

    const Handle active = Load<Handle>(player, f.active, 0);
    out.weapon = active;
    const auto* item = FindItem(list, active);
    if (item && item->gun) ReadMagazine(list, active, *item, player, f.ammo, out);
    const Handle vm = Load<Handle>(player, f.viewModel, 0);
    if (vm && vm != UINT32_MAX && out.capacity > 0) {
        auto* network = list.GetClientNetworkableFromHandle(vm);
        auto* type = network ? network->GetClientClass() : nullptr;
        auto* model = type ? list.GetClientEntityFromHandle(vm) : nullptr;
        if (model) {
            if (cache.viewModel.cls != type) cache.viewModel = Describe(type, true);
            out.sequence = Load<int>(model, cache.viewModel.fields.sequence, -1);
        }
    }
    ReadInventory(list, player, f, active, item, out);
    out.throwable = out.kind == Throwable::None ? 0 : 1;
    return true;
}

void ReadName(const PlayerInfo& info, Teammate& row) {
    static constexpr const char* characters[] = {
        "Nick", "Rochelle", "Coach", "Ellis", "Bill", "Zoey", "Francis", "Louis"
    };
    static_assert(sizeof(row.name) > sizeof(info.name));
    size_t length = 0;
    for (unsigned char c : info.name) {
        if (!c) break;
        if (c >= 32 && c != 127) row.name[length++] = static_cast<char>(c);
    }
    if (!length) {
        const char* fallback = row.character < 0 ? "Survivor" : characters[row.character];
        std::memcpy(row.name, fallback, std::strlen(fallback) + 1);
    }
}

void SnapshotRoster(EntityList& list, EngineClient& engine, CvarSystem* cvars, int local, Roster& out) {
    out.count = 0;
    const int limit = std::min(Roster::capacity + 1, engine.GetMaxClients());
    if (local > limit) return;
    const float time = engine.GetLastTimeStamp();
    for (int i = 1; i <= limit; ++i) {
        if (i == local) continue;
        auto* net = list.GetClientNetworkable(i);
        const auto* cls = net ? net->GetClientClass() : nullptr;
        if (!cls || !cls->name) continue;
        const bool bot = !std::strcmp(cls->name, "SurvivorBot");
        if (!bot && std::strcmp(cls->name, "CTerrorPlayer")) continue;
        auto& layout = bot ? cache.bot : cache.survivor;
        if (layout.cls != cls) layout = Describe(cls, true);
        const auto& f = layout.fields;
        const auto* player = list.GetClientEntity(i);
        if (!player || Load(player, f.team, 0) != 2 || f.health < 0 || f.life < 0) continue;
        PlayerInfo info{};
        if (!engine.GetPlayerInfo(i, &info)) continue; // Disconnected, entity pending removal.
        auto& row = out.rows[out.count++];
        row = {};
        row.index = i;
        row.userId = info.userId;
        row.modelIndex = Load<std::int16_t>(player, f.modelIndex, -1);
        const int character = Load(player, f.character, -1);
        if (character >= 0 && character < 8) row.character = character;
        ReadName(info, row);
        const int health = Load(player, f.health, 0);
        row.dead = Load<std::uint8_t>(player, f.life, 0) != 0 || health <= 0;
        if (row.dead) continue; // Keep the slot and name, without stale equipment.
        row.health = std::min(health, 9999);
        row.incapacitated = Load<std::uint8_t>(player, f.incapacitated, 0) == 1;
        if (row.incapacitated) {
            const float maximum = ReadVariable(cvars, cache.incapHealth, "survivor_incap_health", 300.f);
            row.maxHealth = maximum >= 1 && maximum <= 9999 ? static_cast<int>(maximum) : 300;
        } else {
            const int maximum = Load(player, f.maximum, 100);
            if (maximum > 0 && maximum <= 9999) row.maxHealth = maximum;
            row.temporary = TemporaryHealth(player, f, time, Load(player, f.buffer, 0.f), cvars);
        }
        const Handle active = Load<Handle>(player, f.active, 0);
        ReadInventory(list, player, f, active, FindItem(list, active), row);
    }
}
} // namespace

bool ReadPlayer(void* entityList, void* engineClient, void* cvarSystem,
                int localIndex, Player& out) noexcept {
    out = {};
    if (!entityList || localIndex <= 0 || localIndex > 64) return false;
    __try {
        Player current;
        if (!Snapshot(*static_cast<EntityList*>(entityList), static_cast<EngineClient*>(engineClient),
                      static_cast<CvarSystem*>(cvarSystem), localIndex, current)) return false;
        out = current;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ResetPlayerCache();
        return false;
    }
}

// Source's GetUILanguage reads cl_language. Read it through the same cvar
// interface as view sway, without keeping a pointer to mutable engine text.
void RefreshGameLanguage(void* cvarSystem) noexcept {
    if (!cvarSystem) return;
    __try {
        auto* var = static_cast<player_abi::CvarSystem*>(cvarSystem)->FindVar("cl_language");
        if (var && var->parent) var = var->parent;
        if (!var || !var->name || std::strcmp(var->name, "cl_language")) return;
        const char* s = var->text;
        if (!s || !*s || strnlen(s, 64) == 64) return;
        const bool zh = !_stricmp(s, "schinese") || !_stricmp(s, "tchinese") ||
                        !_stricmp(s, "chinese") ||
                        (!_strnicmp(s, "zh", 2) && (!s[2] || s[2] == '-' || s[2] == '_'));
        SetGameLanguage(zh ? Language::Chinese : Language::English);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Keep the last valid reading during engine startup and shutdown.
    }
}

void ReadViewSway(void* cvarSystem, float& seconds, float& scale) noexcept {
    auto* cvars = static_cast<CvarSystem*>(cvarSystem);
    seconds = scale = 0.f;
    if (!ReadVariable(cvars, cache.sway, "l4n_vm_sway", 0.f)) return;
    seconds = ReadVariable(cvars, cache.swayInterp, "l4n_vm_sway_interp", .10f);
    scale = ReadVariable(cvars, cache.swayScale, "l4n_vm_sway_scale", 1.6f);
}

void ReadRoster(void* entityList, void* engineClient, void* cvarSystem,
                int localIndex, double now, Roster& out) noexcept {
    out.count = 0;
    if (!entityList || !engineClient || localIndex <= 0 || localIndex > Roster::capacity + 1) return;
    __try {
        auto* list = static_cast<EntityList*>(entityList);
        auto* engine = static_cast<EngineClient*>(engineClient);
        if (cache.list != list || cache.engine != engine || cache.local != localIndex ||
            now < cache.sampled || now - cache.sampled >= 0.1) {
            SnapshotRoster(*list, *engine, static_cast<CvarSystem*>(cvarSystem), localIndex, cache.roster);
            cache.list = list;
            cache.engine = engine;
            cache.local = localIndex;
            cache.sampled = now;
        }
        std::copy_n(cache.roster.rows, cache.roster.count, out.rows);
        out.count = cache.roster.count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        cache.local = 0;
    }
}

int ReadZombieClass(void* entityList, int index) noexcept {
    if (!entityList || index <= 0 || index > 64) return 0;
    __try {
        auto* list = static_cast<EntityList*>(entityList);
        auto* net = list->GetClientNetworkable(index);
        const auto* cls = net ? net->GetClientClass() : nullptr;
        const auto* player = list->GetClientEntity(index);
        if (!cls || !player) return 0;
        // Death events can arrive after m_lifeState changed. Only the team
        // and zombie class matter here. Witches use a separate NPC event.
        const auto& fields = cache.survivor.cls == cls ? cache.survivor.fields : Describe(cls, true).fields;
        if (Load(player, fields.team, 0) != 3) return 0;
        const int id = Load(player, fields.zombieClass, 0);
        return (id >= 1 && id <= 6) || id == 8 ? id : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Both upgrade entities use CBaseUpgradeItem. The deployed model is useful
// if a server assigned and deployed a pack while the viewmodel was hidden.
Medical ReadDeployedPack(void* entityList, void* modelInfo, int index) noexcept {
    if (!entityList || !modelInfo || index <= 0 || index >= 2048) return Medical::None;
    __try {
        auto* list = static_cast<EntityList*>(entityList);
        auto* models = static_cast<ModelInfoClient*>(modelInfo);
        auto* net = list->GetClientNetworkable(index);
        const auto* cls = net ? net->GetClientClass() : nullptr;
        if (!cls || !cls->name || std::strcmp(cls->name, "CBaseUpgradeItem")) return Medical::None;
        auto* entity = list->GetClientEntity(index);
        if (!entity) return Medical::None;
        Fields fields;
        int budget = 8192;
        Scan(cls->table, fields, 0, 0, budget);
        const auto modelIndex = Load<std::int16_t>(entity, fields.modelIndex, -1);
        const auto* model = modelIndex > 0 ? models->GetModel(modelIndex) : nullptr;
        const auto* name = model ? models->GetModelName(model) : nullptr;
        if (name && std::strstr(name, "exploding_ammo.mdl")) return Medical::Explosive;
        if (name && std::strstr(name, "incendiary_ammo.mdl")) return Medical::Fire;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return Medical::None;
}

void ResetPlayerCache() noexcept {
    cache = {};
}
} // namespace ib
