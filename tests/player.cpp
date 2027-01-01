#include "../src/player.h"
#include "../src/language.h"
#include "../src/player_abi.h"
#include "event_host.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
using namespace ib::player_abi;

#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "player.cpp:%d: %s\n", __LINE__, #test); std::exit(1); \
} } while (false)

using Handle = std::uint32_t;
constexpr Handle primary = 0x1111000c, grenade = 0x2222000d, effect = 0x3333000e;
constexpr Handle medicalSlot = 0x4444000f, medicineSlot = 0x55550010;

struct Timer {
    int padding = 0;
    float duration = 0, end = -1;
};

struct Local {
    int health = 56, maximum = 110;
    bool down = false;
    std::uint8_t life = 0, padding[3] = {1, 2, 3};
    int observer = 0;
    float buffer = 35.5f, start = 100, simulation = 110;
    Handle active = primary, weapons[64]{};
    int ammo[32]{};
    Handle attached = UINT32_MAX;
    Timer bile, other;
    float velocity[3]{};
    Handle tongue = UINT32_MAX;
    int flags = 1;
    bool ducked = false, walking = false;
};
struct Survivor {
    int team = 2;
    int character = 0, zombieClass = 0;
    short modelIndex = 27;
    Local local;
};
struct Weapon {
    int clip = 21, type = 31;
    bool dual = false;
    unsigned char upgrades = 0, special = 0;
    bool reload = false;
};

RecvProp Prop(const char* name, PropType type, int offset, const RecvTable* table = nullptr) {
    RecvProp p{};
    p.name = name;
    p.type = type;
    p.offset = offset;
    p.table = table;
    return p;
}
template<std::size_t N>
RecvTable Table(RecvProp (&props)[N]) {
    RecvTable table{};
    table.props = props;
    table.count = static_cast<int>(N);
    return table;
}
template<int N> struct ArrayTable {
    RecvProp props[N];
    RecvTable table = Table(props);
    ArrayTable() {
        for (int i = 0; i < N; ++i) props[i] = Prop("element", Integer, 4 * i);
    }
};
struct Network final : Networkable {
    ClientClass cls{};
    Network(const char* name, const RecvTable* table = nullptr) {
        cls.name = name;
        cls.table = table;
    }
    void* GetIClientUnknown() override { return nullptr; }
    const ClientClass* GetClientClass() override { return &cls; }
};
struct List final : EntityList {
    Survivor player;
    Network* networks[65]{};
    Survivor teammates[65];
    Weapon weapon;
    Network *survivor = nullptr, *gun = nullptr, *throwable = nullptr, *attached = nullptr;
    Network *medical = nullptr, *medicine = nullptr;
    Network *pack = nullptr;
    short packModel = 27;
    int lookups = 0;
    Networkable* GetClientNetworkable(int i) override {
        if (i == 1) return survivor;
        if (i == 14 && pack) return pack;
        return i > 1 && i <= 64 ? networks[i] : nullptr;
    }
    Networkable* GetClientNetworkableFromHandle(Handle h) override {
        ++lookups;
        if (h == primary) return gun;
        if (h == grenade) return throwable;
        if (h == medicalSlot) return medical;
        if (h == medicineSlot) return medicine;
        if (h == effect) return attached;
        return nullptr;
    }
    void* GetClientUnknownFromHandle(Handle) override { return nullptr; }
    void* GetClientEntity(int i) override {
        if (i == 14 && pack) return &packModel;
        if (i == 1) return &player;
        return i > 1 && i <= 64 && networks[i] ? &teammates[i] : nullptr;
    }
    void* GetClientEntityFromHandle(Handle h) override { return h == primary ? &weapon : nullptr; }
};
struct Engine final : EngineClient {
    float now = 120;
    int clients = 8, nameReads = 0, disconnected = 0;
    const char* names[65]{};
    int GetMaxClients() override { return clients; }
    bool GetPlayerInfo(int index, PlayerInfo* info) override {
        CHECK(index > 0 && index <= 64 && index <= clients);
        ++nameReads;
        if (index == disconnected) return false;
        info->xuid = 1234567;
        info->userId = 100 + index;
        if (const char* name = names[index])
            std::memcpy(info->name, name, std::min(sizeof(info->name), std::strlen(name)));
        return true;
    }
    int GetLocalPlayer() override { return 1; }
    int GetPlayerForUserID(int id) override { return id == 17 ? 1 : 2; }
    float GetLastTimeStamp() override { return now; }
};
struct Models final : ModelInfoClient {
    const char* path = "models/props/terror/incendiary_ammo.mdl";
    const void* GetModel(int index) const override { return index == 27 ? path : nullptr; }
    int GetModelIndex(const char*) const override { return 0; }
    const char* GetModelName(const void* model) const override { return static_cast<const char*>(model); }
};

