#include "../src/settings.h"
#include "../src/version.h"
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

void Require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

// Follow the same callback / user_data pairs that the L4N menu consumes.
using Callback = const char* (__cdecl*)(void*);
std::uintptr_t Address(const std::string& row, const std::string& key) {
    std::string prefix = "\"" + key + "\" \"0x";
    auto pos = row.find(prefix);
    Require(pos != row.npos, "missing address");
    return static_cast<std::uintptr_t>(std::strtoull(row.c_str() + pos + prefix.size(), nullptr, 16));
}

void CheckRows(const std::string& menu) {
    int rows = 0;
    for (size_t i = 0; (i = menu.find("\"callback\"", i)) != menu.npos; ++i) ++rows;
    Require(rows > 0 && rows <= 7, "L4N menu row count");
    Require(menu.find("精度") == menu.npos, "obsolete precision control");
    for (auto label : {"手环位置与角度", "弹药显示", "手环半径", "弹药缩放", "弹药位置与角度"})
        Require(menu.find(label) == menu.npos, "obsolete menu entry");
}

std::string Click(const std::string& menu, const std::string& label, bool refresh = false) {
    for (auto pos = menu.find("\n  \""); pos != menu.npos; pos = menu.find("\n  \"", pos + 1)) {
        auto row = menu.substr(pos + 4, menu.find('\n', pos + 1) - pos - 4);
        if (row.substr(0, row.find('"')).find(label) == row.npos) continue;
        auto callback = reinterpret_cast<Callback>(Address(row, "callback"));
        auto token = reinterpret_cast<void*>(Address(row, "user_data"));
        Require(callback && token, "zero callback or token");
        Require(callback(nullptr) == nullptr, "invalid token not rejected");
        auto result = callback(token);
        Require(result && *result, "menu did not render");
        std::string page = result;
        CheckRows(page);
        Require((page.find("\"_refresh\" \"1\"") != page.npos) == refresh, "wrong page navigation");
        return page;
    }
    throw std::runtime_error("missing row " + label + " in " + menu);
}

struct Sample {
    std::wstring dir, path;
    Sample() {
        wchar_t temp[MAX_PATH]{};
        DWORD n = GetTempPathW(MAX_PATH, temp);
        Require(n > 0 && n < MAX_PATH, "temp path");
        dir = std::wstring(temp) + L"IB_menu_" + std::to_wstring(GetCurrentProcessId()) +
              L"_" + std::to_wstring(GetTickCount64());
        Require(CreateDirectoryW(dir.c_str(), nullptr) != FALSE, "temp directory");
        path = dir + L"\\手环.ini";
    }
    void Write(const std::string& text) {
        FILE* file = nullptr;
        Require(_wfopen_s(&file, path.c_str(), L"wb") == 0, "write sample");
        auto written = std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
        Require(written == text.size(), "short sample write");
    }
    std::string Read() {
        FILE* file = nullptr;
        Require(_wfopen_s(&file, path.c_str(), L"rb") == 0, "read sample");
        char data[8192];
        auto n = std::fread(data, 1, sizeof data, file);
        std::fclose(file);
        Require(n > 0 && n < sizeof data, "invalid sample length");
        return {data, n};
    }
    ~Sample() {
        DeleteFileW(path.c_str());
        RemoveDirectoryW(dir.c_str());
    }
};

bool EffectDefaults(const ib::Settings& s) {
    const auto& c = s.particleColor;
    return s.particles && s.scanlines && s.scanlineStrength == 10 && s.scanWave && s.panelReveal &&
           s.dynamicOpacity && s.digitalGlitch &&
           s.particleDensity == 1 && s.particleSize == 1 && s.particleSpeed == 1 &&
           s.particleBrightness == 1 && c.r == 255 && c.g == 255 && c.b == 255 && c.a == 255;
}

