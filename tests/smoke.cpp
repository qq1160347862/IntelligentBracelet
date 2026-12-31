#pragma warning(push)
#pragma warning(disable: 4100) // The SDK's default virtual handlers ignore their arguments.
#include "../sdk/l4n_plugin.h"
#pragma warning(pop)
#include "version.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

void Require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

std::uintptr_t Hex(const std::string& row, const char* key) {
    auto prefix = std::string("\"") + key + "\" \"0x";
    auto pos = row.find(prefix);
    Require(pos != row.npos, "missing L4N callback argument");
    return static_cast<std::uintptr_t>(std::strtoul(row.c_str() + pos + prefix.size(), nullptr, 16));
}

void Test(HMODULE dll) {
    static_assert(sizeof(void*) == 4, "L4N requires an x86 binary");
    auto proc = GetProcAddress(dll, "GetL4NPluginInstance");
    Require(proc != nullptr, "missing GetL4NPluginInstance");
    Require(GetProcAddress(dll, "IB_RequestOutputsV1") && GetProcAddress(dll, "IB_GetOutputStatusV1") &&
            GetProcAddress(dll, "IB_CancelOutputsV1"), "missing optional output API");
    GetL4NPluginInstanceFunc factory{};
    static_assert(sizeof(proc) == sizeof(factory));
    std::memcpy(&factory, &proc, sizeof(factory));
    auto* plugin = factory();
    Require(plugin && plugin == factory(), "expected a single plugin instance");
    Require(plugin->GetInterfaceVersion() == 2, "expected IL4NPlugin version 2");
    Require(plugin->GetName() && *plugin->GetName(), "empty plugin name");
    Require(plugin->GetVersion() && !std::strcmp(plugin->GetVersion(), ib::kVersion), "unexpected plugin version");
    const auto id = FindResourceW(dll, MAKEINTRESOURCEW(104), MAKEINTRESOURCEW(10));
    const std::string identity = "IBUP/1\n" + std::to_string(ib::kBuild) + "\n" + ib::kVersion + "\n";
    Require(id && SizeofResource(dll,id)==identity.size() &&
            !std::memcmp(LockResource(LoadResource(dll,id)),identity.data(),identity.size()), "incorrect package identity");
    const auto licenses=FindResourceW(dll, MAKEINTRESOURCEW(105), MAKEINTRESOURCEW(10));
    Require(licenses && SizeofResource(dll,licenses)>3000, "missing license notices");
    const std::string notices(static_cast<const char*>(LockResource(LoadResource(dll,licenses))), SizeofResource(dll,licenses));
    for(const auto name:{"Yulily","The RmlUi Team","Martin Ankerl"})
        Require(notices.find(name)!=notices.npos,"missing an MIT license");
    auto title = plugin->RequestHudMenu(true);
    Require(title && std::strstr(title, "智能手环"), "missing Chinese menu entry");
    auto menu = plugin->RequestHudMenu(false);
    Require(menu && std::strstr(menu, "启用手环"), "missing root menu");
    std::string root(menu);
    Require(root.find("手环位置与角度") == root.npos && root.find("弹药显示") == root.npos,
            "obsolete root menu");
    auto first = root.find("\"外观与颜色\"");
    Require(first != root.npos, "missing appearance menu");
    auto row = root.substr(first, root.find('\n', first) - first);
    using Callback = const char* (__cdecl*)(void*);
    auto enter = reinterpret_cast<Callback>(Hex(row, "callback"));
    auto data = reinterpret_cast<void*>(Hex(row, "user_data"));
    Require(enter && data, "invalid appearance callback");
    auto sub = enter(data);
    Require(sub && std::strstr(sub, "自动旋转") && !std::strstr(sub, "手环半径") &&
            !std::strstr(sub, "圆弧精度"), "appearance callback failed");

    auto atlas = FindResourceW(dll, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
    Require(atlas && SizeofResource(dll, atlas) >= 1024 * 1024, "incomplete texture atlas");
    auto quality = FindResourceW(dll, MAKEINTRESOURCEW(102), MAKEINTRESOURCEW(10));
    Require(quality && SizeofResource(dll, quality) == 2048 * 2048, "invalid quality texture atlas");
    for (WORD soundId = 200; soundId <= 216; ++soundId) {
        auto wav = FindResourceW(dll, MAKEINTRESOURCEW(soundId), L"WAVE");
        Require(!wav, "unexpected bracelet sound");
    }
    std::printf("PASS: %s %s, L4N v2, menus and embedded assets\n",
                plugin->GetName(), plugin->GetVersion());
}

} // namespace

int main() {
    HMODULE dll = LoadLibraryW(L".\\build\\IntelligentBracelet.dll");
    if (!dll) {
        std::fprintf(stderr, "LoadLibrary failed (%lu)\n", GetLastError());
        return 1;
    }
    int result = 0;
    try {
        Test(dll);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        result = 1;
    }
    FreeLibrary(dll);
    return result;
}
