#pragma once

#include "player.h"
#include "player_abi.h"
#include <atomic>
#include <bitset>
#include <chrono>
#include <cstring>
#include <excpt.h>

namespace ib::player_abi {
// Prefixes of the L4D2 GAMEEVENTSMANAGER002 interfaces. Unlike the client
// entity list, each of these interfaces has a virtual destructor in slot 0.
struct GameEvent {
    virtual ~GameEvent() = default;
    virtual const char* GetName() const = 0;
    virtual bool IsReliable() const = 0;
    virtual bool IsLocal() const = 0;
    virtual bool IsEmpty(const char*) = 0;
    virtual bool GetBool(const char*, bool) = 0;
    virtual int GetInt(const char*, int fallback = 0) = 0;
    virtual std::uint64_t GetUint64(const char*, std::uint64_t) = 0;
    virtual float GetFloat(const char*, float) = 0;
    virtual const char* GetString(const char*, const char*) = 0;
};
struct GameEventListener {
    virtual ~GameEventListener() = default;
    virtual void FireGameEvent(GameEvent*) = 0;
    virtual int GetEventDebugID() = 0;
};
struct GameEventManager {
    virtual ~GameEventManager() = default;
    virtual int LoadEventsFromFile(const char*) = 0;
    virtual void Reset() = 0;
    virtual bool AddListener(GameEventListener*, const char*, bool serverSide) = 0;
    virtual bool FindListener(GameEventListener*, const char*) = 0;
    virtual void RemoveListener(GameEventListener*) = 0;
};
}

namespace ib {
// Subscribe on the first valid survivor sample, when the client has loaded
// the event descriptions. Never register a server-side listener on a host.
class TipEvents final : public player_abi::GameEventListener {
    enum class Action { Alert, Pack, WitchStart, WitchDeath, Incap, Death, Tank, BileStart, BileEnd, Hurt, Spit, Reset };
    struct Binding { const char* name; Action action; Tip kind=Tip::Count; };
    static constexpr Binding names[] = {
        {"player_hurt", Action::Hurt, Tip::Acid}, {"entered_spit", Action::Spit, Tip::Acid},
        {"witch_harasser_set", Action::WitchStart, Tip::Witch}, {"witch_killed", Action::WitchDeath, Tip::KillWitch},
        {"player_incapacitated", Action::Incap}, {"player_death", Action::Death},
        {"tank_killed", Action::Tank, Tip::KillTank}, {"round_start", Action::Reset},
        {"player_now_it", Action::BileStart, Tip::Bile}, {"player_no_longer_it", Action::BileEnd},
        {"adrenaline_used", Action::Alert, Tip::Adrenaline}, {"pills_used", Action::Alert, Tip::Pills},
        {"heal_success", Action::Alert, Tip::Kit}, {"upgrade_pack_used", Action::Pack},
        {"defibrillator_used", Action::Alert, Tip::Defib}, {"tongue_grab", Action::Alert, Tip::Tongue}
    };
    player_abi::GameEventManager* manager = nullptr;
    player_abi::EngineClient* engine = nullptr;

    // Source serializes event callbacks. Publish only values to the model
    // sample, without retaining the event or touching any entity in dispatch.
    struct Pending { double time; int local, userid, entity; unsigned round; Action action; Tip kind; };
    static constexpr unsigned capacity = TipBatch::capacity;
    Pending pending[capacity]{};
    std::atomic<unsigned> written{0}, read{0};
    // Lifecycle updates must still get through when all transient slots are
    // busy. Only the event thread accesses the set of provoked witches.
    std::bitset<2048> witches;
    std::atomic<int> witchOwner{0}, bileOwner{0}, acidOwner{0};
    std::atomic<double> bileUntil{0}, acidUntil{0};
    std::atomic<unsigned> round{0};
    struct Totals {
        unsigned serial = 0;
        Medical pack = Medical::None;
        double lastPack = -1;
        double lastBiled = -1;
        int local = 0;
        unsigned round = 0;
        struct Kill { int userid; double time; } tanks[8]{};
        unsigned nextTank = 0;
        // Tank deaths can arrive as both player_death and tank_killed, in
        // either order. Distinct victims in the same frame still count.
        bool duplicateTank(int userid, double time) {
            for (const auto& kill : tanks)
                if (kill.userid == userid && time - kill.time < 1.) return true;
            tanks[nextTank++ % 8] = {userid, time};
            return false;
        }
    } totals;