void TestEvents(List& list, Engine& engine) {
    ib::TipEvents events;
    fixture::EventHost host;
    ib::Player out;
    Models models;
    auto sample = [&](double delay = 0.) {
        events.sample(out, 1, ib::TipEvents::clock() + delay, &list, &models);
    };
    events.start(&host, &engine);
    events.start(&host, &engine);
    using ib::Tip;
    const auto& batch = out.alerts;
    CHECK(host.count == fixture::EventHost::expected);
    host.emit("heal_success", 5);
    host.emit("tongue_grab", 17, 5);
    host.emit("player_now_it", 5);
    host.emit("witch_harasser_set", 0);
    host.emit("upgrade_pack_begin");
    host.emit("defibrillator_used_fail");
    sample();
    CHECK(!batch.count && !batch.serial);
    host.emit("tongue_grab", 5, 17);
    host.emit("player_now_it");
    host.emit("adrenaline_used");
    host.emit("witch_harasser_set", 17, 601);
    host.emit("pills_used");
    host.emit("heal_success");
    host.emit("defibrillator_used");
    out.medical = ib::Medical::Explosive;
    sample();
    CHECK(batch.count == 7 && batch.serial == 7);
    CHECK(batch.items[0] == Tip::Tongue && batch.items[1] == Tip::Bile);
    CHECK(batch.items[2] == Tip::Adrenaline && batch.items[3] == Tip::Witch);
    CHECK(batch.items[4] == Tip::Pills && batch.items[5] == Tip::Kit && batch.items[6] == Tip::Defib);
    out.medical = ib::Medical::None;
    sample();
    CHECK(!batch.count && batch.serial == 7);
    host.emit("upgrade_pack_used");
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::Explosive);
    out.medical = ib::Medical::Fire;
    sample();
    out.medical = ib::Medical::None;
    host.emit("upgrade_pack_used");
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::Incendiary);
    RecvProp props[] = {Prop("m_nModelIndex", Integer, 0)};
    auto table = Table(props);
    Network pack("CBaseUpgradeItem", &table);
    list.pack = &pack;
    host.emit("upgrade_pack_used", 17, 14);
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::Incendiary);
    models.path = "models/props/terror/exploding_ammo.mdl";
    host.emit("upgrade_pack_used", 17, 14);
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::Explosive);
    list.pack = nullptr;
    host.emit("upgrade_pack_used", 17, 14);
    sample();
    CHECK(!batch.count);
    host.emit("pills_used");
    sample(4.);
    CHECK(!batch.count && batch.serial == 11);
    host.emit("pills_used");
    host.emit("heal_success");
    host.emit("pills_used");
    sample();
    CHECK(batch.count == 3 && batch.items[0] == Tip::Pills && batch.items[1] == Tip::Kit && batch.items[2] == Tip::Pills);
    CHECK(batch.bileActive && batch.witchActive);
    host.emit("player_no_longer_it", 15);
    sample();
    CHECK(batch.bileActive);
    const double beforeEnd = ib::TipEvents::clock();
    host.emit("player_no_longer_it");
    const double afterEnd = ib::TipEvents::clock();
    sample(1.25); // first visible hand after the event
    CHECK(!batch.bileActive);
    CHECK(batch.bileUntil >= beforeEnd + 2. && batch.bileUntil <= afterEnd + 2.);
    const double originalDeadline = batch.bileUntil;
    host.emit("player_no_longer_it");
    sample(1.75);
    CHECK(batch.bileUntil == originalDeadline);
    host.emit("player_now_it");
    out.biled = true;
    sample();
    CHECK(batch.bileUntil == 0.);
    out.biled = false;
    const double timerEnd = ib::TipEvents::clock();
    events.sample(out, 1, timerEnd, &list, &models);
    CHECK(!batch.bileActive && batch.bileUntil == timerEnd + 2.);
    sample(1.);
    CHECK(batch.bileUntil == timerEnd + 2.); // timer ends even without an end event
    out.biled = true;
    events.sample(out, 1, timerEnd + 1.1, &list, &models);
    CHECK(batch.bileUntil == 0.);
    out.biled = false;
    events.sample(out, 1, timerEnd + 5., &list, &models);
    CHECK(batch.bileUntil < timerEnd + 5.); // missed event and gap longer than the tail
    host.emit("player_now_it");
    host.emit("player_no_longer_it");
    sample(2.5);
    CHECK(!batch.bileActive && !batch.count); // the entire effect happened off screen

    // Additional provoked witches don't produce additional warnings.
    host.emit("witch_harasser_set", 17, 601);
    host.emit("witch_harasser_set", 17, 602);
    host.emit("witch_harasser_set", 16, 603);
    host.emit("witch_killed", 16, 601);
    host.emit("player_incapacitated", 17, 603);
    host.emit("player_incapacitated", 16, 602);
    sample();
    CHECK(batch.witchActive && !batch.count);
    host.emit("witch_killed", 17, 602);
    sample();
    CHECK(!batch.witchActive && batch.count == 1 && batch.items[0] == Tip::KillWitch);
    host.emit("witch_harasser_set", 17, 604);
    host.emit("witch_harasser_set", 17, 605);
    sample();
    CHECK(batch.witchActive && batch.count == 1 && batch.items[0] == Tip::Witch);
    host.emit("player_incapacitated", 17, 605);
    sample();
    CHECK(!batch.witchActive);
    host.emit("witch_harasser_set", 17, 606);
    sample(8.);
    CHECK(batch.witchActive);
    for (unsigned i = 0; i < ib::TipBatch::capacity; ++i) host.emit("pills_used");
    host.emit("witch_killed", 0, 606);
    sample();
    CHECK(!batch.witchActive && batch.count == ib::TipBatch::capacity);
    host.emit("witch_harasser_set", 17, 607);
    host.emit("player_death", 17, 607);
    sample();
    CHECK(!batch.witchActive && !batch.count);

    list.networks[2] = list.survivor;
    auto& victim = list.teammates[2];
    victim.team = 3;
    victim.local.life = 2;
    victim.local.health = 0;
    for (int i = 1; i <= 6; ++i) {
        victim.zombieClass = i;
        host.emit("player_death", 15, 0, 17);
        sample();
        CHECK(batch.count == 1 && batch.items[0] == Tip(int(Tip::KillSmoker) + i - 1));
    }
    host.emit("player_death", 15, 0, 16);
    host.emit("player_death", 0, 98, 17);
    host.emit("tank_killed", 15, 0, 16);
    sample();
    CHECK(!batch.count);
    victim.team = 2;
    host.emit("player_death", 15, 0, 17);
    fixture::Event gone("player_death", 15, 0, 17);
    gone.bot = true;
    gone.species = "hunter";
    host.listener->FireGameEvent(&gone);
    sample();
    CHECK(!batch.count); // a survivor bot's name cannot override its team
    victim.team = 3;
    victim.zombieClass = 8;
    host.emit("player_death", 15, 0, 17);
    host.emit("tank_killed", 15, 0, 17);
    host.emit("tank_killed", 16, 0, 17);
    sample();
    CHECK(batch.count == 2 && batch.items[0] == Tip::KillTank && batch.items[1] == Tip::KillTank);
    host.emit("player_death", 16, 0, 17);
    sample();
    CHECK(!batch.count);
    host.listener->FireGameEvent(&gone);
    list.networks[2] = nullptr; // AI slot removed before the next hand sample
    gone.bot = false;
    host.listener->FireGameEvent(&gone);
    gone.bot = true;
    gone.abort = true;
    host.listener->FireGameEvent(&gone);
    gone.abort = false;
    gone.species = "HunterFan";
    host.listener->FireGameEvent(&gone);
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::KillHunter);
    victim = {};
    fixture::Event hurt("player_hurt", 16, 0, 0);
    host.emit("entered_spit", 16);
    hurt.damageType = 263168; // Spitter acid and DMG_DO_NOT_INTERRUPT.
    host.listener->FireGameEvent(&hurt);
    hurt.actor = 17;
    hurt.damageType = 8;
    host.listener->FireGameEvent(&hurt); // Fire is a separate condition.
    hurt.damageType = 0;
    hurt.weapon = "spitter_claw";
    host.listener->FireGameEvent(&hurt);
    sample();
    CHECK(!batch.count && !batch.acidUntil);
    host.emit("entered_spit");
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::Acid);
    host.emit("round_start");
    hurt.damageType = 263168;
    hurt.weapon = "";
    const double beforeSpit = ib::TipEvents::clock();
    for (int i = 0; i < 40; ++i) host.listener->FireGameEvent(&hurt);
    const double afterSpit = ib::TipEvents::clock();
    host.emit("pills_used");
    sample();
    CHECK(batch.count == 2 && batch.items[0] == Tip::Acid && batch.items[1] == Tip::Pills);
    CHECK(batch.acidUntil >= beforeSpit + 2. && batch.acidUntil <= afterSpit + 2.);
    const double firstDeadline = batch.acidUntil;
    host.emit("entered_spit");
    host.listener->FireGameEvent(&hurt);
    sample();
    CHECK(!batch.count && batch.acidUntil >= firstDeadline);
    events.sample(out, 2, ib::TipEvents::clock(), &list, &models);
    CHECK(!batch.acidUntil);
    host.emit("player_death");
    sample();
    CHECK(!batch.acidUntil);
    hurt.damageType = 0;
    hurt.weapon = "insect_swarm";
    host.listener->FireGameEvent(&hurt);
    sample(2.5);
    CHECK(!batch.count && batch.acidUntil > 0.); // Nothing to replay after a long hidden pose.
    host.emit("round_start");
    host.listener->FireGameEvent(&hurt);
    sample();
    CHECK(batch.count == 1 && batch.items[0] == Tip::Acid);
    host.emit("witch_harasser_set", 17, 608);
    host.emit("player_now_it");
    host.emit("round_start");
    sample();
    CHECK(!batch.count && !batch.witchActive && !batch.bileActive && !batch.bileUntil && !batch.acidUntil);
    host.emit("heal_success");
    events.stop();
    events.stop();
    CHECK(!host.listener && host.removals == 1);
    events.start(&host, &engine);
    sample();
    CHECK(!batch.count && !batch.serial);
    events.stop();
}
struct Variables final : CvarSystem {
    ConVar root{}, child{};
    int lookups = 0;
    Variables() {
        root.name = "pain_pills_decay_rate";
        root.value = 0.5f;
        child.parent = &root;
    }
    const ConVar* FindVar(const char* name) override {
        ++lookups;
        return std::strcmp(name, root.name) == 0 ? &child : nullptr;
    }
};