bool SameColor(const ib::Rgba& a, const ib::Rgba& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool SamePalette(const ib::Settings& a, const ib::Settings& b) {
    return SameColor(a.health, b.health) && SameColor(a.temp, b.temp) &&
           SameColor(a.text, b.text) && SameColor(a.particleColor, b.particleColor);
}

void TestClassicColors() {
    using namespace ib;
    Sample ini;
    const std::string legacy = "[Bracelet]\nColorR=17\nColorAG=23\nColorTB=56\nparticleColorA=71\n"
                               "barsScale=1.25\ndetailsY=0.60\nparticleSpeed=1.50\nparticleBrightness=0.45\n"
                               "dynamicOpacity=0\nparticleResponse=0\nspin=0\n"
                               "theme2.ColorR=42\ntheme2.spin=1\ntheme=2\ntheme2.particleColorA=66\ntheme1.ColorR=7\n";
    ini.Write(legacy);
    SetSettingsPath(ini.path.c_str());
    auto classic = GetSettings();
    auto calibrated = [](const Settings& s) {
        return s.bars.scale == 1.25f && s.details.pos.y == .6f && s.particleSpeed == 1.50f &&
               s.particleBrightness == .45f && !s.dynamicOpacity && !s.spin;
    };
    Require(classic.health.r == 17 && classic.temp.g == 23 && classic.text.b == 56 &&
            classic.particleColor.a == 71 && calibrated(classic), "classic colors and legacy calibration");
    std::string root = Menu(false);
    auto style = Click(root, "外观与颜色");
    auto effects = Click(Click(root, "渲染与分层"), "全息特效");
    auto particle = Click(Click(effects, "粒子设置"), "粒子颜色");
    auto system = Click(root, "诊断与重置");
    Require(style.find("主题") == style.npos && ini.Read() == legacy, "no theme picker or migration on view");
    auto red = Click(Click(Click(style, "生命颜色"), "生命 红"), "+ 1", true);
    auto temp = Click(style, "临时生命颜色");
    Click(Click(temp, "临时生命 绿"), "+ 1", true);
    Click(Click(Click(style, "辅助文字颜色"), "辅助文字 蓝"), "+ 1", true);
    Click(Click(particle, "粒子 不透明度"), "+ 1", true);
    auto saved = ini.Read();
    auto custom = GetSettings();
    Require(saved.find("theme") == saved.npos && saved.find("particleResponse") == saved.npos &&
            saved.find("\nColorR=18\r\n") != saved.npos &&
            saved.find("\nparticleColorA=72\r\n") != saved.npos, "only classic keys saved");
    SetSettingsPath(ini.path.c_str());
    Require(SamePalette(GetSettings(), custom) && calibrated(GetSettings()), "custom colors persisted");
    const Settings defaults;
    Click(red, "恢复此项", true);
    Require(SameColor(GetSettings().health, defaults.health) && SameColor(GetSettings().temp, custom.temp),
            "classic channel reset");
    Click(temp, "恢复本页默认值", true);
    Require(SameColor(GetSettings().temp, defaults.temp) && SameColor(GetSettings().text, custom.text),
            "classic color page reset");
    Click(effects, "恢复特效默认值", true);
    Require(SameColor(GetSettings().particleColor, defaults.particleColor) &&
            SameColor(GetSettings().text, custom.text), "effect reset uses classic particle color");
    ini.Write("theme=4\ntheme4.ColorTR=88\ntheme4.particleColorA=66\n");
    Click(system, "重新读取配置", true);
    Require(SamePalette(GetSettings(), defaults), "discarded theme overrides use classic defaults");
}

void TestBoneOffsets() {
    using namespace ib;
    Sample ini;
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().boneOffsetMode == BoneOffsets::Auto && ini.Read().find("boneOffsetMode=0\r\n") != std::string::npos,
            "new installations use automatic bone offsets");
    const std::string oldIni = "[Bracelet]\ncheckX=0.50\ninspectBob=0\n";
    auto load = [&](const std::string& extra, int expected) {
        ini.Write(oldIni + extra);
        SetSettingsPath(ini.path.c_str());
        Require(GetSettings().boneOffsetMode == static_cast<BoneOffsets>(expected) && ini.Read() == oldIni + extra,
                "bone offset migration and validation leave the INI untouched");
    };
    load("", 0);
    load("legacyBoneOffsets=1\n", 1);
    load("legacyBoneOffsets=1\nboneOffsetMode=2\n", 2);
    load("boneOffsetMode=0\nlegacyBoneOffsets=1\n", 0);
    for (auto value : {"-1", "1.5", "3", "nan", "invalid"}) {
        load(std::string("boneOffsetMode=") + value + "\n", 0);
        load(std::string("legacyBoneOffsets=1\nboneOffsetMode=") + value + "\n", 1);
    }
    load("legacyBoneOffsets=0\n", 0);
    auto position = Click(Click(Menu(false), "检视设置"), "检视位置");
    position = Click(position, "骨距算法   自动选择", true);
    auto saved = ini.Read();
    Require(GetSettings().boneOffsetMode == BoneOffsets::Legacy && saved.find("boneOffsetMode=1\r\n") != saved.npos &&
            saved.find("legacyBoneOffsets") == saved.npos, "only the new bone mode is saved");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().boneOffsetMode == BoneOffsets::Legacy, "legacy offsets persisted");
    position = Click(position, "骨距算法   强制旧版", true);
    Require(position.find("骨距算法   强制新版") != position.npos, "Chinese runtime mode label");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().boneOffsetMode == BoneOffsets::Runtime, "runtime offsets persisted");
    auto root = Click(Click(Menu(false), "语言 / Language", true), "English", true);
    position = Click(Click(root, "Inspection"), "Inspection Position");
    position = Click(position, "Bone offsets   Force runtime", true);
    SetSettingsPath(ini.path.c_str());
    auto s = GetSettings();
    Require(s.boneOffsetMode == BoneOffsets::Auto && s.checkPos.x == .5f && !s.inspectBob && EnglishActive(),
            "cycling back to automatic preserves inspection preferences");
    position = Click(position, "Bone offsets   Auto", true);
    Require(position.find("Bone offsets   Force legacy") != position.npos, "English legacy mode label");
    position = Click(position, "Reset this page", true);
    SetSettingsPath(ini.path.c_str());
    Require(position.find("Bone offsets   Auto") != position.npos && GetSettings().boneOffsetMode == BoneOffsets::Auto &&
            !GetSettings().inspectBob, "position reset restores automatic offsets");
}

void TestInspectMotion() {
    using namespace ib;
    Sample ini;
    const std::string legacy = "[Bracelet]\ninspection_toggle=0\ncheckX=0.50\n";
    ini.Write(legacy);
    SetSettingsPath(ini.path.c_str());
    auto motion = Click(Click(Menu(false), "检视设置"), "检视晃动");
    auto s = GetSettings();
    Require(s.inspectBob && s.viewLag == ViewLag::Sync && s.viewLagTime == .10f &&
            motion.find("同步 L4N") != motion.npos && motion.find("自定义滞后时间") == motion.npos &&
            ini.Read() == legacy, "motion defaults leave the original INI untouched");

    motion = Click(motion, "走动晃动   开", true);
    motion = Click(motion, "随视角滞后时间", true);
    auto edit = Click(motion, "自定义滞后时间   0.10 秒");
    Click(edit, "+ 0.05 秒", true);
    SetSettingsPath(ini.path.c_str());
    s = GetSettings();
    Require(!s.inspectBob && s.viewLag == ViewLag::Custom && s.viewLagTime == .15f,
            "independent motion and custom lag settings persisted");
    motion = Click(motion, "随视角滞后时间", true);
    Require(GetSettings().viewLag == ViewLag::Off && motion.find("自定义滞后时间") == motion.npos,
            "disabled lag hides the editor");
    motion = Click(motion, "随视角滞后时间", true);
    Require(GetSettings().viewLag == ViewLag::Sync && GetSettings().viewLagTime == .15f,
            "sync preserves the custom value");
    Click(motion, "恢复本页默认值", true);
    s = GetSettings();
    Require(s.inspectBob && s.viewLag == ViewLag::Sync && s.viewLagTime == .10f &&
            !s.toggle && s.checkPos.x == .5f, "motion reset isolated from other inspection settings");

    ini.Write("viewLag=2\nviewLagTime=9\n");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().viewLag == ViewLag::Custom && GetSettings().viewLagTime == .50f, "lag upper limit");
    ini.Write("viewLag=0\nviewLagTime=-1\n");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().viewLag == ViewLag::Off && GetSettings().viewLagTime == 0, "lag lower limit");
    ini.Write("viewLag=1.8\nviewLagTime=nan\n");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().viewLag == ViewLag::Sync && GetSettings().viewLagTime == .10f, "invalid lag settings");
}

