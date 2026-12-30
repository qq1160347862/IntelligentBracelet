#include "portrait_host.h"
#include "../src/portrait_vtf.h"
#include "../src/player_abi.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace {
using ib::PortraitHost;
using ib::portraits::Clear;
using ib::portraits::Copy;
using ib::portraits::Resolve;
using Bytes = PortraitHost::Bytes;
using Pixels = std::array<std::uint32_t, 128 * 128>;

#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "portraits.cpp:%d: %s\n", __LINE__, #test); std::exit(1); \
} } while (false)

constexpr auto nick = "models/survivors/survivor_gambler.mdl";
constexpr auto bill = "models/survivors/survivor_namvet.mdl";
constexpr auto modNick = "models/l4n/s/2286093636/survivor_gambler.mdl";
constexpr auto modBill = "models/l4n/s/2286093636/survivor_namvet.mdl";

// A single 4x4 DXT block with a solid RGB565 colour. VTF 7.0, no thumbnail.
Bytes block(unsigned colour, bool dxt5 = false) {
    Bytes data(64 + (dxt5 ? 16 : 8));
    std::memcpy(data.data(), "VTF", 3);
    data[4] = 7;
    data[12] = 64;
    data[16] = data[18] = 4;
    data[24] = data[56] = 1;
    data[52] = dxt5 ? 15 : 13;
    if (dxt5) data[64] = 255;
    const unsigned rgb = dxt5 ? 72 : 64;
    data[rgb] = static_cast<unsigned char>(colour);
    data[rgb+1] = static_cast<unsigned char>(colour >> 8);
    return data;
}

Bytes material(const std::string& path) {
    const auto text = "\"UnlitGeneric\"\n{\n\"$basetexture\" \"" + path + "\"\n}\n";
    return Bytes(text.begin(), text.end());
}

void checkColour(unsigned key, std::uint32_t expected) {
    Pixels pixels{};
    CHECK(key && Copy(key, pixels.data()));
    CHECK(pixels[64 * 128 + 64] == expected);
    CHECK(!(pixels.front() >> 24) && !(pixels.back() >> 24));
}

void testDecoder() {
    Pixels pixels{};
    for (bool dxt5 : {false, true}) {
        auto data = block(0xf800, dxt5);
        CHECK(ib::DecodePortrait(data.data(), data.size(), pixels.data()));
        CHECK(pixels.front() == 0xffff0000u && pixels.back() == 0xffff0000u);
        for (std::size_t n = 0; n < data.size(); ++n)
            CHECK(!ib::DecodePortrait(data.data(), n, pixels.data()));
        data[56] = 255; // invalid mip count
        CHECK(!ib::DecodePortrait(data.data(), data.size(), pixels.data()));
    }
    auto data = block(0x001f);
    data.insert(data.begin() + 64, 24, 0);
    data[8] = 4;
    data[12] = 88;
    data[68] = 1;
    data[80] = 0x30;
    data[84] = 88;
    CHECK(ib::DecodePortrait(data.data(), data.size(), pixels.data()));
    CHECK(pixels.front() == 0xff0000ffu);
    data[84] = 87; // resource must not point back into the header
    CHECK(!ib::DecodePortrait(data.data(), data.size(), pixels.data()));
    data[84] = 255;
    CHECK(!ib::DecodePortrait(data.data(), data.size(), pixels.data()));
}

struct Models final : ib::player_abi::ModelInfoClient {
    const void* GetModel(int index) const override { return index == 1 ? nick : bill; }
    int GetModelIndex(const char*) const override { return 0; }
    const char* GetModelName(const void* model) const override { return static_cast<const char*>(model); }
};

// IClientUnknown::GetClientRenderable and IClientRenderable::GetModel.
struct LiveModel {
    const void* current = nick;
    virtual void slot0() {}
    virtual void slot1() {}
    virtual void slot2() {}
    virtual void slot3() {}
    virtual void slot4() {}
    virtual void* renderable() { return this; }
    virtual void slot6() {}
    virtual void slot7() {}
    virtual const void* model() { return current; }
};
struct Network final : ib::player_abi::Networkable {
    LiveModel live;
    void* GetIClientUnknown() override { return &live; }
    const ib::player_abi::ClientClass* GetClientClass() override { return nullptr; }
};
struct Entities final : ib::player_abi::EntityList {
    Network player;
    ib::player_abi::Networkable* GetClientNetworkable(int i) override { return i==2 ? &player : nullptr; }
    ib::player_abi::Networkable* GetClientNetworkableFromHandle(std::uint32_t) override { return nullptr; }
    void* GetClientUnknownFromHandle(std::uint32_t) override { return nullptr; }
    void* GetClientEntity(int) override { return nullptr; }
    void* GetClientEntityFromHandle(std::uint32_t) override { return nullptr; }
};