    void clearWitches() {
        witches.reset();
        witchOwner = 0;
    }
    void resetRound() {
        clearWitches();
        bileOwner = 0;
        bileUntil = 0;
        acidOwner = 0;
        acidUntil = 0;
        ++round;
    }
    // A dead AI can disappear between dispatch and the first visible hand.
    // Keep only an exact species token, never a name from a human player.
    static Tip botSpecies(player_abi::GameEvent& e) noexcept {
        __try {
            if (!e.GetBool("victimisbot", false)) return Tip::Count;
            const char* token = e.GetString("victimname", "");
            if (!token || !*token) return Tip::Count;
            constexpr const char* species[] = {"Smoker","Boomer","Hunter","Spitter","Jockey","Charger","Tank"};
            for (int i = 0; i < int(sizeof(species)/sizeof(*species)); ++i)
                if (!_stricmp(token, species[i])) return Tip(int(Tip::KillSmoker) + i);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        return Tip::Count;
    }
    Tip deathTip(const Pending& e, void* list) const noexcept {
        __try {
            // Do not classify a new occupant of an old slot. When the
            // original entity exists, its team and class are authoritative.
            if (!list || e.entity <= 0 || engine->GetPlayerForUserID(e.userid) != e.entity) return e.kind;
            const int infected = ReadZombieClass(list, e.entity);
            if (infected == 8) return Tip::KillTank;
            if (infected >= 1 && infected <= 6) return Tip(int(Tip::KillSmoker) + infected - 1);
            if (!static_cast<player_abi::EntityList*>(list)->GetClientEntity(e.entity)) return e.kind;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        return Tip::Count;
    }
    void dispatch(player_abi::GameEvent& e, const Binding& binding) {
        if (binding.action == Action::Reset) { resetRound(); return; }
        // player_hurt is frequent. Reject unrelated hits before querying the
        // engine. L4D2 reuses DMG_ENERGYBEAM with other flags for Spitter acid.
        if (binding.action == Action::Hurt) {
            constexpr int spit = 1 << 10;
            const int type = e.GetInt("type");
            if (type && !(type & spit)) return;
            if (!type) {
                const char* weapon = e.GetString("weapon", "");
                if (!weapon || _stricmp(weapon, "insect_swarm")) return;
            }
        }
        const int local = engine->GetLocalPlayer();
        if (local <= 0 || local > 64) return;
        if (const int owner = witchOwner.load(); owner && owner != local) clearWitches();
        // tongue_grab puts the Smoker in userid, the survivor in victim.
        const int id = e.GetInt(binding.kind == Tip::Tongue ? "victim" : "userid");
        const int player = id > 0 ? engine->GetPlayerForUserID(id) : 0;
        Tip kind = binding.kind;
        int entity = 0;
        switch (binding.action) {
        case Action::Spit: // First contact. Subsequent player_hurt ticks extend it.
        case Action::Hurt: {
            if (player != local) return;
            // The puddle can still hurt a survivor after the Spitter dies.
            const double now = clock();
            const bool repeat = acidOwner.load() == local && acidUntil.load() > now;
            acidOwner = local;
            acidUntil = now + 2.;
            if (repeat) return; // Refresh the same card without filling the event queue.
            break;
        }
        case Action::WitchStart:
            entity = e.GetInt("witchid");
            if (player != local || entity <= 0 || unsigned(entity) >= witches.size()) return;
            witches[entity] = true;
            if (witchOwner.exchange(local) == local) return;
            break;
        case Action::WitchDeath:
            entity = e.GetInt("witchid");
            if (entity > 0 && unsigned(entity) < witches.size()) {
                witches[entity] = false; // Any killer ends this particular chase.
                if (witches.none()) witchOwner = 0;
            }
            if (player != local) return;
            break;
        case Action::Incap:
            entity = e.GetInt("attackerentid");
            if (player == local && entity > 0 && unsigned(entity) < witches.size() && witches[entity])
                clearWitches();
            return;
        case Action::Death:
            if (player == local) { resetRound(); return; }
            if (player > 64 || e.GetBool("abort", false)) return;
            entity = player;
            [[fallthrough]];
        case Action::Tank: {
            const int killer = e.GetInt("attacker");
            if (id <= 0 || killer <= 0 || engine->GetPlayerForUserID(killer) != local) return;
            if (binding.action == Action::Death) {
                kind = botSpecies(e);
                if (entity <= 0 && kind == Tip::Count) return;
            }
            break;
        }
        default:
            if (player != local) return;
            if (binding.action == Action::BileEnd) {
                // Record the actual event even if the wrist isn't being drawn.
                // Duplicate end notifications must not extend the tail.
                if (bileOwner.load() == local && !bileUntil.load()) bileUntil = clock() + 2.;
                return;
            }
            if (binding.action == Action::BileStart) {
                bileOwner = local;
                bileUntil = 0;
            }
            if (binding.action == Action::Pack) entity = e.GetInt("upgradeid");
            break;
        }
        const unsigned i = written.load(std::memory_order_relaxed);
        if (i - read.load(std::memory_order_acquire) >= capacity) return;
        pending[i % capacity] = {clock(), local, id, entity, round.load(), binding.action, kind};
        written.store(i + 1, std::memory_order_release);
    }
    int GetEventDebugID() override { return 42; } // EVENT_DEBUG_ID_INIT
    void FireGameEvent(player_abi::GameEvent* e) override {
        if (!e || !engine) return;
        __try {
            const char* name = e->GetName();
            if (!name) return;
            for (const auto& binding : names) {
                if (std::strcmp(name, binding.name)) continue;
                dispatch(*e, binding);
                return;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
public:
    static double clock() {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }
    void start(void* events, void* client) {
        if (manager || !events || !client) return;
        manager = static_cast<player_abi::GameEventManager*>(events);
        engine = static_cast<player_abi::EngineClient*>(client);
        for (const auto& b : names) manager->AddListener(this, b.name, false);
    }
    void stop() noexcept {
        if (!manager) return;
        __try { manager->RemoveListener(this); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        manager = nullptr;
        engine = nullptr;
        read = written.load();
        resetRound();
        totals = {};
    }
    void sample(Player& out, int local, double now, void* list, void* models) {
        auto& batch = out.alerts;
        unsigned first = read.load(std::memory_order_relaxed);
        const auto end = written.load(std::memory_order_acquire);
        const auto currentRound = round.load();
        if (totals.local != local || totals.round != currentRound) {
            const auto serial = totals.serial;
            totals = {};
            totals.serial = serial;
            totals.local = local;
            totals.round = currentRound;
        }
        batch.witchActive = witchOwner.load() == local;
        batch.acidUntil = acidOwner.load() == local ? acidUntil.load() : 0.;
        // Keep the deadline outside Motion, whose pose state gets reset after
        // a hidden hand. Both the event callback and now use steady_clock.
        if (out.biled) {
            if (totals.lastBiled < 0 && (bileOwner.load() != local || bileUntil.load())) {
                bileOwner = local; // Timer-only start, e.g. after joining mid-effect.
                bileUntil = 0;
            }
            totals.lastBiled = now;
        } else if (totals.lastBiled >= 0) {
            // Missing end event: after a sampling gap, don't add two fresh
            // seconds to the first visible frame. Use the last known active one.
            if (bileOwner.load() == local && !bileUntil.load())
                bileUntil = (now - totals.lastBiled > .3 ? totals.lastBiled : now) + 2.;
            totals.lastBiled = -1;
        }
        const bool ownBile = bileOwner.load() == local;
        batch.bileUntil = ownBile ? bileUntil.load() : 0.;
        batch.bileActive = !out.biled && ownBile && !batch.bileUntil;
        batch.count = 0;
        batch.serial = totals.serial;
        while (first != end) {
            const auto& e = pending[first++ % capacity];
            if (e.local != local || e.round != currentRound || now - e.time > 3.) continue;
            auto kind = e.kind;
            if (kind == Tip::Witch && !batch.witchActive) continue;
            if (kind == Tip::Acid && batch.acidUntil <= now) continue;
            if (kind == Tip::Bile && !batch.bileActive && !out.biled && batch.bileUntil <= now) continue;
            if (e.action == Action::Death) {
                kind = deathTip(e, list);
                if (kind == Tip::Count) continue;
            }
            if (kind == Tip::KillTank && totals.duplicateTank(e.userid, e.time)) continue;
            if (e.action == Action::Pack) {
                // The event contains only the deployed entity index. Prefer
                // the last carried pack, even if inventory removal arrived first.
                auto pack = e.time - totals.lastPack < 10. ? totals.pack : Medical::None;
                if (pack == Medical::None) pack = out.medical;
                if (pack != Medical::Fire && pack != Medical::Explosive)
                    pack = ReadDeployedPack(list, models, e.entity);
                if (pack == Medical::Fire) kind = Tip::Incendiary;
                else if (pack == Medical::Explosive) kind = Tip::Explosive;
                else continue;
                totals.pack = Medical::None;
            }
            batch.add(kind);
        }
        read.store(first, std::memory_order_release);
        if (out.medical != Medical::None) {
            totals.pack = out.medical;
            totals.lastPack = now;
        }
        totals.serial = batch.serial;
    }
};
}