void TestUpdates() {
    using namespace ib;
    Sample ini;
    const std::string legacy = "[Bracelet]\nteam_bind=81\n";
    ini.Write(legacy);
    SetSettingsPath(ini.path.c_str());
    auto system = Click(Menu(false), "诊断与重置");
    auto page = Click(system, "版本与更新");
    Require(GetSettings().autoCheckUpdates && page.find(kVersion) != page.npos &&
            page.find("#" + std::to_string(kBuild)) != page.npos &&
            page.find("启动时自动检查   开") != page.npos && page.find("更新服务未就绪") != page.npos &&
            page.find("安装更新") == page.npos && page.find("回滚上一版") == page.npos,
            "unconfigured updater and automatic check defaults");
    Click(page, "检查更新", true);
    Require(ini.Read() == legacy, "unconfigured checks leave the old INI untouched");
    page = Click(page, "启动时自动检查", true);
    auto saved = ini.Read();
    SetSettingsPath(ini.path.c_str());
    Require(!GetSettings().autoCheckUpdates && GetSettings().teamKey == 'Q' &&
            saved.find("autoCheckUpdates=0\r\n") != saved.npos &&
            page.find("启动时自动检查   关") != page.npos, "automatic check preference persisted");

    static int checks = 0, installs = 0, rollbacks = 0;
    static std::uint64_t confirmed = 0;
    static UpdateMenuState state{"等待检查", {}};
    SetUpdateProvider([](UpdateAction action, std::uint64_t generation) {
        if (action == UpdateAction::Check) {
            ++checks;
            state = {"新版本", "1.5.2", true, true, 0x100000017ULL};
        } else if (action == UpdateAction::Install || action == UpdateAction::Rollback) {
            if (action == UpdateAction::Install) ++installs;
            else ++rollbacks;
            confirmed = generation;
            state.status = "手动重启游戏后生效";
        }
        return state;
    });
    page = Click(system, "版本与更新");
    Require(checks == 0 && page.find("等待检查") != page.npos, "view queries cached state only");
    page = Click(page, "检查更新", true);
    Require(checks == 1 && page.find("可用版本   1.5.2") != page.npos &&
            page.find("安装更新") != page.npos && page.find("回滚上一版") != page.npos,
            "manual check works while automatic checks are off");
    auto prompt = Click(page, "安装更新", true);
    Require(!installs && prompt.find("确认安装 1.5.2") != prompt.npos &&
            prompt.find("手动重启游戏") != prompt.npos, "explicit install confirmation");
    Click(prompt, "取消", true);
    Click(prompt, "确认安装", true);
    auto fresh = Click(page, "安装更新", true);
    Click(prompt, "确认安装", true);
    Click(fresh, "确认安装", true);
    prompt = Click(page, "安装更新", true);
    state.generation += 1ULL << 32;
    auto stale = Click(prompt, "确认安装", true);
    Require(!installs && stale.find("确认已失效") != stale.npos,
            "cancel, obsolete prompt and changed package invalidate confirmations");
    prompt = Click(page, "安装更新", true);
    auto installed = Click(prompt, "确认安装", true);
    Click(prompt, "确认安装", true);
    Require(installs == 1 && confirmed == state.generation &&
            installed.find("手动重启游戏") != installed.npos, "single-use installation and restart notice");

    prompt = Click(page, "回滚上一版", true);
    Menu(false);
    Click(prompt, "确认回滚", true);
    prompt = Click(page, "回滚上一版", true);
    state.canRollback = false;
    Click(prompt, "确认回滚", true);
    state.canRollback = true;
    Require(!rollbacks, "leaving menu or losing backup cancels rollback");
    ++state.generation;
    prompt = Click(page, "回滚上一版", true);
    Click(prompt, "确认回滚", true);
    Require(rollbacks == 1 && confirmed == state.generation && checks == 1 && ini.Read() == saved,
            "confirmed rollback does not change preferences");

    state.status = "失败\n\"{}\\";
    state.available = "1.5.2\r\"{}";
    page = Click(system, "版本与更新");
    Require(page.find("{}") == page.npos && page.find("失败\n") == page.npos &&
            page.find('\r') == page.npos, "update labels cannot create extra menu rows");
    SetUpdateProvider([](UpdateAction, std::uint64_t) -> UpdateMenuState { throw std::runtime_error("io"); });
    page = Click(page, "检查更新", true);
    Require(page.find("更新失败") != page.npos && page.find("安装更新") == page.npos,
            "provider failure leaves update actions unavailable");
    SetUpdateProvider(nullptr);
    Click(Click(system, "恢复全部"), "确认恢复", true);
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().autoCheckUpdates, "reset restores automatic check preference");
}