void testReassignment(PortraitHost& host, unsigned ordinary, unsigned shared) {
    Models models;
    Entities entities;
    auto& live = entities.player.live;
    ib::Roster team{};
    team.count = 1;
    auto& row = team.rows[0];
    row.index = 2;
    row.userId = 37;
    row.character = 0;
    row.modelIndex = 1;
    auto read = [&](double now) {
        ib::portraits::Update(team, 0, now, &entities, &models, &host);
        return row.portrait;
    };
    ib::portraits::Observe(2, &live, modNick, &models);
    CHECK(read(2.) == shared);
    // No draw, same client, user, model index and renderable, different pack.
    live.current = "models/l4n/s/second/survivor_gambler.mdl";
    checkColour(read(2.2), 0xffffff00u);
    live.current = nick;
    CHECK(read(2.4) == ordinary);
    live.current = modNick;
    CHECK(read(2.6) == shared);
}

void testAssignments(PortraitHost& host, unsigned ordinary, unsigned shared) {
    using ib::portraits::Observe;
    using ib::portraits::Update;
    Models models;
    ib::Roster team{};
    team.count = 2;
    for (int i = 0; i < 2; ++i) {
        auto& row = team.rows[i];
        row.index = i + 2;
        row.userId = 20 + i;
        row.character = i ? 4 : 0;
        row.modelIndex = i + 1;
    }
    // The platform may draw a different model than the networked survivor.
    Observe(2, &team.rows[0], modNick, &models);
    Observe(3, &team.rows[1], modBill, &models);
    Update(team, 0, 1.0, nullptr, &models, &host);
    CHECK(team.rows[0].portrait == shared && team.rows[1].portrait == shared);
    // Reusing an entity index must never carry the previous user's assignment.
    ++team.rows[0].userId;
    Update(team, 0, 1.01, nullptr, &models, &host);
    CHECK(team.rows[0].portrait == ordinary && team.rows[1].portrait == shared);
    team.count = 0;
    Update(team, 0, 1.02, nullptr, &models, &host);
    team.count = 2;
    Update(team, 0, 1.03, nullptr, &models, &host);
    CHECK(team.rows[0].portrait == ordinary);
    checkColour(team.rows[1].portrait, 0xff00ff00u);
}

void testMount() {
    Clear();
    PortraitHost host;
    host.useDisk = false;
    host.maxRead = 13; // fragmented VMT and VTF reads
    host.custom["materials/vgui/s_panel_gambler.vmt"] = material("VGUI\\custom_nick");
    host.custom["materials/vgui/custom_nick.vtf"] = block(0xf800);
    host.custom["materials/vgui/s_panel_namvet.vmt"] = material("vgui/s_panel_namvet");
    host.custom["materials/vgui/s_panel_namvet.vtf"] = block(0x07e0, true);
    host.custom["materials/vgui/l4n_s/2286093636.vmt"] = material("vgui/l4n_s/2286093636");
    host.custom["materials/vgui/l4n_s/2286093636.vtf"] = block(0x001f, true);

    const auto ordinary = Resolve(host, 0, nick);
    checkColour(ordinary, 0xffff0000u);
    const auto ordinaryReads = host.requests.size();
    CHECK(Resolve(host, 0, nick) == ordinary);
    CHECK(host.requests.size() == ordinaryReads);
    // L4D1 campaigns can reuse IDs 0..3. The external model determines the slot.
    checkColour(Resolve(host, 0, bill), 0xff00ff00u);
    checkColour(Resolve(host, 0, "MODELS\\SURVIVORS\\SURVIVOR_NAMVET.MDL"), 0xff00ff00u);
    checkColour(Resolve(host, 0, "survivors/survivor_namvet_light.mdl"), 0xff00ff00u);
    checkColour(Resolve(host, 0, "models/custom/unknown.mdl"), 0xffff0000u);

    const auto shared = Resolve(host, 0, modNick);
    checkColour(shared, 0xff0000ffu);
    const auto convertedReads = host.requests.size();
    CHECK(Resolve(host, 4, modBill) == shared);
    CHECK(Resolve(host, 2, "models/l4n/s/2286093636/survivor_coach.mdl") == shared);
    testAssignments(host, ordinary, shared);
    CHECK(host.requests.size() == convertedReads);
    host.custom["materials/vgui/l4n_s/second.vtf"] = block(0xffe0);
    testReassignment(host, ordinary, shared);
    checkColour(Resolve(host, 0, "models/l4n/s/99999/survivor_gambler.mdl"), 0xffff0000u);
    CHECK(!host.invalid && !host.outstanding);
    Clear();
    Pixels pixels{};
    CHECK(!Copy(shared, pixels.data()));
    host.custom["materials/vgui/l4n_s/2286093636.vtf"].pop_back();
    checkColour(Resolve(host, 0, modNick), 0xffff0000u);
    CHECK(!host.invalid && !host.outstanding);
}

