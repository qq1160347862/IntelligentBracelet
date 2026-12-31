#pragma once

#include "../src/player_events.h"

namespace fixture {
using namespace ib::player_abi;
struct Event final : GameEvent {
    const char* name;
    int actor, pack, killer;
    bool bot=false, abort=false;
    const char* species="";
    const char* weapon="";
    int damageType=0;
    Event(const char* name_, int actor_, int pack_, int killer_) :
        name(name_), actor(actor_), pack(pack_), killer(killer_) {}
    const char* GetName() const override { return name; }
    bool IsReliable() const override { return false; }
    bool IsLocal() const override { return false; }
    bool IsEmpty(const char*) override { return false; }
    bool GetBool(const char* key, bool fallback) override {
        if (!std::strcmp(key, "victimisbot")) return bot;
        if (!std::strcmp(key, "abort")) return abort;
        return fallback;
    }
    int GetInt(const char* key, int fallback) override {
        if (!std::strcmp(key, "type")) return damageType;
        if (!std::strcmp(key, "userid")) return actor;
        if (!std::strcmp(key, "attacker")) return killer;
        if (!std::strcmp(key, "upgradeid") || !std::strcmp(key, "victim") ||
            !std::strcmp(key, "witchid") || !std::strcmp(key, "attackerentid")) return pack;
        return fallback;
    }
    std::uint64_t GetUint64(const char*, std::uint64_t fallback) override { return fallback; }
    float GetFloat(const char*, float fallback) override { return fallback; }
    const char* GetString(const char* key, const char* fallback) override {
        if (!std::strcmp(key, "weapon")) return weapon;
        return !std::strcmp(key, "victimname") ? species : fallback;
    }
};
struct EventHost final : GameEventManager {
    static constexpr int expected=16;
    GameEventListener* listener = nullptr;
    int count = 0, removals = 0;
    const char* names[expected+1]{};
    int LoadEventsFromFile(const char*) override { return 0; }
    void Reset() override {}
    bool AddListener(GameEventListener* target, const char* name, bool server) override {
        if (!target || server || count > expected || target->GetEventDebugID() != 42) return false;
        listener = target;
        names[count++] = name;
        return true;
    }
    bool FindListener(GameEventListener* target, const char* name) override {
        if (target && listener == target)
            for (int i = 0; i < count; ++i) if (!std::strcmp(names[i], name)) return true;
        return false;
    }
    void RemoveListener(GameEventListener* target) override {
        if (listener != target) return;
        listener = nullptr;
        count = 0;
        ++removals;
    }
    void emit(const char* name, int actor = 17, int pack = 0, int killer = 0) {
        if (!FindListener(listener, name)) return;
        Event e(name, actor, pack, killer);
        listener->FireGameEvent(&e);
    }
};
}