void TestLanguageAndTipDuration() {
    using namespace ib;
    Sample ini;
    SetGameLanguage(Language::English);
    SetSettingsPath(ini.path.c_str());
    auto saved = ini.Read();
    Require(EnglishActive() && GetSettings().language == Language::Auto && GetSettings().updateTipSeconds == 30 &&
            saved.find("language=0\r\n") != saved.npos && saved.find("updateTipSeconds=30\r\n") != saved.npos &&
            std::string(Menu(true)) == "IntelligentBracelet", "first launch follows the game, saving only Auto");
    auto languages = Click(Menu(false), "Language / 语言", true);
    Require(languages.find("Match game   [*]") != languages.npos, "active language preference");
    Require(Click(languages, "Cancel", true) == Menu(false) && ini.Read() == saved, "cancel restores root in place");
    SetGameLanguage(Language::Chinese);
    languages = Click(Menu(false), "语言 / Language", true);
    Require(!EnglishActive() && languages.find("跟随游戏   [*]") != languages.npos &&
            ini.Read() == saved, "Auto follows language changes without rewriting the INI");

    const std::string legacy = "[Bracelet]\nteam_bind=81\nautoCheckUpdates=0\n";
    ini.Write(legacy);
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().language == Language::Auto && GetSettings().updateTipSeconds == 30 &&
            ini.Read() == legacy, "new defaults leave older settings intact");
    auto switched = Click(languages, "English", true);
    Require(switched == Menu(false), "no cached parent in the previous language");
    languages = Click(switched, "Language / 语言", true);
    Require(EnglishActive() && languages.find("English   [*]") != languages.npos &&
            languages.find("Match game") != languages.npos, "immediate English switch");
    SetSettingsPath(ini.path.c_str());
    std::string root = Menu(false);
    CheckRows(root);
    Require(GetSettings().language == Language::English && EnglishActive() &&
            root.find("Enable bracelet   On") != root.npos, "manual English persists over a Chinese game");
    auto rendering = Click(root, "Rendering & Layers");
    auto scans = Click(Click(rendering, "Holographic Effects"), "Scan Settings");
    auto intensity = Click(scans, "Scanline strength");
    Require(intensity.find("Scanline strength   10x") != intensity.npos &&
            rendering.find("Renderer   Quality") != rendering.npos, "English renderer and numeric units");
    auto motion = Click(Click(root, "Inspection"), "Inspection Motion");
    motion = Click(motion, "View lag   Sync with L4N", true);
    Click(motion, "Custom lag   0.10 s");
    auto bind = Click(Click(root, "Key Bindings"), "Inspect Key   MOUSE5");
    auto prompt = Click(bind, "Bind new key", true);
    Require(prompt.find("Press a key") != prompt.npos && RecordMenuKey(VK_SPACE), "English key recording");
    bind = Click(prompt, "Save key", true);
    Require(bind.find("Inspect Key   Space") != bind.npos, "English key name");

    auto system = Click(root, "Diagnostics & Reset");
    auto updates = Click(system, "Version & Updates");
    Require(updates.find("Updater not ready") != updates.npos &&
            updates.find("Check on startup   Off") != updates.npos, "English update state and toggle");
    Require(updates.find("Update tip duration   ") == updates.npos, "no stale seconds on cached parent");
    auto edit = Click(updates, "Update tip duration");
    Require(edit.find("Update tip duration   30 s") != edit.npos, "initial duration");
    edit = Click(edit, "+ 5 s", true);
    edit = Click(edit, "- 1 s", true);
    Require(Click(updates, "Update tip duration").find("Update tip duration   34 s") != edit.npos,
            "reopen editor from cached parent");
    SetSettingsPath(ini.path.c_str());
    saved = ini.Read();
    Require(GetSettings().updateTipSeconds == 34 && saved.find("updateTipSeconds=34\r\n") != saved.npos &&
            saved.find("language=2\r\n") != saved.npos && !GetSettings().autoCheckUpdates &&
            GetSettings().teamKey == 'Q', "duration and manual language persist alongside legacy preferences");
    for (int i = 0; i < 4; ++i) edit = Click(edit, "+ 30 s", true);
    Require(GetSettings().updateTipSeconds == 120, "duration upper limit");
    for (int i = 0; i < 5; ++i) edit = Click(edit, "- 30 s", true);
    Require(GetSettings().updateTipSeconds == 5, "duration lower limit");
    Click(edit, "Reset to default", true);
    Require(GetSettings().updateTipSeconds == 30 && !GetSettings().autoCheckUpdates, "independent duration reset");
    SetUpdateProvider([](UpdateAction, std::uint64_t) {
        return UpdateMenuState{"New version", "2.0.0", true, true, 5};
    });
    updates = Click(system, "Version & Updates");
    prompt = Click(updates, "Install update   2.0.0", true);
    Require(prompt.find("Confirm install 2.0.0") != prompt.npos && prompt.find("restart game") != prompt.npos,
            "English install and restart confirmation");
    updates = Click(prompt, "Cancel", true);
    prompt = Click(updates, "Roll back", true);
    Require(prompt.find("Confirm rollback") != prompt.npos, "English rollback confirmation");
    SetUpdateProvider(nullptr);

    SetGameLanguage(Language::English);
    switched = Click(Click(root, "Language / 语言", true), "中文", true);
    Require(switched == Menu(false), "replace English root with Chinese");
    languages = Click(switched, "语言 / Language", true);
    SetSettingsPath(ini.path.c_str());
    Require(!EnglishActive() && GetSettings().language == Language::Chinese &&
            languages.find("中文   [*]") != languages.npos, "manual Chinese persists over an English game");
    updates = Click(Click(Menu(false), "诊断与重置"), "版本与更新");
    edit = Click(updates, "更新提示时长");
    Require(edit.find("更新提示时长   30 秒") != edit.npos, "localized duration");
    Click(edit, "+ 1 秒", true);
    Click(languages, "跟随游戏", true);
    Require(EnglishActive() && GetSettings().language == Language::Auto &&
            GetSettings().updateTipSeconds == 31, "return to game language with duration intact");
    ini.Write("language=9\nupdateTipSeconds=500\n");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().language == Language::Auto && GetSettings().updateTipSeconds == 120,
            "ignore unknown language and clamp duration");
    ini.Write("language=1.5\nupdateTipSeconds=-1\n");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().language == Language::Auto && GetSettings().updateTipSeconds == 5,
            "ignore fractional language and clamp duration");
    SetGameLanguage(Language::Chinese);
    ini.Write("language=2\nupdateTipSeconds=55\n");
    SetSettingsPath(ini.path.c_str());
    Click(Click(system, "Reset All Settings"), "Confirm reset", true);
    Require(!EnglishActive() && GetSettings().language == Language::Auto && GetSettings().updateTipSeconds == 30,
            "reset restores language and duration together");
}