void testMissing() {
    Clear();
    PortraitHost host;
    host.useDisk = false;
    Pixels pixels{};
    CHECK(!Copy(Resolve(host, -1, nullptr), pixels.data()));
    CHECK(!Copy(Resolve(host, 0, nick), pixels.data()));
    CHECK(!Copy(Resolve(host, 0, modNick), pixels.data()));
    const auto reads = host.requests.size();
    CHECK(!Copy(Resolve(host, 0, modNick), pixels.data()));
    CHECK(host.requests.size() == reads);
    Clear();
    host.custom["materials/vgui/s_panel_gambler.vmt"] = material("vgui/../../escape");
    host.custom["materials/vgui/s_panel_gambler.vtf"] = block(0xf800);
    host.custom["materials/vgui/s_panel_gambler.vtf"].pop_back();
    for (const char* path : {nick, "models/l4n/s/../survivor_gambler.mdl",
                             "models/l4n/s/c:/survivor_gambler.mdl",
                             "models/l4n/s/../../other/survivor_gambler.mdl"})
        CHECK(!Copy(Resolve(host, 0, path), pixels.data()));
    CHECK(!host.invalid && !host.outstanding);
}

void testRetry() {
    Clear();
    PortraitHost host;
    host.useDisk = false;
    ib::Roster team{};
    team.count = 1;
    auto& row = team.rows[0];
    row.index = 2;
    row.character = 0;
    auto read = [&](double now) {
        ib::portraits::Update(team, 0, now, nullptr, nullptr, &host);
        return row.portrait;
    };
    CHECK(!read(1));
    const auto misses = host.requests.size();
    CHECK(misses == 2 && !read(1.75) && host.requests.size() == misses);
    CHECK(!read(2) && host.requests.size() == misses * 2);
    host.custom["materials/vgui/s_panel_gambler.vtf"] = block(0xf800);
    CHECK(!read(3.5) && host.requests.size() == misses * 2);
    const auto ordinary = read(4);
    checkColour(ordinary, 0xffff0000u);
    const auto positive = host.requests.size();
    CHECK(read(40) == ordinary && host.requests.size() == positive);

    // Same user and model. A later mount should supersede the cached fallback.
    Models models;
    ib::portraits::Observe(2, &row, modNick, &models);
    CHECK(read(40.01) == ordinary);
    host.custom["materials/vgui/l4n_s/2286093636.vtf"] = block(0x001f);
    CHECK(read(40.5) == ordinary);
    checkColour(read(41.1), 0xff0000ffu);
    CHECK(Resolve(host, 4, modBill) == row.portrait);

    // The VMT can be available before the texture it refers to.
    Clear();
    host.custom["materials/vgui/s_panel_gambler.vmt"] = material("vgui/redirect");
    const auto fallback = read(50);
    checkColour(fallback, 0xffff0000u);
    CHECK(read(51) == fallback);
    host.custom["materials/vgui/redirect.vtf"] = block(0x07e0);
    checkColour(read(53), 0xff00ff00u);
    CHECK(!host.invalid && !host.outstanding);
}

