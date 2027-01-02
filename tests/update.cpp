#include "update_host.h"

namespace {
constexpr auto failPromote = L"IB_LAB_FAIL_PROMOTE";

void Install(const Game& game) {
    Session session(game);
    session.ExpectBuild("1503002");
    auto automatic = session.Page();
    Require(automatic.find("安装更新") != automatic.npos, "no cached automatic check " + automatic);
    game.ExpectClean();
    auto prompt = session.Prompt();
    game.ExpectClean();
    auto installed = Click(prompt, "确认安装");
    Require(Read(game.dll) == Read(game.next) && Read(game.old) == Read(game.original) &&
            fs::exists(game.pending) && !fs::exists(game.staging), "install while loaded " + installed);
    session.ExpectBuild("1503002");
    Require(Read(game.ini) == game.settings, "installation changed preferences");
}

void TestLanguageSwitch() {
    Game game;
    Session session(game);
    Require(session.Page().find("签名已验证，可安装") != std::string::npos, "cached Chinese offer");
    auto root = [&] { return std::string(session.plugin->RequestHudMenu(false)); };
    auto select = Click(root(), "语言 / Language");
    // If changing languages re-checked the workshop, the offer would be lost.
    fs::remove(game.package);
    Click(select, "English");
    auto page = Click(Click(root(), "Diagnostics & Reset"), "Version & Updates");
    Require(page.find("Signature verified. Ready to install") != page.npos &&
            page.find("Install update") != page.npos && page.find("签名") == page.npos,
            "cached English offer " + page);
    auto missing = Click(page, "Check for updates");
    Require(missing.find("Workshop package not found") != missing.npos &&
            missing.find("Install update") == missing.npos, "English check result " + missing);
    Click(Click(root(), "Language / 语言"), "中文");
    Require(session.Page().find("未找到订阅包") != std::string::npos, "relocalized failure");
}

void TestRestart() {
    Game game;
    Install(game);
    {
        Session session(game);
        session.ExpectBuild("1503003");
        Require(fs::exists(game.good) && !fs::exists(game.trying) && !fs::exists(game.pending),
                "device creation did not commit a healthy start");
        auto prompt = Click(session.Page(), "回滚上一版");
        Require(Read(game.dll) == Read(game.next), "rollback before confirmation");
        Click(prompt, "确认回滚");
        game.ExpectOriginal();
        session.ExpectBuild("1503003");
    }
    Session(game).ExpectBuild("1503002");
    game.ExpectOriginal();
}

void TestFailedStart() {
    Game game;
    Install(game);
    {
        Session first(game, false);
        first.ExpectBuild("1503003");
        Require(fs::exists(game.trying) && !fs::exists(game.pending), "missing start attempt marker");
    }
    {
        Session recovery(game);
        game.ExpectOriginal();
    }
    Session(game).ExpectBuild("1503002");
    game.ExpectOriginal();
}

void TestPackages() {
    Game game(false);
    Session session(game);
    auto page = session.Page();
    Require(page.find("安装更新") == page.npos, "disabled automatic check ran at launch");
    Require(Click(page, "检查更新").find("安装更新") != page.npos, "manual package check was disabled");
    for (auto name : {"good.zip", "signature.zip"}) {
        game.Use(name);
        page = Click(session.Page(), "检查更新");
        Require(page.find("安装更新") == page.npos, std::string("unexpected install for ") + name);
        game.ExpectClean();
    }
    game.Use("next.zip");
    auto prompt = session.Prompt();
    game.Use("signature.zip");
    Click(prompt, "确认安装");
    game.ExpectClean();
}

void TestFileConflicts() {
    Game game;
    {
        Session session(game);
        auto prompt = session.Prompt();
        HANDLE lock = CreateFileW(game.dll.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(lock != INVALID_HANDLE_VALUE, "cannot hold DLL without delete sharing");
        Click(prompt, "确认安装");
        CloseHandle(lock);
        game.ExpectClean();
    }
    for (const auto& path : {game.staging, game.old}) {
        Session session(game);
        auto prompt = session.Prompt();
        Write(path, "unrelated");
        Click(prompt, "确认安装");
        Require(Read(path) == "unrelated", "overwrote an unknown sidecar");
        fs::remove(path);
        Require(Click(session.Page(), "检查更新").find("安装更新") == std::string::npos,
                "file conflict must block further installs until restart");
        game.ExpectClean();
    }
}

void TestShippingBuild() {
    Game game(true, fs::absolute("build/IntelligentBracelet.dll"));
    Session session(game);
    session.ExpectBuild("1503002");
    auto page = session.Page();
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) page = Click(page, "检查更新");
        Require(page.find("不支持此安装路径") != page.npos &&
                page.find("安装更新") == page.npos && page.find("回滚上一版") == page.npos,
                "shipping build accepted lab channel " + page);
        game.ExpectClean();
    }
    // The identical next.zip must be accepted by the lab DLL in TestRestart,
    // but refused by the real DLL even at its correct workshop path.
    CheckInHost(game, L"--signature");
}

void TestBadJournal() {
    Game game;
    Install(game);
    std::string modified;
    {
        Session session(game);
        auto prompt = Click(session.Page(), "回滚上一版");
        modified = Read(game.good);
        Require(!modified.empty(), "missing backup journal");
        modified.back() ^= 1;
        Write(game.good, modified);
        Click(prompt, "确认回滚");
        Require(Read(game.dll) == Read(game.next), "rollback accepted a changed journal");
    }
    Session restart(game);
    auto page = Click(restart.Page(), "检查更新");
    Require(page.find("回滚上一版") == page.npos && page.find("安装更新") == page.npos &&
            Read(game.good) == modified && Read(game.dll) == Read(game.next) && Read(game.old) == Read(game.original),
            "corrupt .good record modified or accepted on restart");
}

void TestBadBackup() {
    Game game;
    Install(game);
    Session session(game);
    auto prompt = Click(session.Page(), "回滚上一版");
    Write(game.old, "changed after confirmation prompt");
    Click(prompt, "确认回滚");
    Require(Read(game.dll) == Read(game.next) && Read(game.old) == "changed after confirmation prompt",
            "rollback accepted or removed a changed backup");
}

void TestFailedPromotion() {
    Game game;
    Require(SetEnvironmentVariableW(failPromote, L"1") != FALSE, "enable simulated rename failure");
    {
        Session session(game);
        Click(session.Prompt(), "确认安装");
        game.ExpectClean();
    }
    Require(SetEnvironmentVariableW(failPromote, nullptr) != FALSE, "clear simulated rename failure");
    Install(game); // A new attempt after immediate restoration must be safe.
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 2) return HostMain(argv[1]);
        Require(argc == 1, "unexpected arguments");
        SetEnvironmentVariableW(failPromote, nullptr);
        TestShippingBuild();
        TestLanguageSwitch();
        TestRestart();
        TestFailedStart();
        TestPackages();
        TestFileConflicts();
        TestBadBackup();
        TestBadJournal();
        TestFailedPromotion();
        std::puts("PASS: production host and key isolation, mapped lab DLL update, restart, recovery, package and file conflicts");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