void TestLanguage() {
    Variables vars;
    vars.root.name="cl_language";
    auto read=[&](const char* name) {
        vars.root.text=name;
        ib::RefreshGameLanguage(&vars);
        return ib::EnglishActive();
    };
    CHECK(!read(nullptr));
    CHECK(read("english"));
    ib::RefreshGameLanguage(nullptr);
    CHECK(read("") && read(nullptr));
    for(auto s:{"schinese","TChinese","chinese","zh","zh-CN","zh_Hant","ZH-TW"}) {
        CHECK(read("french") && !read(s));
    }
    ib::SetPreferredLanguage(ib::Language::English);
    CHECK(read("schinese"));
    ib::SetPreferredLanguage(ib::Language::Chinese);
    CHECK(!read("english"));
    ib::SetPreferredLanguage(ib::Language::Auto);
    CHECK(ib::EnglishActive());
    CHECK(!read("schinese"));
}

void TestViewSway() {
    struct Sway final : CvarSystem {
        ConVar enabled{}, interp{}, scale{};
        bool onlySwitch = false;
        int lookups = 0;
        Sway() {
            enabled.name = "l4n_vm_sway";
            interp.name = "l4n_vm_sway_interp";
            scale.name = "l4n_vm_sway_scale";
        }
        const ConVar* FindVar(const char* name) override {
            ++lookups;
            if (!std::strcmp(name, enabled.name)) return &enabled;
            if (onlySwitch) return nullptr;
            if (!std::strcmp(name, interp.name)) return &interp;
            if (!std::strcmp(name, scale.name)) return &scale;
            return nullptr;
        }
    } vars;
    ib::ResetPlayerCache();
    float seconds = 1, scale = 1;
    auto read = [&](void* system) { ib::ReadViewSway(system, seconds, scale); };
    read(nullptr);
    CHECK(seconds == 0 && scale == 0);
    Variables missing;
    read(&missing);
    CHECK(seconds == 0 && scale == 0);
    read(&vars);
    CHECK(seconds == 0 && scale == 0 && vars.lookups == 1);
    vars.enabled.value = 1;
    vars.interp.value = .2f;
    vars.scale.value = 1.2f;
    read(&vars);
    CHECK(seconds == .2f && scale == 1.2f && vars.lookups == 3);
    vars.interp.value = .05f;
    vars.scale.value = 0;
    read(&vars);
    CHECK(seconds == .05f && scale == 0 && vars.lookups == 3);
    vars.scale.value = std::numeric_limits<float>::quiet_NaN();
    vars.interp.value = -1;
    read(&vars);
    CHECK(seconds == .10f && scale == 1.6f);
    vars.enabled.value = 0;
    read(&vars);
    CHECK(seconds == 0 && scale == 0 && vars.lookups == 3);
    ib::ResetPlayerCache();
    vars.enabled.value = 1;
    vars.onlySwitch = true;
    read(&vars);
    CHECK(seconds == .10f && scale == 1.6f && vars.lookups == 6);
    ib::ResetPlayerCache();
}