void testWarmup() {
    Clear();
    PortraitHost host;
    host.useDisk = false;
    ib::Roster team{};
    team.count = 5;
    const char* slots[] = {"gambler","producer","coach","mechanic","namvet"};
    for (int i = 0; i < team.count; ++i) {
        team.rows[i].index = i+2;
        team.rows[i].character = i;
        host.custom[std::string("materials/vgui/s_panel_") + slots[i] + ".vtf"] = block(0x07e0);
    }
    auto read = [&](double now, bool warming, float scroll = 0.f) {
        ib::portraits::Update(team, scroll, now, nullptr, nullptr, &host, warming);
    };
    read(1, true);
    CHECK(host.requests.size() == 2 && team.rows[0].portrait && !team.rows[1].portrait);
    read(1.01, true);
    CHECK(host.requests.size() == 4 && team.rows[1].portrait && !team.rows[2].portrait);
    // The panel opened faster than prefetch. No 100 ms delay for pending rows.
    read(1.02, false);
    for (int i = 0; i < 4; ++i) checkColour(team.rows[i].portrait, 0xff00ff00u);
    CHECK(host.requests.size() == 8 && !team.rows[4].portrait);
    read(1.03, false, 1.5f);
    checkColour(team.rows[4].portrait, 0xff00ff00u);
    CHECK(host.requests.size() == 10 && !host.invalid && !host.outstanding);

    // Multiple survivors using one pack share the same cold read.
    Clear();
    Models models;
    host.requests.clear();
    host.custom["materials/vgui/l4n_s/2286093636.vtf"] = block(0x001f);
    ib::portraits::Observe(2, &team.rows[0], modNick, &models);
    ib::portraits::Observe(3, &team.rows[1], modBill, &models);
    read(2, true);
    CHECK(host.requests.size() == 2 && team.rows[0].portrait == team.rows[1].portrait);
    checkColour(team.rows[1].portrait, 0xff0000ffu);
    CHECK(!host.invalid && !host.outstanding);
}

std::uint32_t fingerprint(unsigned key) {
    Pixels pixels{};
    CHECK(key && Copy(key, pixels.data()));
    std::uint32_t hash = 2166136261u;
    bool visible = false;
    for (auto pixel : pixels) {
        visible |= (pixel >> 24) > 0;
        hash = (hash ^ pixel) * 16777619u;
    }
    CHECK(visible);
    return hash;
}

void testLocalFixtures() {
    Clear();
    PortraitHost host;
    if (!host.available()) {
        std::puts("SKIP local portrait fixtures (see tools/portrait_fixture.py)");
        return;
    }
    std::set<std::uint32_t> stock;
    const char* slots[] = {"gambler", "producer", "coach", "mechanic",
                           "namvet", "teenangst", "biker", "manager"};
    for (const char* slot : slots) {
        const auto model = std::string("models/survivors/survivor_") + slot + ".mdl";
        CHECK(stock.insert(fingerprint(Resolve(host, 0, model.c_str()))).second);
    }
    const auto original = fingerprint(Resolve(host, 0, nick));
    Clear();
    host.overlay = true; // ordinary MOD replaces only the VTF and inherits the stock VMT
    const auto replacement = fingerprint(Resolve(host, 0, nick));
    CHECK(original != replacement);
    unsigned overrides = 0;
    for (const char* slot : slots) {
        const auto file = host.root + "override/materials/vgui/s_panel_" + slot + ".vtf";
        if (!std::ifstream(file, std::ios::binary).good()) continue;
        const auto model = std::string("models/survivors/survivor_") + slot + ".mdl";
        CHECK(!stock.count(fingerprint(Resolve(host, 0, model.c_str()))));
        ++overrides;
    }
    const auto pack = Resolve(host, 0, modNick);
    const auto converted = fingerprint(pack);
    CHECK(!stock.count(converted));
    const auto reads = host.requests.size();
    CHECK(Resolve(host, 4, modBill) == pack);
    CHECK(host.requests.size() == reads);
    CHECK(fingerprint(Resolve(host, 0, nick)) == replacement);
    CHECK(!host.invalid && !host.outstanding);
    std::printf("PASS stock 8, ordinary overrides %u, L4Ns shared portrait\n", overrides);
}
} // namespace

int main() {
    testDecoder();
    testMount();
    testMissing();
    testRetry();
    testWarmup();
    testLocalFixtures();
    Clear();
    std::puts("PASS portrait decoding, path resolution, fallback and caching");
    return 0;
}