void Test() {
    using namespace ib;
    Sample ini;
    SetSettingsPath(ini.path.c_str());
    Require(GetFileAttributesW(ini.path.c_str()) != INVALID_FILE_ATTRIBUTES, "create INI");
    ini.Write("[Bracelet]\nwristbandR=1.30\nwristbandZ=1\nwristbandRY=350\n"
              "AmmoCountS=1.10\nAmmoCountY=-0.10\nAmmoCountRX=-90\n");
    SetSettingsPath(ini.path.c_str());
    Require(std::string(Menu(true)).find("IntelligentBracelet") != std::string::npos, "menu title");
    std::string root = Menu(false);
    CheckRows(root);
    Require(GetSettings().enabled && GetSettings().key == VK_XBUTTON2 &&
            GetSettings().teamKey == VK_XBUTTON1 && GetSettings().toggle, "tap MOUSE5 and team MOUSE4 defaults");
    auto editKeys = Click(root, "编辑按钮");
    auto inspect = Click(root, "检视设置");
    Require(root.find("检视设置") < root.find("编辑按钮") &&
            root.find("编辑按钮") < root.find("语言 / Language") &&
            root.find("语言 / Language") < root.find("诊断与重置"), "group controls together before diagnostics");
    for (const auto* label : {"检视按键", "队友界面切换键"}) {
        Require(inspect.find(label) == inspect.npos && editKeys.find(label) != editKeys.npos &&
                editKeys.find(label) == editKeys.rfind(label), "each binding appears only once in Edit Buttons");
    }
    auto inspectKey = Click(editKeys, "检视按键   MOUSE5");
    auto teamKey = Click(editKeys, "队友界面切换键");
    Require(teamKey.find("MOUSE4") != teamKey.npos && !RecordMenuKey('X'), "team page initially idle");
    auto bind = [](const std::string& menu, int vk) {
        auto prompt = Click(menu, "录入新按键", true);
        Require(RecordingMenuKey() && !RecordMenuKey(0) && RecordMenuKey(vk), "capture next key only");
        Require(!RecordMenuKey('1'), "forward confirmation to host");
        auto updated = Click(prompt, "选此项保存", true);
        Require(!RecordingMenuKey(), "capture ended");
        return updated;
    };
    auto unchanged = ini.Read();
    auto pending = Click(teamKey, "录入新按键", true);
    Require(RecordMenuKey('T') && RecordMenuKey(VK_ESCAPE), "Esc discards candidate");
    Click(pending, "选此项保存", true);
    pending = Click(teamKey, "录入新按键", true);
    Require(RecordMenuKey('Q'), "capture before cancel");
    Click(pending, "取消录入", true);
    pending = Click(teamKey, "录入新按键", true);
    Require(RecordMenuKey('Q'), "capture before leaving menu");
    Menu(false);
    Click(pending, "选此项保存", true);
    Require(!RecordingMenuKey() && GetSettings().teamKey == VK_XBUTTON1 && ini.Read() == unchanged,
            "cancel and stale callbacks do not touch settings");
    bind(teamKey, VK_XBUTTON2);
    Require(GetSettings().key == VK_XBUTTON1 && GetSettings().teamKey == VK_XBUTTON2, "no duplicate keys");
    auto custom = bind(teamKey, VK_NUMPAD7);
    Require(custom.find("NUMPAD7") != custom.npos, "display arbitrary key");
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().key == VK_XBUTTON1 && GetSettings().teamKey == VK_NUMPAD7, "key persistence");
    Click(inspect, "触发方式", true);
    Click(inspect, "恢复本页默认值", true);
    Require(GetSettings().key == VK_XBUTTON1 && GetSettings().teamKey == VK_NUMPAD7 &&
            GetSettings().toggle, "resetting inspection settings preserves both custom keys");
    Click(inspect, "触发方式", true);
    Click(editKeys, "恢复默认按键", true);
    Require(GetSettings().key == VK_XBUTTON2 && GetSettings().teamKey == VK_XBUTTON1 &&
            GetSettings().toggle, "restore key defaults and trigger mode");
    bind(teamKey, 'V');
    Require(GetSettings().key == VK_XBUTTON2 && GetSettings().teamKey == 'V', "independent page key");
    Require(root.find("音效") == root.npos && GetSettings().throwableIcons && GetSettings().upgradeIcons, "new defaults");
    auto off = Click(root, "启用手环", true);
    Require(!GetSettings().enabled, "switch off");
    Click(off, "启用手环", true);
    auto tipOptions = Click(Click(root, "外观与颜色"), "动态提示");
    Require(GetSettings().tips && GetSettings().infoTips, "tip defaults");
    auto eventsOnly = Click(tipOptions, "空闲小贴士   开", true);
    Require(GetSettings().tips && !GetSettings().infoTips, "disable idle hints independently");
    Click(eventsOnly, "启用提示框   开", true);
    Require(!GetSettings().tips && !GetSettings().infoTips, "disable all tips");
    auto rendering = Click(root, "渲染与分层");
    Require(GetSettings().quality && GetSettings().layered &&
            rendering.find("质量") != rendering.npos && rendering.find("立体模式   开") != rendering.npos,
            "render defaults");
    auto compat = Click(rendering, "渲染模式", true);
    Require(!GetSettings().quality && GetSettings().layered &&
            compat.find("兼容") != compat.npos, "compatibility mode");
    auto flat = Click(compat, "立体模式", true);
    Require(!GetSettings().layered && flat.find("立体模式   关") != flat.npos, "flat mode");
    auto effects = Click(rendering, "全息特效");
    Require(EffectDefaults(GetSettings()) && effects.find("仅质量模式") != effects.npos, "effect defaults");
    Require(effects.find("全息扫描线") == effects.npos && effects.find("扫描波") == effects.npos,
            "scan toggles only on scan page");
    auto noGlitch = Click(effects, "信息层故障干扰", true);
    Require(!GetSettings().digitalGlitch && GetSettings().dynamicOpacity && GetSettings().particles &&
            GetSettings().scanlines && GetSettings().scanWave, "independent digital glitch switch");
    auto fixedOpacity = Click(noGlitch, "动态透明度", true);
    Require(!GetSettings().dynamicOpacity && GetSettings().panelReveal,
            "dynamic opacity independent of reveal");
    auto particles = Click(fixedOpacity, "粒子设置");
    Require(particles.find("粒子联动") == particles.npos, "retired particle response switch");
    Click(Click(particles, "粒子密度"), "- 0.10", true);
    Click(particles, "恢复本页默认值", true);
    Require(GetSettings().particleDensity == 1 && !GetSettings().dynamicOpacity, "reset particle options only");
    auto noField = Click(fixedOpacity, "粒子场", true);
    Require(!GetSettings().particles && GetSettings().scanlines && GetSettings().scanWave,
            "particle switch independent of scans");
    auto scans = Click(noField, "扫描设置");
    auto intensity = Click(scans, "扫描线强度");
    Require(intensity.find("扫描线强度   10倍") != intensity.npos, "scanline strength unit");
    auto maximum = Click(Click(intensity, "+ 10倍", true), "+ 5倍", true);
    Require(GetSettings().scanlineStrength == 20, "maximum scanline strength");
    Click(Click(Click(maximum, "- 10倍", true), "- 10倍", true), "- 1倍", true);
    Require(GetSettings().scanlineStrength == 0 && GetSettings().scanlines, "minimum does not flip scanlines");
    Click(intensity, "恢复此项", true);
    Require(GetSettings().scanlineStrength == 10, "restore one scanline setting");
    auto noLines = Click(scans, "全息扫描线", true);
    Click(Click(noLines, "扫描线强度"), "- 5倍", true);
    Require(!GetSettings().scanlines && GetSettings().scanlineStrength == 5 && GetSettings().scanWave,
            "scanline intensity independent of toggles");
    Click(noLines, "扫描波", true);
    Require(GetSettings().panelReveal, "panel reveal independent of scans");
    Click(noField, "检视分层展开", true);
    Require(!GetSettings().panelReveal, "panel reveal switch");
    Click(Click(particles, "粒子密度"), "+ 0.01", true);
    Click(Click(particles, "粒子大小"), "- 0.10", true);
    Click(Click(particles, "粒子速度"), "+ 0.50", true);
    Click(Click(particles, "粒子亮度"), "- 0.50", true);
    auto color = Click(particles, "粒子颜色");
    Click(Click(color, "粒子 红"), "- 1", true);
    Click(Click(color, "粒子 绿"), "- 10", true);
    Click(Click(color, "粒子 蓝"), "- 50", true);
    Click(Click(color, "粒子 不透明度"), "- 1", true);
    for (std::string title : {"整体界面", "详细信息", "血量与箭头", "内圈刻度与指南针"}) {
        auto layer = Click(rendering, title);
        Click(Click(layer, "缩放"), "+ 0.10", true);
        auto position = title == "详细信息" ? Click(layer, "详细信息位置与角度") : layer;
        Click(Click(position, "位置 X"), "+ 0.01", true);
        Click(Click(position, "位置 Y"), "- 0.10", true);
        Click(Click(position, "位置 Z"), "+ 1.00", true);
        auto angles = title == "详细信息" ? position : Click(layer, title + "角度");
        Click(Click(angles, "角度 X"), "- 90", true);
        Click(Click(angles, "角度 Y"), "+ 10", true);
        Click(Click(angles, "角度 Z"), "- 1", true);
    }
    auto style = Click(root, "外观与颜色");
    Click(style, "自动旋转", true);
    auto details = Click(rendering, "详细信息");
    auto scale = Click(details, "详细信息缩放");
    auto fine = Click(scale, "+ 0.01", true);
    Require(GetSettings().details.scale == 1.11f && fine.find("1.11") != fine.npos, "fine adjustment");
    Click(fine, "恢复此项", true);
    Require(GetSettings().details.scale == 1, "reset single adjustment");
    Click(scale, "+ 0.10", true);
    Click(Click(Click(style, "生命颜色"), "生命 蓝"), "- 10", true);
    Click(Click(Click(style, "临时生命颜色"), "不透明度"), "- 50", true);
    Click(Click(Click(style, "辅助文字颜色"), "辅助文字 红"), "- 50", true);
    Click(details, "显示弹药", true);
    Click(details, "跟随视角", true);
    Click(details, "投掷物类型图标", true);
    Click(details, "特殊弹药图标", true);
    Click(inspect, "启用检视", true);
    Click(inspect, "触发方式", true);
    bind(inspectKey, VK_XBUTTON1);
    Click(inspect, "显示生命状态", true);
    Click(inspect, "显示罗盘", true);
    Click(Click(Click(inspect, "检视位置"), "位置 X"), "- 0.01", true);

    auto system = Click(root, "诊断与重置");
    SetDiagnostics("arms\nValveBiped.Bip01_L_Driven_ulna\n\"{}\\");
    auto report = Click(system, "挂载状态");
    Require(report.find("\"arms\"") != report.npos &&
            report.find("Driven_ulna") != report.npos && report.find("{}") == report.npos,
            "diagnostics escaping");
    SetDiagnostics(nullptr);
    auto refreshed = Click(report, "刷新挂载状态", true);
    Require(refreshed.find("等待") != refreshed.npos, "refresh diagnostics");
    Click(system, "重新读取配置", true);
    auto s = GetSettings();
    Require(s.enabled && !s.spin && s.radius == 1.30f, "legacy radius preserved");
    Require(!s.quality && !s.layered, "render settings saved");
    Require(!s.dynamicOpacity && !s.tips && !s.infoTips && !s.digitalGlitch && s.scanlineStrength == 5,
            "interactive effects saved");
    Require(!s.particles && !s.scanlines && !s.scanWave && !s.panelReveal && s.particleDensity == 1.01f &&
            s.particleSize == .9f && s.particleSpeed == 1.5f && s.particleBrightness == .5f &&
            s.particleColor.r == 254 && s.particleColor.g == 245 && s.particleColor.b == 205 &&
            s.particleColor.a == 254, "effects saved in compatibility mode");
    for (const auto& layer : {s.overall, s.details, s.bars, s.outer})
        Require(layer.scale == 1.1f && layer.pos.x == .01f && layer.pos.y == -.1f && layer.pos.z == 1 &&
                layer.rot.x == -90 && layer.rot.y == 10 && layer.rot.z == -1, "layer saved");
    auto saved = ini.Read();
    Require(saved.find("digitalGlitch=0") != saved.npos && saved.find("scanlines=0") != saved.npos &&
            saved.find("scanlineMultiplier=5\r\n") != saved.npos && saved.find("scanWave=0") != saved.npos,
            "glitch and scan keys");
    Require(saved.find("dynamicOpacity=0") != saved.npos && saved.find("tips=0") != saved.npos &&
            saved.find("infoTips=0") != saved.npos && saved.find("particleResponse") == saved.npos &&
            saved.find("scanlineStrength") == saved.npos, "opacity, hints and retired keys");
    Require(saved.find("detailsScale=1.10") != saved.npos && saved.find("barsX=0.01") != saved.npos &&
            saved.find("outerRZ=-1") != saved.npos && saved.find("lowArc") == saved.npos,
            "layer keys");
    Require(!s.throwableIcons && !s.upgradeIcons, "icon options saved");
    Require(s.health.b == 245 && s.temp.a == 205 && s.pos.z == 1 && s.rot.y == 350, "pose saved");
    Require(s.text.r == 205 && s.text.a == 255, "auxiliary text color saved");
    Require(!s.ammo && !s.ammoEye && s.ammoScale == 1.1f &&
            s.ammoPos.y == -.1f && s.ammoRot.x == -90, "ammo saved");
    Require(!s.inspection && !s.toggle && s.key == VK_XBUTTON1 && s.teamKey == 'V' && !s.status &&
            !s.compass && s.checkPos.x == -.01f, "inspection saved");
    Click(Click(details, "详细信息位置与角度"), "恢复本页默认值", true);
    s = GetSettings();
    Require(s.details.pos.z == 0 && s.details.rot.y == 0 && s.details.scale == 1.1f &&
            !s.ammo && s.pos.z == 1 && s.rot.y == 350 && s.ammoPos.y == -.1f, "reset current page only");
    Click(Click(rendering, "血量与箭头"), "恢复本层默认值", true);
    auto overall = Click(rendering, "整体界面");
    Click(overall, "恢复渲染与立体模式", true);
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.bars.scale == 1 && s.bars.pos.y == 0 && s.bars.rot.x == 0 &&
            s.details.scale == 1.1f && s.outer.rot.x == -90 && s.ammoScale == 1.1f, "reset one layer");
    Require(s.quality && s.layered && s.enabled && s.overall.scale == 1.1f, "reset render options");
    Click(overall, "恢复整体界面默认值", true);
    s = GetSettings();
    Require(s.overall.scale == 1 && s.overall.pos.y == 0 && s.overall.rot.x == 0 &&
            s.outer.rot.x == -90 && s.details.scale == 1.1f, "isolate overall reset");
    Require(!s.particles && !s.scanlines && !s.scanWave && !s.panelReveal && s.particleDensity == 1.01f &&
            !s.dynamicOpacity && !s.digitalGlitch && s.particleColor.a == 254,
            "reset render page preserves effects");
    auto pose = Click(details, "详细信息位置与角度");
    Click(Click(pose, "位置 X"), "+ 1.00", true);
    Click(Click(pose, "角度 Y"), "+ 10", true);
    Click(details, "恢复本层默认值", true);
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.ammo && s.ammoEye && s.throwableIcons && s.upgradeIcons && s.details.scale == 1 &&
            s.details.pos.x == 0 && s.details.rot.y == 0 && s.outer.rot.x == -90, "reset details and switches");
    Require(s.ammoScale == 1.1f && s.ammoPos.y == -.1f && s.ammoRot.x == -90 &&
            s.radius == 1.30f && s.pos.z == 1 && s.rot.y == 350, "preserve legacy INI calibration");
    Click(effects, "恢复特效默认值", true);
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(EffectDefaults(s) && !s.spin && s.outer.rot.x == -90 && s.health.b == 245 && !s.tips && !s.infoTips,
            "restore effects and particle color only");
    Click(tipOptions, "恢复本页默认值", true);
    Require(GetSettings().tips && GetSettings().infoTips && !GetSettings().spin, "reset tips only");

    const std::string oldScans = "[Bracelet]\nscanlines=1\nscanlineStrength=9\nscanWave=0\nparticleResponse=0\n"
                                 "dynamicOpacity=0\nparticleColorR=168\nparticleColorG=232\nparticleColorB=255\nparticleColorA=255\n";
    ini.Write(oldScans);
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.scanlines && s.scanlineStrength == 10 && !s.scanWave && s.digitalGlitch && SameColor(s.particleColor, Rgba{}) &&
            !s.dynamicOpacity && ini.Read() == oldScans, "legacy scan settings preserved");
    Click(effects, "信息层故障干扰", true);
    auto scanOff = Click(scans, "全息扫描线", true);
    Click(Click(scanOff, "扫描线强度"), "+ 1倍", true);
    Click(scanOff, "恢复本页默认值", true);
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.scanlines && s.scanlineStrength == 10 && s.scanWave && !s.digitalGlitch &&
            !s.dynamicOpacity, "reset scan page only");
    ini.Write(oldScans + "scanlineMultiplier=18\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.scanlineStrength == 18 && s.particleColor.r == 168 && s.particleColor.g == 232,
            "explicit multiplier and chosen cyan override legacy defaults");
    ini.Write("inpect_bind=6\nscanlineMultiplier=15\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.key == VK_XBUTTON2 && s.teamKey == VK_XBUTTON1 && s.scanlineStrength == 15,
            "preserve existing MOUSE5 inspection and explicit scan strength");
    ini.Write("inpect_bind=69\nteam_bind=6\ninspection_toggle=0\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.key == 'E' && s.teamKey == VK_XBUTTON2 && !s.toggle, "preserve explicit legacy keys and mode");
    ini.Write("inpect_bind=69\nteam_bind=69\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.key == 'E' && s.teamKey == VK_XBUTTON1, "keep explicit inspect key on legacy key collision");
    ini.Write("team_bind=6\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.key == VK_XBUTTON1 && s.teamKey == VK_XBUTTON2, "keep team key when inspect is absent");
    ini.Write(oldScans + "particleColorA=245\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.particleColor.r == 168 && s.particleColor.g == 232 && s.particleColor.a == 245,
            "retain custom legacy color");

    ini.Write("particleDensity=20\nparticleSize=-1\nparticleSpeed=4\nparticleBrightness=-2\n"
              "particleColorR=999\nparticleColorA=-1\nscanlineMultiplier=33\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.scanlineStrength == 20 && s.particleDensity == 2 && s.particleSize == .5f && s.particleSpeed == 3 &&
            s.particleBrightness == 0 && s.particleColor.r == 255 && s.particleColor.a == 0,
            "effect limits");
    ini.Write("particleDensity=-1\nparticleSize=4\nparticleSpeed=-1\nparticleBrightness=3\nscanlineMultiplier=-1\n");
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(s.scanlineStrength == 0 && s.particleDensity == 0 && s.particleSize == 2 && s.particleSpeed == 0 &&
            s.particleBrightness == 2, "opposite effect limits");

    const std::string legacy = "[Bracelet]\r\nwristbandX = 125\r\nwristbandY=-30\nwristbandZ=nan\n"
              "wristbandR=inf\nColorR=999\nColorAG=-40\nlowArc=0.10\ncheckY=9.5xxx\n"
              "inpect_bind=999\nAmmoCountRX=-999\nAmmoCountS=-1\nAmmoCountY=0.65\n";
    ini.Write(legacy);
    Click(system, "重新读取配置", true);
    s = GetSettings();
    Require(EffectDefaults(s) && s.quality && s.layered && s.details.scale == 1 && s.bars.pos.x == 0 && s.outer.rot.x == 0 &&
            s.ammoPos.y == .65f && ini.Read() == legacy, "legacy INI preserved on load");
    Require(s.pos.x == 10 && s.pos.y == -10 && s.pos.z == 0 && s.radius == 1, "nonfinite/range");
    Require(s.health.r == 255 && s.temp.g == 0 && s.checkPos.y == 0,
            "invalid color or value");
    Require(s.key == VK_XBUTTON2 && s.ammoRot.x == -180 && s.ammoScale == 0, "bad key/angle/scale");
    auto confirm = Click(system, "恢复全部");
    Require(GetSettings().pos.x == 10, "no reset without confirmation");
    Click(confirm, "确认恢复", true);
    SetSettingsPath(ini.path.c_str());
    Require(GetSettings().pos.x == 0 && GetSettings().ammoScale == 1 &&
            ini.Read().find("lowArc") == std::string::npos, "reset persisted");

    std::atomic<bool> ok{true};
    std::thread reader([&]() {
        for (int i = 0; i < 20000; ++i) {
            auto snapshot = GetSettings();
            if (snapshot.details.scale != 1 && snapshot.details.scale != 1.01f) ok = false;
        }
    });
    try {
        for (int i = 0; i < 8; ++i) Click(scale, i % 2 ? "- 0.01" : "+ 0.01", true);
    } catch (...) {
        reader.join();
        throw;
    }
    reader.join();
    Require(ok && GetSettings().details.scale == 1, "threaded snapshots");
}

} // namespace

int main() {
    try {
        Test();
        TestClassicColors();
        TestBoneOffsets();
        TestInspectMotion();
        TestUpdates();
        TestLanguageAndTipDuration();
        std::puts("PASS: bilingual L4N menus, settings, diagnostics, duration and update confirmations");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