void TestRoster(Network& survivor) {
    ib::ResetPlayerCache();
    Engine engine;
    Variables vars;
    List list;
    Network bot("SurvivorBot", survivor.cls.table), witch("Witch", survivor.cls.table);
    Network bile("CItem_VomitJar"), fire("CItemUpgradePackIncendiary"), pills("CPainPills");
    list.survivor = &survivor;
    list.throwable = &bile;
    list.medical = &fire;
    list.medicine = &pills;
    list.networks[2] = list.networks[3] = list.networks[5] = list.networks[6] = &survivor;
    list.networks[4] = &bot;
    list.networks[7] = &witch;
    list.networks[8] = &survivor;
    auto& human = list.teammates[2];
    human.character = 5;
    human.local.active = medicalSlot;
    human.local.weapons[63] = grenade;
    human.local.weapons[4] = medicineSlot;
    engine.names[2] = "Zoey\t乔伊\n";
    list.teammates[3].team = 1;
    list.teammates[4].character = 2;
    list.teammates[4].local.down = true;
    list.teammates[4].local.health = 245;
    auto& infected = list.teammates[5];
    infected.team = 3;
    infected.local.life = 2;
    list.teammates[6].local.life = 2;
    list.teammates[6].local.active = grenade;
    list.teammates[6].character = 10;
    engine.disconnected = 8;
    ib::Roster team;
    auto read = [&](double now, int local = 1) {
        ib::ReadRoster(&list, &engine, &vars, local, now, team);
    };
    read(0.);
    CHECK(team.count == 3 && engine.nameReads == 4);
    const auto& first = team.rows[0];
    const auto& second = team.rows[1];
    const auto& last = team.rows[2];
    CHECK(first.index == 2 && first.character == 5 && !std::strcmp(first.name, "Zoey乔伊"));
    CHECK(first.userId == 102 && first.modelIndex == 27);
    CHECK(!first.dead && !first.incapacitated && first.health == 56 && first.maxHealth == 110 && first.temporary == 25);
    CHECK(first.kind == ib::Throwable::Bile && first.medical == ib::Medical::Fire && first.medicine == ib::Medicine::Pills);
    CHECK(second.index == 4 && second.character == 2 && !std::strcmp(second.name, "Coach"));
    CHECK(second.incapacitated && !second.dead && second.health == 245 && second.maxHealth == 300 && !second.temporary);
    CHECK(last.index == 6 && last.dead && last.character == -1 && !last.health && !last.temporary);
    CHECK(last.kind == ib::Throwable::None && last.medical == ib::Medical::None);
    human.local.health = 2;
    human.local.weapons[63] ^= 0x10000;
    read(.08);
    CHECK(team.count == 3 && first.health == 56 && engine.nameReads == 4);
    read(.11);
    CHECK(first.health == 2 && first.kind == ib::Throwable::None && engine.nameReads == 8);
    read(.12, 2);
    CHECK(team.count == 3 && first.index == 1);
    list.networks[4] = nullptr;
    read(.01, 2);
    CHECK(team.count == 2);
    ib::ResetPlayerCache();
    list.networks[4] = &bot;
    read(.02, 2);
    CHECK(team.count == 3);
    for (int id = 0; id < 10; ++id) {
        infected.zombieClass = human.zombieClass = id;
        const int expected = (id >= 1 && id <= 6) || id == 8 ? id : 0;
        CHECK(ib::ReadZombieClass(&list, 5) == expected);
        CHECK(ib::ReadZombieClass(&list, 2) == 0);
    }
    CHECK(!ib::ReadZombieClass(&list, 65) && !ib::ReadZombieClass(nullptr, 5));
    engine.clients = 128;
    engine.disconnected = 0;
    for (int i = 2; i <= 64; ++i) {
        list.networks[i] = &survivor;
        list.teammates[i].team = 2;
    }
    read(1.);
    CHECK(team.count == ib::Roster::capacity && team.rows[team.count - 1].index == 64);
    read(1.05, 0);
    CHECK(team.count == 0);
    ib::ResetPlayerCache();
}
} // namespace

