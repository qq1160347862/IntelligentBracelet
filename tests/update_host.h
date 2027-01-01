#pragma once
#pragma warning(push)
#pragma warning(disable: 4100)
#include "../sdk/l4n_plugin.h"
#pragma warning(pop)
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
constexpr auto dllName = L"IntelligentBracelet.dll";
constexpr auto hostName = L"left4dead2.exe";

void Require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    auto length = static_cast<std::streamoff>(input.tellg());
    Require(length >= 0 && length < 64 * 1024 * 1024, "missing or invalid fixture " + path.u8string());
    std::string bytes(static_cast<size_t>(length), '\0');
    input.seekg(0);
    Require(bool(input.read(bytes.data(), length)), "read fixture");
    return bytes;
}

void Write(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << bytes;
    out.close();
    Require(bool(out), "write fixture");
}

// Each case owns a fresh directory. It never resolves an installed game path.
struct Game {
    const fs::path root = fs::absolute("build/update-tests");
    const fs::path dir = root / ("game-" + std::to_string(GetCurrentProcessId()) + "-" +
                                 std::to_string(GetTickCount64()));
    const fs::path marker;
    const fs::path plugins = dir / "bin/neko/plugins";
    const fs::path dll = plugins / dllName;
    const fs::path ini = plugins / "IntelligentBracelet.ini";
    const fs::path package;
    const fs::path original, next = root / "next" / dllName;
    const fs::path old = dll.native() + L".old", staging = dll.native() + L".new";
    const fs::path pending = dll.native() + L".pending", trying = dll.native() + L".trying";
    const fs::path good = dll.native() + L".good";
    const std::string settings;

    explicit Game(bool automatic = true, const fs::path& source = {}, const fs::path& archive = {})
        : marker(dir / (source.empty() ? ".ib-update-lab" : ".ib-test-host")),
          package(dir / "left4dead2/addons/workshop" /
                  (source.empty() ? "IntelligentBracelet.local.zip" : "3867049601.vpk")),
          original(source.empty() ? root / "old" / dllName : source),
          settings(automatic ? "[Bracelet]\r\nteam_bind=81\r\n" : "[Bracelet]\r\nautoCheckUpdates=0\r\n") {
        const auto input = archive.empty() ? root / "next.zip" : archive;
        Require(fs::is_regular_file(original) && fs::is_regular_file(input), "missing DLL or package");
        Require(fs::canonical(root.parent_path()) == root.parent_path(), "invalid build directory");
        fs::create_directory(root);
        Require(fs::canonical(root) == root && fs::create_directory(dir), "create private lab");
        Write(marker, "");
        fs::create_directories(plugins);
        fs::create_directories(package.parent_path());
        fs::copy_file(original, dll);
        Write(ini, settings);
        fs::copy_file(input, package);
    }
    Game(const Game&) = delete;
    ~Game() {
        std::error_code ec;
        if (fs::canonical(dir, ec) == dir && dir.parent_path() == root && fs::is_regular_file(marker, ec))
            fs::remove_all(dir, ec);
        if (ec) std::fprintf(stderr, "Lab cleanup failed (%d)\n", ec.value());
    }
    void Use(const char* name) const {
        fs::copy_file(root / name, package, fs::copy_options::overwrite_existing);
    }
    void ExpectOriginal() const {
        Require(Read(dll) == Read(original) && Read(ini) == settings, "original DLL and settings preserved");
    }
    void ExpectClean() const {
        ExpectOriginal();
        Require(!fs::exists(old) && !fs::exists(staging) && !fs::exists(pending) &&
                !fs::exists(trying), "failed operation left transaction files");
    }
};

std::uintptr_t Hex(const std::string& row, const char* key) {
    std::string prefix = std::string("\"") + key + "\" \"0x";
    auto pos = row.find(prefix);
    Require(pos != row.npos, "missing L4N menu argument");
    auto value = std::strtoul(row.c_str() + pos + prefix.size(), nullptr, 16);
    Require(value != 0, "invalid L4N callback or token");
    return value;
}

std::string Click(const std::string& page, const std::string& label) {
    auto start = page.find("\n  \"" + label);
    Require(start != page.npos, "missing menu row " + label + " in " + page);
    auto row = page.substr(start, page.find('\n', start + 1) - start);
    using Callback = const char* (__cdecl*)(void*);
    auto callback = reinterpret_cast<Callback>(Hex(row, "callback"));
    auto result = callback(reinterpret_cast<void*>(Hex(row, "user_data")));
    Require(result && *result, "menu returned no result");
    return result;
}

struct Image {
    HMODULE module;
    ~Image() { if (module) FreeLibrary(module); }
};

// Exercise the loaded plugin through its SDK callbacks, with the DLL mapped.
struct Session {
    Image image;
    IL4NPlugin* plugin;
    explicit Session(const Game& game, bool healthy = true) : Session(game.dll, healthy) {}
    explicit Session(const fs::path& dll, bool healthy = true) : image{LoadLibraryW(dll.c_str())} {
        Require(image.module != nullptr, "LoadLibrary failed " + std::to_string(GetLastError()));
        auto proc = GetProcAddress(image.module, "GetL4NPluginInstance");
        Require(proc != nullptr, "missing L4N factory");
        GetL4NPluginInstanceFunc factory{};
        static_assert(sizeof(factory) == sizeof(proc) && sizeof(void*) == 4);
        std::memcpy(&factory, &proc, sizeof(factory));
        plugin = factory();
        Require(plugin && plugin->GetInterfaceVersion() == 2, "invalid L4N plugin");
        plugin->OnGameLaunch();
        // No game modules or draws in this host. The device is only a signal.
        if (healthy) plugin->OnD3DDeviceCreated(reinterpret_cast<void*>(1), false);
    }
    Session(const Session&) = delete;
    std::string Page() const {
        auto root = plugin->RequestHudMenu(false);
        Require(root != nullptr, "missing L4N menu");
        return Click(Click(root, "诊断与重置"), "版本与更新");
    }
    void ExpectBuild(const char* id) const {
        auto page = Page();
        Require(page.find(std::string("当前版本   1.5.1  #") + id) != page.npos, "wrong running DLL " + page);
    }
    std::string Prompt() const {
        return Click(Click(Page(), "检查更新"), "安装更新");
    }
};

fs::path SelfPath() {
    wchar_t path[1024]{};
    const auto n = GetModuleFileNameW(nullptr, path, 1024);
    Require(n && n < 1024, "test executable path");
    return path;
}

// The shipping plugin requires a host with the game executable's name.
// Run a private copy of this test executable. Never search for a game.
void CheckInHost(const Game& game, const wchar_t* expected) {
    const auto exe = game.dir / hostName;
    const auto self = SelfPath();
    if (!fs::exists(exe)) fs::copy_file(self, exe);
    Require(fs::canonical(exe) == exe && Read(exe) == Read(self), "wrong test host");
    auto command = L"\"" + exe.native() + L"\" " + expected;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    Require(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           game.dir.c_str(), &startup, &child) != FALSE, "start test host");
    CloseHandle(child.hThread);
    DWORD code = 1;
    const auto wait = WaitForSingleObject(child.hProcess, 60000);
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(child.hProcess, 1);
        WaitForSingleObject(child.hProcess, 5000);
    }
    const auto exited = GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hProcess);
    Require(wait == WAIT_OBJECT_0 && exited && code == 0, "shipping host failed " + std::to_string(code));
    game.ExpectClean();
    Require(!fs::exists(game.good), "shipping check created backup metadata");
}

int HostMain(const wchar_t* mode) {
    const auto dir = fs::current_path();
    Require(SelfPath() == dir / hostName && fs::canonical(dir) == dir &&
            dir.parent_path().filename() == "update-tests" &&
            dir.parent_path().parent_path().filename() == "build" &&
            fs::is_regular_file(dir / ".ib-test-host"), "outside private test host");
    const char* expected = nullptr;
    if (!std::wcscmp(mode, L"--current")) expected = "已是当前版本";
    if (!std::wcscmp(mode, L"--signature")) expected = "签名验证失败";
    if (!std::wcscmp(mode, L"--integrity")) expected = "内容校验失败";
    Require(expected != nullptr, "unknown test host mode");
    Session session(dir / "bin/neko/plugins" / dllName);
    session.ExpectBuild("1501003");
    auto page = session.Page();
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) page = Click(page, "检查更新");
        Require(page.find(expected) != page.npos && page.find("安装更新") == page.npos &&
                page.find("回滚上一版") == page.npos, "unexpected shipping update state " + page);
    }
    return 0;
}
} // namespace