int main() {
    TestLanguage();
    TestViewSway();
    ArrayTable<64> weapons;
    ArrayTable<32> ammo;
    RecvProp timerProps[] = {
        Prop("m_duration", Float, offsetof(Timer, duration)),
        Prop("m_timestamp", Float, offsetof(Timer, end)),
    };
    auto timerTable = Table(timerProps);
    RecvProp localProps[] = {
        Prop("m_iHealth", Integer, offsetof(Local, health)),
        Prop("m_isIncapacitated", Integer, offsetof(Local, down)),
        Prop("m_iMaxHealth", Integer, offsetof(Local, maximum)),
        Prop("m_lifeState", Integer, offsetof(Local, life)),
        Prop("m_iObserverMode", Integer, offsetof(Local, observer)),
        Prop("m_healthBuffer", Float, offsetof(Local, buffer)),
        Prop("m_healthBufferTime", Float, offsetof(Local, start)),
        Prop("m_flSimulationTime", Integer, offsetof(Local, simulation)),
        Prop("m_hActiveWeapon", Integer, offsetof(Local, active)),
        Prop("m_hMyWeapons", DataTable, offsetof(Local, weapons), &weapons.table),
        Prop("m_iAmmo", DataTable, offsetof(Local, ammo), &ammo.table),
        Prop("m_hEffectEntity", Integer, offsetof(Local, attached)),
        Prop("m_itTimer", DataTable, offsetof(Local, bile), &timerTable),
        Prop("m_otherTimer", DataTable, offsetof(Local, other), &timerTable),
        Prop("m_vecVelocity[0]", Float, offsetof(Local, velocity)),
        Prop("m_vecVelocity[1]", Float, offsetof(Local, velocity) + 4),
        Prop("m_tongueOwner", Integer, offsetof(Local, tongue)),
        Prop("m_fFlags", Integer, offsetof(Local, flags)),
        Prop("m_bDucked", Integer, offsetof(Local, ducked)),
        Prop("m_bIsWalking", Integer, offsetof(Local, walking)),
    };
    auto localTable = Table(localProps);
    RecvProp playerProps[] = {
        Prop("m_iTeamNum", Integer, offsetof(Survivor, team)),
        Prop("m_survivorCharacter", Integer, offsetof(Survivor, character)),
        Prop("m_zombieClass", Integer, offsetof(Survivor, zombieClass)),
        Prop("m_nModelIndex", Integer, offsetof(Survivor, modelIndex)),
        Prop("localdata", DataTable, offsetof(Survivor, local), &localTable),
    };
    auto playerTable = Table(playerProps);
    RecvProp gunProps[] = {
        Prop("m_iClip1", Integer, offsetof(Weapon, clip)),
        Prop("m_iPrimaryAmmoType", Integer, offsetof(Weapon, type)),
        Prop("m_isDualWielding", Integer, offsetof(Weapon, dual)),
        Prop("m_upgradeBitVec", Integer, offsetof(Weapon, upgrades)),
        Prop("m_nUpgradedPrimaryAmmoLoaded", Integer, offsetof(Weapon, special)),
        Prop("m_bInReload", Integer, offsetof(Weapon, reload)),
    };
    auto gunTable = Table(gunProps);
    Network survivor("CTerrorPlayer", &playerTable), rifle("CRifle_AK47", &gunTable);
    Network pistol("CPistol", &gunTable), smg("CSubMachinegun", &gunTable), kit("CFirstAidKit");
    Network pipe("CPipeBomb"), molotov("CMolotov"), bile("CItem_VomitJar");
    Network defib("CItemDefibrillator"), fire("CItemUpgradePackIncendiary"), explosive("CItemUpgradePackExplosive");
    Network pills("CPainPills"), adrenaline("CItem_Adrenaline");
    Network flame("CEntityFlame"), dissolve("CEntityDissolve");
    List list;
    list.survivor = &survivor;
    list.gun = &rifle;
    list.throwable = &pipe;
    Local& local = list.player.local;
    local.ammo[31] = 243;
    local.weapons[0] = primary;
    local.weapons[1] = UINT32_MAX;
    local.weapons[63] = grenade;
    Engine engine;
    Variables vars;
    ib::Player out;
    auto read = [&]() { return ib::ReadPlayer(&list, &engine, &vars, 1, out); };

    CHECK(read() && out.health == 56 && out.maxHealth == 110 && out.temporary == 25);
    CHECK(out.clip == 21 && out.capacity == 40 && out.reserve == 243 && !out.infinite);
    CHECK(out.throwable == 1 && list.lookups == 2);
    CHECK(out.kind == ib::Throwable::Pipe);
    CHECK(out.medical == ib::Medical::None && out.medicine == ib::Medicine::None);
    CHECK(!out.tongue && out.speed == 0);
    CHECK(!out.airborne && !out.crouched && !out.walking);
    local.walking = true;
    CHECK(read() && !out.airborne && !out.crouched && out.walking);
    local.walking = false;
    local.flags = 3;
    CHECK(read() && !out.airborne && out.crouched && !out.walking);
    local.flags = 0;
    local.ducked = true;
    CHECK(read() && out.airborne && out.crouched);
    local.flags = 1;
    local.ducked = false;
    local.velocity[0] = -150; local.velocity[1] = 200; local.velocity[2] = 450;
    local.tongue = effect;
    Network smoker("CTerrorPlayer");
    list.attached = &smoker;
    CHECK(read() && out.tongue && out.speed == 250);
    local.tongue ^= 0x10000;
    local.velocity[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(read() && !out.tongue && out.speed == 0);
    local.tongue = UINT32_MAX;
    local.velocity[0] = local.velocity[1] = 0;
    list.attached = nullptr;
    TestEvents(list, engine);
    // Throwable comes first. The other two items can be far apart and change
    // independently of the loaded upgrade on the active gun.
    local.weapons[1] = grenade;
    local.weapons[29] = medicineSlot;
    local.weapons[62] = medicalSlot;
    list.medicine = &pills;
    list.medical = &kit;
    list.lookups = 0;
    CHECK(read() && out.kind == ib::Throwable::Pipe && list.lookups == 4);
    CHECK(out.medical == ib::Medical::Kit && out.medicine == ib::Medicine::Pills);
    list.medicine = &adrenaline;
    list.medical = &defib;
    CHECK(read() && out.medical == ib::Medical::Defib && out.medicine == ib::Medicine::Adrenaline);
    list.medical = &explosive;
    list.weapon.upgrades = 5; list.weapon.special = 12; list.weapon.reload = true;
    CHECK(read() && out.upgrade == ib::Upgrade::Fire && out.reloading);
    CHECK(out.medical == ib::Medical::Explosive);
    list.medical = &fire;
    list.weapon.upgrades = 6;
    CHECK(read() && out.upgrade == ib::Upgrade::Explosive);
    CHECK(out.medical == ib::Medical::Fire);
    local.weapons[29] ^= 0x10000;
    local.weapons[62] ^= 0x10000;
    CHECK(read() && out.medical == ib::Medical::None && out.medicine == ib::Medicine::None);
    local.active = medicineSlot;
    CHECK(read() && out.medicine == ib::Medicine::Adrenaline && out.kind == ib::Throwable::Pipe);
    local.active = primary;
    local.weapons[1] = UINT32_MAX;
    local.weapons[29] = local.weapons[62] = 0;
    list.weapon.special = 0; list.weapon.reload = false;
    CHECK(read() && out.upgrade == ib::Upgrade::None && !out.reloading);
    CHECK(!out.incapacitated);
    local.down = true; local.health = 300;
    CHECK(read() && out.incapacitated && out.health == 300);
    local.down = false; local.health = 56;
    CHECK(read() && !out.incapacitated);
    vars.root.value = 0;
    CHECK(read() && out.temporary == 35 && vars.lookups == 1);
    vars.root.value = 2;
    CHECK(read() && out.temporary == 0);
    vars.root.value = std::numeric_limits<float>::quiet_NaN();
    CHECK(read() && out.temporary == 30);
    CHECK(ib::ReadPlayer(&list, nullptr, nullptr, 1, out) && out.temporary == 32);
    engine.now = 99;
    CHECK(read() && out.temporary == 35);
    local.buffer = 0;
    CHECK(read() && out.temporary == 0);

    local.other.end = 130;
    CHECK(read() && !out.biled && !out.onFire && out.bileAge == -1);
    list.attached = &flame;
    local.attached = effect;
    CHECK(read() && out.onFire && !out.biled);
    local.bile.duration = 20;
    local.bile.end = 115;
    CHECK(read() && out.onFire && out.biled && out.bileAge == 4);
    CHECK(ib::ReadPlayer(&list, nullptr, nullptr, 1, out) && out.bileAge == 15);
    local.attached ^= 0x10000;
    CHECK(read() && !out.onFire && out.biled);
    local.attached = effect;
    list.attached = &dissolve;
    CHECK(read() && !out.onFire && out.biled);
    local.attached = UINT32_MAX;
    engine.now = local.bile.end;
    CHECK(read() && !out.biled && out.bileAge == -1);
    local.bile.end = std::numeric_limits<float>::infinity();
    CHECK(read() && !out.biled);
    local.bile.end = -1;

    list.gun = &pistol;
    list.weapon.clip = 0;
    CHECK(read() && out.clip == 0 && out.capacity == 15 && out.infinite && out.reserve == -1);
    list.weapon.dual = true;
    CHECK(read() && out.capacity == 30);
    list.gun = &smg;
    list.weapon = {};
    list.weapon.type = 32;
    CHECK(read() && out.capacity == 50 && out.reserve == -1);
    list.weapon.type = 0;
    CHECK(read() && out.reserve == 0);
    list.gun = &kit;
    CHECK(read() && out.clip == -1 && out.capacity == 0 && out.throwable == 1);
    CHECK(out.medical == ib::Medical::Kit);
    local.weapons[63] ^= 0x10000; // Stale handle with the same entity index.
    CHECK(read() && out.throwable == 0);
    list.throwable = &molotov;
    local.active = grenade;
    CHECK(read() && out.throwable == 1 && out.clip == -1);
    CHECK(out.kind == ib::Throwable::Molotov);
    local.active = UINT32_MAX;
    local.weapons[63] = grenade;
    list.throwable = &bile;
    CHECK(read() && out.throwable == 1);
    CHECK(out.kind == ib::Throwable::Bile);

    list.player.team = 3;
    CHECK(!read() && out.health == 0 && out.throwable == 0 && out.clip == -1);
    list.player.team = 2;
    local.life = 2;
    CHECK(!read());
    local.life = 0;
    local.observer = 4;
    CHECK(!read());
    local.observer = 0;
    local.health = 0;
    CHECK(!read());
    local.health = 12;
    local.maximum = 0;
    CHECK(read() && out.maxHealth == 100);
    CHECK(!ib::ReadPlayer(nullptr, &engine, &vars, 1, out));
    CHECK(!ib::ReadPlayer(&list, &engine, &vars, 0, out));
    CHECK(!ib::ReadPlayer(&list, &engine, &vars, 2, out));

    TestRoster(survivor);
    // A new session may expose different or malformed tables at the same address.
    ib::ResetPlayerCache();
    weapons.props[1].offset = 123;
    ammo.table.count = 33;
    list.gun = &rifle;
    local.active = primary;
    localTable.count -= 3; // Missing stance properties on a legacy client.
    local.flags = 2;
    local.walking = true;
    CHECK(read() && out.clip == 21 && out.throwable == 0 && out.reserve == -1);
    CHECK(!out.airborne && !out.crouched && !out.walking);
    ib::ResetPlayerCache();
    playerProps[0].type = Float;
    CHECK(!read());
    ib::ResetPlayerCache();
    std::puts("player tests passed");
    return 0;
}
