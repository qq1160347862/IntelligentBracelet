#include "settings.h"
#include "version.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace ib {
namespace {

// Never hold the render thread's lock across the menu's disk I/O.
std::mutex stateLock, menuLock;
Settings current;
char diagnostics[256]{};
void (*refreshDiagnostics)()=nullptr;
UpdateProvider updateProvider = nullptr;
std::wstring ini;
Caption warning{"", ""};

enum Page { Root, Style, Health, Temp, TextColor, Inspect, CheckPose, InspectMotion, TipOptions,
            Rendering, Overall, OverallAngles, Details, DetailPose, Bars, BarAngles, Outer, OuterAngles,
            Effects, ScanOptions, ParticleOptions, ParticleColor,
            Bindings, Keys, TeamKeys, System, Report, Confirm, Updates, Edit, Languages, IniOnly };
constexpr Caption titles[] = {
    {"智能手环 IntelligentBracelet", "IntelligentBracelet"},
    {"外观与颜色", "Appearance & Colors"}, {"生命颜色", "Health Color"},
    {"临时生命颜色", "Temp Health Color"}, {"辅助文字颜色", "Secondary Text Color"},
    {"检视设置", "Inspection"}, {"检视位置", "Inspection Position"},
    {"检视晃动", "Inspection Motion"}, {"动态提示", "Notifications"},
    {"渲染与分层", "Rendering & Layers"}, {"整体界面", "Entire UI"},
    {"整体界面角度", "UI Rotation"}, {"详细信息", "Details"},
    {"详细信息位置与角度", "Details Position & Rotation"}, {"血量与箭头", "Health & Arrows"},
    {"血量与箭头角度", "Health & Arrow Rotation"}, {"内圈刻度与指南针", "Inner Dial & Compass"},
    {"内圈刻度与指南针角度", "Dial & Compass Rotation"}, {"全息特效", "Holographic Effects"},
    {"扫描设置", "Scan Settings"}, {"粒子设置", "Particle Settings"}, {"粒子颜色", "Particle Color"},
    {"编辑按钮", "Key Bindings"}, {"检视按键", "Inspect Key"}, {"队友界面切换键", "Squad Panel Key"},
    {"诊断与重置", "Diagnostics & Reset"}, {"挂载状态", "Attachment Status"},
    {"恢复全部默认设置", "Reset All Settings"}, {"版本与更新", "Version & Updates"},
    {"微调", "Adjust"}, {"语言 / Language", "Language / 语言"}
};
static_assert(std::size(titles) == IniOnly);

Page LayerSubpage(Page page) {
    switch (page) {
    case Overall: return OverallAngles;
    case Details: return DetailPose;
    case Bars: return BarAngles;
    case Outer: return OuterAngles;
    default: return Root;
    }
}

// L4N refreshes the HUD only on a menu callback. A key event stages a
// candidate; only an explicit confirmation on that page can change the INI.
std::atomic<ULONGLONG> captureUntil{0};
Page capturePage = Root;
int candidate = 0;

std::string KeyLabel(int vk, bool english) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
    if (vk == VK_LBUTTON) return "MOUSE1";
    if (vk == VK_RBUTTON) return "MOUSE2";
    if (vk >= VK_MBUTTON && vk <= VK_XBUTTON2) return "MOUSE" + std::to_string(vk-1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "NUMPAD" + std::to_string(vk-VK_NUMPAD0);
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk-VK_F1+1);
    if (vk == VK_OEM_5) return "Backslash";
    // Windows returns key names in the active keyboard layout's language.
    if (english) {
        switch (vk) {
        case VK_SPACE: return "Space";
        case VK_SHIFT: return "Shift";
        case VK_LSHIFT: return "Left Shift";
        case VK_RSHIFT: return "Right Shift";
        case VK_MENU: return "Alt";
        case VK_LMENU: return "Left Alt";
        case VK_RMENU: return "Right Alt";
        case VK_CONTROL: return "Ctrl";
        case VK_LCONTROL: return "Left Ctrl";
        case VK_RCONTROL: return "Right Ctrl";
        case VK_RETURN: return "Enter";
        case VK_TAB: return "Tab";
        case VK_CAPITAL: return "Caps Lock";
        case VK_BACK: return "Backspace";
        case VK_LEFT: return "Left";
        case VK_RIGHT: return "Right";
        case VK_UP: return "Up";
        case VK_DOWN: return "Down";
        case VK_INSERT: return "Insert";
        case VK_DELETE: return "Delete";
        case VK_HOME: return "Home";
        case VK_END: return "End";
        case VK_PRIOR: return "Page Up";
        case VK_NEXT: return "Page Down";
        }
    }
    const auto code = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
    const auto scan = LONG(((code & 255u) << 16) | (code > 255 ? 1u << 24 : 0u));
    wchar_t name[32]{};
    char label[96]{};
    if (code && GetKeyNameTextW(scan, name, 32) &&
        WideCharToMultiByte(CP_UTF8, 0, name, -1, label, sizeof label, nullptr, nullptr) &&
        std::string_view(label).find_first_of("\"\\{}\n\r") == std::string_view::npos &&
        (!english || std::all_of(label, label + sizeof label, [](unsigned char c) { return c < 128; })))
        return label;
    return "VK " + std::to_string(vk);
}

void SeparateKeys(Settings& s) {
    // Hold on to the user's inspection key if the other key was unspecified.
    if (s.teamKey == s.key) s.teamKey = s.key == VK_XBUTTON1 ? VK_XBUTTON2 : VK_XBUTTON1;
}

enum Kind { Switch, Pipeline, Mode, LagMode, BoneMode, KeyCode, Channel, Angle, SignedAngle, Shift, Scale,
            Intensity, ParticleScale, Speed, ScanMultiplier, LagSeconds, TipSeconds, LanguageChoice };
struct Limits { float low, high, steps[3]; int decimals; };
constexpr Limits limits[] = {
    {0, 1, {}, 0}, {0, 1, {}, 0}, {0, 1, {}, 0}, {0, 2, {}, 0}, {0, 2, {}, 0}, {1, 254, {}, 0},
    {0, 255, {1, 10, 50}, 0},
    {0, 360, {1, 10, 90}, 0}, {-180, 180, {1, 10, 90}, 0},
    {-10, 10, {.01f, .1f, 1}, 2}, {0, 10, {.01f, .1f, 1}, 2},
    {0, 2, {.01f, .1f, .5f}, 2}, {.5f, 2, {.01f, .1f, .5f}, 2}, {0, 3, {.01f, .1f, .5f}, 2},
    {0, 20, {1, 5, 10}, 0}, {0, .50f, {.01f, .05f, .10f}, 2},
    {5, 120, {1, 5, 30}, 0}, {0, 2, {}, 0}
};
static_assert(std::size(limits) == LanguageChoice + 1);

// The same bindings define the INI spelling, menu grouping, range and precision.
struct Field {
    Page page;
    Kind kind;
    const char* key;
    Caption label;
    float (*read)(const Settings&);
    void (*write)(Settings&, float);

    bool assign(Settings& s, float v) const {
        const auto& lim = limits[kind];
        if (!std::isfinite(v) || (kind == KeyCode && (v < 1 || v > 254))) return false;
        if ((kind == LagMode || kind == BoneMode || kind == LanguageChoice) &&
            (v < lim.low || v > lim.high || v != std::round(v))) return false;
        v = std::clamp(v, lim.low, lim.high);
        write(s, lim.decimals ? std::round(v * 100) / 100 : std::round(v));
        return true;
    }
};
#define BIND(page, kind, key, label, member) \
    {page, kind, #key, label, [](const Settings& s) { return static_cast<float>(s.member); }, \
        [](Settings& s, float n) { s.member = static_cast<decltype(s.member)>(n); }}
#define BIND_LAYER(page, position, angles, zh, en, layer) \
    BIND(page, Scale, layer##Scale, Caption(zh "缩放", en " scale"), layer.scale), \
    BIND(position, Shift, layer##X, Caption(zh "位置 X", en " position X"), layer.pos.x), \
    BIND(position, Shift, layer##Y, Caption(zh "位置 Y", en " position Y"), layer.pos.y), \
    BIND(position, Shift, layer##Z, Caption(zh "位置 Z", en " position Z"), layer.pos.z), \
    BIND(angles, SignedAngle, layer##RX, Caption(zh "角度 X", en " rotation X"), layer.rot.x), \
    BIND(angles, SignedAngle, layer##RY, Caption(zh "角度 Y", en " rotation Y"), layer.rot.y), \
    BIND(angles, SignedAngle, layer##RZ, Caption(zh "角度 Z", en " rotation Z"), layer.rot.z)
constexpr Caption hidden{"", ""};
constexpr Field fields[] = {
    BIND(Root, Switch, wristband_enabled, Caption("启用手环", "Enable bracelet"), enabled),
    BIND(Rendering, Pipeline, quality, Caption("渲染模式", "Renderer"), quality),
    BIND(Rendering, Switch, layered, Caption("立体模式", "Layer depth"), layered),
    BIND_LAYER(Overall, Overall, OverallAngles, "整体界面", "UI", overall),
    // L4N has seven rows per page. Keep all four switches directly on Details.
    BIND_LAYER(Details, DetailPose, DetailPose, "详细信息", "Details", details),
    BIND_LAYER(Bars, Bars, BarAngles, "血量与箭头", "Health & arrows", bars),
    BIND_LAYER(Outer, Outer, OuterAngles, "内圈刻度与指南针", "Dial & compass", outer),
    BIND(Effects, Switch, particles, Caption("粒子场", "Particle field"), particles),
    BIND(ScanOptions, Switch, scanlines, Caption("全息扫描线", "Holographic scanlines"), scanlines),
    BIND(ScanOptions, ScanMultiplier, scanlineMultiplier, Caption("扫描线强度", "Scanline strength"), scanlineStrength),
    BIND(ScanOptions, Switch, scanWave, Caption("扫描波", "Scan wave"), scanWave),
    BIND(Effects, Switch, panelReveal, Caption("检视分层展开", "Layer reveal on inspect"), panelReveal),
    BIND(Effects, Switch, dynamicOpacity, Caption("动态透明度", "Dynamic opacity"), dynamicOpacity),
    BIND(Effects, Switch, digitalGlitch, Caption("信息层故障干扰", "Details glitch"), digitalGlitch),
    BIND(ParticleOptions, Intensity, particleDensity, Caption("粒子密度", "Particle density"), particleDensity),
    BIND(ParticleOptions, ParticleScale, particleSize, Caption("粒子大小", "Particle size"), particleSize),
    BIND(ParticleOptions, Speed, particleSpeed, Caption("粒子速度", "Particle speed"), particleSpeed),
    BIND(ParticleOptions, Intensity, particleBrightness, Caption("粒子亮度", "Particle brightness"), particleBrightness),
    BIND(ParticleColor, Channel, particleColorR, Caption("粒子 红", "Particle red"), particleColor.r),
    BIND(ParticleColor, Channel, particleColorG, Caption("粒子 绿", "Particle green"), particleColor.g),
    BIND(ParticleColor, Channel, particleColorB, Caption("粒子 蓝", "Particle blue"), particleColor.b),
    BIND(ParticleColor, Channel, particleColorA, Caption("粒子 不透明度", "Particle opacity"), particleColor.a),
    BIND(TipOptions, Switch, tips, Caption("启用提示框", "Enable notifications"), tips),
    BIND(TipOptions, Switch, infoTips, Caption("空闲小贴士", "Idle hints"), infoTips),
    BIND(Style, Switch, spin, Caption("自动旋转", "Auto-rotate"), spin),
    // Preserve existing calibrations when saving unrelated menu changes.
    BIND(IniOnly, Scale, wristbandR, hidden, radius),
    BIND(IniOnly, Shift, wristbandX, hidden, pos.x),
    BIND(IniOnly, Shift, wristbandY, hidden, pos.y),
    BIND(IniOnly, Shift, wristbandZ, hidden, pos.z),
    BIND(IniOnly, Angle, wristbandRX, hidden, rot.x),
    BIND(IniOnly, Angle, wristbandRY, hidden, rot.y),
    BIND(IniOnly, Angle, wristbandRZ, hidden, rot.z),
    BIND(Health, Channel, ColorR, Caption("生命 红", "Health red"), health.r),
    BIND(Health, Channel, ColorG, Caption("生命 绿", "Health green"), health.g),
    BIND(Health, Channel, ColorB, Caption("生命 蓝", "Health blue"), health.b),
    BIND(Health, Channel, ColorA, Caption("生命 不透明度", "Health opacity"), health.a),
    BIND(Temp, Channel, ColorAR, Caption("临时生命 红", "Temp health red"), temp.r),
    BIND(Temp, Channel, ColorAG, Caption("临时生命 绿", "Temp health green"), temp.g),
    BIND(Temp, Channel, ColorAB, Caption("临时生命 蓝", "Temp health blue"), temp.b),
    BIND(Temp, Channel, ColorAA, Caption("临时生命 不透明度", "Temp health opacity"), temp.a),
    BIND(TextColor, Channel, ColorTR, Caption("辅助文字 红", "Text red"), text.r),
    BIND(TextColor, Channel, ColorTG, Caption("辅助文字 绿", "Text green"), text.g),
    BIND(TextColor, Channel, ColorTB, Caption("辅助文字 蓝", "Text blue"), text.b),
    BIND(TextColor, Channel, ColorTA, Caption("辅助文字 不透明度", "Text opacity"), text.a),
    BIND(Details, Switch, AmmoCount_enable, Caption("显示弹药", "Show ammo"), ammo),
    BIND(Details, Switch, AmmoCountEye, Caption("跟随视角", "Follow view"), ammoEye),
    BIND(IniOnly, Scale, AmmoCountS, hidden, ammoScale),
    BIND(Details, Switch, throwable_icons, Caption("投掷物类型图标", "Throwable type icons"), throwableIcons),
    BIND(Details, Switch, upgraded_ammo_icons, Caption("特殊弹药图标", "Special ammo icons"), upgradeIcons),
    BIND(IniOnly, Shift, AmmoCountX, hidden, ammoPos.x),
    BIND(IniOnly, Shift, AmmoCountY, hidden, ammoPos.y),
    BIND(IniOnly, Shift, AmmoCountZ, hidden, ammoPos.z),
    BIND(IniOnly, SignedAngle, AmmoCountRX, hidden, ammoRot.x),
    BIND(IniOnly, SignedAngle, AmmoCountRY, hidden, ammoRot.y),
    BIND(IniOnly, SignedAngle, AmmoCountRZ, hidden, ammoRot.z),
    BIND(Inspect, Switch, Inspection, Caption("启用检视", "Enable inspection"), inspection),
    BIND(Inspect, Mode, inspection_toggle, Caption("触发方式", "Activation"), toggle),
    BIND(Inspect, Switch, status_enable, Caption("显示生命状态", "Show health"), status),
    BIND(Inspect, Switch, compass_enable, Caption("显示罗盘", "Show compass"), compass),
    BIND(CheckPose, Shift, checkX, Caption("检视位置 X", "Inspect position X"), checkPos.x),
    BIND(CheckPose, Shift, checkY, Caption("检视位置 Y", "Inspect position Y"), checkPos.y),
    BIND(CheckPose, Shift, checkZ, Caption("检视位置 Z", "Inspect position Z"), checkPos.z),
    BIND(CheckPose, BoneMode, boneOffsetMode, Caption("骨距算法", "Bone offsets"), boneOffsetMode),
    BIND(InspectMotion, Switch, inspectBob, Caption("走动晃动", "Walk bob"), inspectBob),
    BIND(InspectMotion, LagMode, viewLag, Caption("随视角滞后时间", "View lag"), viewLag),
    BIND(InspectMotion, LagSeconds, viewLagTime, Caption("自定义滞后时间", "Custom lag"), viewLagTime),
    // Key fields own their capture pages. Only Bindings lists these actions.
    BIND(Keys, KeyCode, inpect_bind, titles[Keys], key),
    BIND(TeamKeys, KeyCode, team_bind, titles[TeamKeys], teamKey),
    BIND(Updates, Switch, autoCheckUpdates, Caption("启动时自动检查", "Check on startup"), autoCheckUpdates),
    BIND(Updates, TipSeconds, updateTipSeconds, Caption("更新提示时长", "Update tip duration"), updateTipSeconds),
    BIND(IniOnly, LanguageChoice, language, hidden, language),
};
#undef BIND_LAYER
#undef BIND

std::string Number(float n, Kind kind) {
    char buf[24];
    auto r = std::to_chars(buf, buf + sizeof buf, n == 0 ? 0.f : n,
                           std::chars_format::fixed, limits[kind].decimals);
    return {buf, r.ptr};
}

std::string DisplayNumber(float n, Kind kind, bool english) {
    auto value = Number(n, kind);
    if (kind == ScanMultiplier) value += english ? "x" : "倍";
    if (kind == LagSeconds || kind == TipSeconds) value += english ? " s" : " 秒";
    return value;
}

bool Save(const Settings& s) {
    if (ini.empty()) return false;
    std::string body = "[Bracelet]\r\n";
    for (const auto& f : fields)
        body.append(f.key).append("=").append(Number(f.read(s), f.kind)).append("\r\n");
    auto temp = ini + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool complete = WriteFile(file, body.data(), static_cast<DWORD>(body.size()),
                              &written, nullptr) && written == body.size();
    CloseHandle(file);
    if (complete && MoveFileExW(temp.c_str(), ini.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(temp.c_str());
    return false;
}

std::string_view Trim(std::string_view s) {
    constexpr auto space = " \r\t";
    auto i = s.find_first_not_of(space);
    return i == s.npos ? std::string_view{} : s.substr(i, s.find_last_not_of(space) - i + 1);
}

bool Load(Settings& s) {
    if (ini.empty()) return false;
    HANDLE file = CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND && Save(s);
    std::string data(65537, '\0');
    DWORD bytes = 0;
    bool ok = ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &bytes, nullptr);
    CloseHandle(file);
    if (!ok || bytes == data.size()) return false;
    // Classic colors always used unprefixed keys. Ignore old theme overrides.
    bool legacy = true, hasInspectKey = false;
    bool forceLegacyOffsets = false, hasBoneMode = false;
    std::string_view rest(data.data(), bytes);
    while (!rest.empty()) {
        const auto end = rest.find('\n');
        auto line = rest.substr(0, end);
        rest.remove_prefix(end == rest.npos ? rest.size() : end + 1);
        const auto split = line.find('=');
        if (split == line.npos) continue;
        auto key = Trim(line.substr(0, split)), val = Trim(line.substr(split + 1));
        if (val.empty()) continue;
        float n = 0;
        auto parsed = std::from_chars(val.data(), val.data() + val.size(), n);
        if (parsed.ec != std::errc{} || parsed.ptr != val.data() + val.size()) continue;
        if (key == "legacyBoneOffsets") {
            forceLegacyOffsets = n == 1;
            continue;
        }
        for (const auto& f : fields) {
            if (key != f.key) continue;
            const bool assigned = f.assign(s, n);
            if (f.kind == BoneMode && assigned) hasBoneMode = true;
            if (f.kind == ScanMultiplier) legacy = false;
            if (f.page == Keys && n >= 1 && n <= 254) hasInspectKey = true;
            break;
        }
    }
    // Preserve an explicit 1.5.2 opt-out. The old default now selects Auto.
    if (!hasBoneMode && forceLegacyOffsets) s.boneOffsetMode = BoneOffsets::Legacy;
    // A partial INI can have a custom team key but no inspection key.
    if (!hasInspectKey && s.key == s.teamKey) s.key = Settings{}.teamKey;
    // Older builds wrote every default on first run. Upgrade only the old
    // stock palette, leaving custom colors and the user's file intact.
    const auto& color = s.particleColor;
    if (legacy && color.r == 168 && color.g == 232 && color.b == 255 && color.a == 255)
        s.particleColor = Rgba{};
    return true;
}

void Publish(const Settings& s) {
    std::lock_guard lock(stateLock);
    current = s;
    SetPreferredLanguage(s.language);
}

void Reload() {
    Settings s;
    bool ok = Load(s);
    SeparateKeys(s);
    warning = ok ? hidden : Caption("（配置读写失败）", " (Config I/O failed)");
    if (ok) Publish(s);
}

// L4N passes user_data unchanged. Encode only small, validated choices so that
// a previous page can still be used after returning from a nested page.
enum Op { Open, Refresh, Flip, Listen, ApplyKey, ResetKeys, ReadIni, Reset, RestorePage, RestoreRendering, Restore,
          CheckUpdate, AskInstall, AskRollback, ApplyUpdate, Step, ChooseLanguage = Step + 6 };
const char* __cdecl Select(void* data);

// A cached L4N page can outlive the package it displayed. Each confirmation
// is single-use, bound to one menu visit and one provider snapshot.
struct UpdatePrompt {
    UpdateAction action = UpdateAction::Query;
    std::uint64_t generation = 0;
    ULONGLONG deadline = 0;
};
UpdatePrompt prompt;
unsigned promptId = 0;

UpdateMenuState ReadUpdate(UpdateAction action = UpdateAction::Query, std::uint64_t generation = 0) {
    if (!updateProvider) return {};
    try {
        return updateProvider(action, generation);
    } catch (...) {
        return {EnglishActive() ? "Update failed. Check again." : "更新失败，请重新检查", {}};
    }
}

std::string UpdateLabel(std::string label) {
    // Keep each provider string inside one quoted KeyValues row.
    if (label.size() > 96) {
        size_t n = 96;
        while (n && (label[n] & 0xc0) == 0x80) --n;
        label.resize(n);
    }
    for (auto& c : label)
        if (static_cast<unsigned char>(c) < 32 || c == '"' || c == '\\' || c == '{' || c == '}') c = ' ';
    return label;
}

const char* Build(Page page, const Settings& s, bool refresh, size_t index = 0,
                  const UpdateMenuState* result = nullptr) {
    thread_local std::string text;
    const bool english = IsEnglish(s.language);
    auto tr = [english](const char* zh, const char* en) { return english ? en : zh; };
    std::string heading = titles[page].get(english);
    if (page == Effects) heading += tr("（仅质量模式）", " (Quality only)");
    bool recording = capturePage == page && RecordingMenuKey();
    if (page == Keys || page == TeamKeys) {
        heading += "   " + KeyLabel(page == Keys ? s.key : s.teamKey, english);
        if (recording) heading += tr("  请按新键（10 秒）", "  Press a key (10 s)");
    }
    if (page == Edit) {
        const auto& f = fields[index];
        heading = std::string(f.label.get(english)) + "   " + DisplayNumber(f.read(s), f.kind, english);
    }
    text = "\"" + heading + warning.get(english) + "\" {\n";
    if (refresh) text += "  \"_refresh\" \"1\"\n";
    auto item = [&](const std::string& label, Page dest, int op = Open, size_t id = 0) {
        auto token = static_cast<unsigned>((id << 16) | (op << 8) | (dest + 1));
        char row[96];
        std::snprintf(row, sizeof row, "\" { \"callback\" \"0x%p\" \"user_data\" \"0x%X\" }\n",
                      reinterpret_cast<void*>(&Select), token);
        text += "  \"" + label + row;
    };
    auto sub = [&](Page dest) { item(titles[dest].get(english), dest); };
    for (size_t i = 0; i < std::size(fields); ++i) {
        const auto& f = fields[i];
        if (f.kind == KeyCode) {
            if (page == Bindings)
                item(std::string(f.label.get(english)) + "   " + KeyLabel(static_cast<int>(f.read(s)), english), f.page);
            continue;
        }
        if (page != f.page || (page == Updates && prompt.deadline)) continue;
        std::string label(f.label.get(english));
        if (f.kind == Switch) item(label + (f.read(s) ? tr("   开", "   On") : tr("   关", "   Off")), page, Flip, i);
        else if (f.kind == Pipeline)
            item(label + (s.quality ? tr("   质量", "   Quality") : tr("   兼容", "   Compatibility")), page, Flip, i);
        else if (f.kind == Mode)
            item(label + (s.toggle ? tr("   点按切换", "   Tap to toggle") : tr("   按住 0.4 秒", "   Hold 0.4 s")), page, Flip, i);
        else if (f.kind == LagMode)
            item(label + (s.viewLag == ViewLag::Sync ? tr("   同步 L4N", "   Sync with L4N") :
                          s.viewLag == ViewLag::Custom ? tr("   自定义", "   Custom") : tr("   关闭", "   Off")), page, Flip, i);
        else if (f.kind == BoneMode)
            item(label + (s.boneOffsetMode == BoneOffsets::Legacy ? tr("   强制旧版", "   Force legacy") :
                          s.boneOffsetMode == BoneOffsets::Runtime ? tr("   强制新版", "   Force runtime") : tr("   自动选择", "   Auto")), page, Flip, i);
        else if (f.kind == LagSeconds) {
            if (s.viewLag == ViewLag::Custom)
                item(label + "   " + DisplayNumber(f.read(s), f.kind, english), Edit, Open, i);
        }
        // L4N restores the saved parent verbatim on Back. Keep the current
        // duration on the editor itself, just like other numeric settings.
        else item(label, Edit, Open, i);
    }
    switch (page) {
    case Root:
        sub(Rendering); sub(Style); sub(Inspect); sub(Bindings);
        // Replace the root in place, so Back cannot resurrect an old-language
        // copy of the bracelet menu after the player makes a selection.
        item(titles[Languages].get(english), Languages, Refresh);
        sub(System);
        break;
    case Rendering: sub(Overall); sub(Details); sub(Bars); sub(Outer); sub(Effects); break;
    case Effects: sub(ScanOptions); sub(ParticleOptions); break;
    case ParticleOptions: sub(ParticleColor); break;
    case Style: sub(Health); sub(Temp); sub(TextColor); sub(TipOptions); break;
    case Inspect: sub(CheckPose); sub(InspectMotion); break;
    case Bindings: item(tr("恢复默认按键和触发方式", "Reset keys and activation"), Bindings, ResetKeys); break;
    case Keys:
    case TeamKeys: {
        if (recording) {
            item(tr("按下新键后选此项保存（同键交换）", "Save key (swap if in use)"), page, ApplyKey);
            item(tr("取消录入（Esc）", "Cancel (Esc)"), page, Refresh);
        } else {
            item(tr("录入新按键", "Bind new key"), page, Listen);
            item(tr("恢复此项默认值", "Reset to default"), page, Restore);
        }
        break;
    }
    case System:
        sub(Report);
        item(tr("重新读取配置", "Reload settings"), System, ReadIni);
        sub(Confirm);
        sub(Updates);
        break;
    case Languages: {
        auto choice = [&](Language mode, const char* label) {
            item(std::string(label) + (s.language == mode ? "   [*]" : ""), Languages, ChooseLanguage, size_t(mode));
        };
        choice(Language::Auto, tr("跟随游戏", "Match game"));
        choice(Language::Chinese, "中文");
        choice(Language::English, "English");
        item(tr("取消", "Cancel"), Root, Refresh);
        break;
    }
    case Updates: {
        auto update = result ? *result : ReadUpdate();
        auto available = update.available.empty() ? tr("暂无", "None") : UpdateLabel(update.available);
        if (prompt.deadline) {
            auto label = prompt.action == UpdateAction::Install ? tr("确认安装 ", "Confirm install ") + available
                                                               : tr("确认回滚上一版", "Confirm rollback");
            item(tr("取消", "Cancel"), Updates, Refresh);
            item(label + tr("（手动重启游戏后生效）", " (restart game manually)"), Updates, ApplyUpdate, promptId);
            break;
        }
        item(std::string(tr("当前版本   ", "Current version   ")) + kVersion + "  #" + std::to_string(kBuild), Updates, Refresh);
        item(tr("状态   ", "Status   ") + UpdateLabel(update.status), Updates, Refresh);
        // Combine the version and install action only when both actions need a row.
        const bool offered = update.canInstall && !update.available.empty();
        const bool compact = offered && update.canRollback;
        if (!compact) item(tr("可用版本   ", "Available version   ") + available, Updates, Refresh);
        item(tr("检查更新", "Check for updates"), Updates, CheckUpdate);
        if (compact) item(tr("安装更新   可用版本   ", "Install update   ") + available, Updates, AskInstall);
        else if (offered) item(tr("安装更新（重启游戏后生效）", "Install update (restart required)"), Updates, AskInstall);
        if (update.canRollback) item(tr("回滚上一版", "Roll back to previous version"), Updates, AskRollback);
        break;
    }
    case Report: {
        if (refreshDiagnostics) refreshDiagnostics();
        std::string info;
        { std::lock_guard lock(stateLock); info = diagnostics; }
        item(tr("刷新挂载状态", "Refresh attachment status"), Report, Refresh);
        if (info.empty()) item(tr("等待第一人称模型", "Waiting for viewmodel"), Report, Refresh);
        size_t pos = 0;
        for (int line = 1; line <= 6 && pos < info.size(); ++line) {
            size_t n = std::min<size_t>(36, info.find('\n', pos) - pos);
            // L4N supplies the row number when it displays the menu.
            item(info.substr(pos, n), Report, Refresh);
            pos += n;
            if (pos < info.size() && info[pos] == '\n') ++pos;
        }
        break;
    }
    case Confirm:
        item(refresh ? tr("已恢复默认设置", "Defaults restored") : tr("确认恢复所有手环设置", "Confirm reset of all settings"),
             Confirm, refresh ? Refresh : Reset);
        break;
    case Edit: {
        const auto& f = fields[index];
        for (int i = 0; i < 6; ++i) {
            auto delta = DisplayNumber(limits[f.kind].steps[i / 2], f.kind, english);
            item(DisplayNumber(f.read(s), f.kind, english) + (i % 2 ? "    + " : "    - ") + delta, Edit, Step + i, index);
        }
        item(tr("恢复此项默认值", "Reset to default"), Edit, Restore, index);
        break;
    }
    default: break;
    }
    if (auto child = LayerSubpage(page); child != Root) {
        sub(child);
        item(page == Overall ? tr("恢复整体界面默认值", "Reset entire UI") : tr("恢复本层默认值", "Reset layer"),
             page, RestorePage);
        // The parent is full (seven L4N rows). Keep both reset scopes independent.
        if (page == Overall) item(tr("恢复渲染与立体模式", "Reset renderer and depth"), Overall, RestoreRendering);
    } else if (page == Effects)
        item(tr("恢复特效默认值", "Reset effects"), page, RestorePage);
    else if (page >= Style && page <= ParticleColor && page != Rendering)
        item(tr("恢复本页默认值", "Reset this page"), page, RestorePage);
    text += "}\n";
    return text.c_str();
}

const char* __cdecl Select(void* data) {
    std::lock_guard lock(menuLock);
    auto token = reinterpret_cast<std::uintptr_t>(data);
    unsigned p = (token & 255u), op = (token >> 8) & 255u;
    size_t i = token >> 16;
    if (!p || p > Languages + 1) return nullptr;
    Page page = static_cast<Page>(p - 1);
    auto previous = std::exchange(prompt, UpdatePrompt{});
    if (page == Updates && op >= CheckUpdate && op <= ApplyUpdate) {
        CancelMenuKey();
        auto update = ReadUpdate(op == CheckUpdate ? UpdateAction::Check : UpdateAction::Query);
        const bool install = op == AskInstall || (op == ApplyUpdate && previous.action == UpdateAction::Install);
        const bool allowed = install ? update.canInstall && !update.available.empty() : update.canRollback;
        if (op == ApplyUpdate) {
            if (allowed && previous.deadline > GetTickCount64() && i == promptId &&
                previous.generation == update.generation)
                update = ReadUpdate(previous.action, previous.generation);
            else update.status = EnglishActive() ? "Confirmation expired. Try again." : "确认已失效，请重新选择";
        } else if (op != CheckUpdate && allowed && promptId < UINT16_MAX) {
            ++promptId;
            prompt = {install ? UpdateAction::Install : UpdateAction::Rollback,
                      update.generation, GetTickCount64() + 30000};
        }
        return Build(Updates, GetSettings(), true, 0, &update);
    }
    if (i >= std::size(fields)) return nullptr;
    const auto& f = fields[i];
    if (page == Edit && (f.kind <= KeyCode || f.page == IniOnly)) return nullptr;
    Settings s = GetSettings();
    const bool keyPage = page == Keys || page == TeamKeys;
    const int recorded = page == capturePage && RecordingMenuKey() ? candidate : 0;
    CancelMenuKey();
    if (op == Open || op == Refresh) return Build(page, s, op == Refresh, i);
    if (op == Listen && keyPage) {
        capturePage = page;
        candidate = 0;
        captureUntil = GetTickCount64() + 10000;
        return Build(page, s, true);
    }
    if (op == ReadIni && page == System) {
        Reload();
        return Build(System, GetSettings(), true);
    }
    if (op == Flip && page == f.page && f.kind <= Mode) f.write(s, 1 - f.read(s));
    else if (op == Flip && page == f.page && f.kind == LagMode) {
        s.viewLag = s.viewLag == ViewLag::Sync ? ViewLag::Custom :
                    s.viewLag == ViewLag::Custom ? ViewLag::Off : ViewLag::Sync;
    }
    else if (op == Flip && page == f.page && f.kind == BoneMode)
        s.boneOffsetMode = s.boneOffsetMode == BoneOffsets::Auto ? BoneOffsets::Legacy :
                           s.boneOffsetMode == BoneOffsets::Legacy ? BoneOffsets::Runtime : BoneOffsets::Auto;
    else if (op == ChooseLanguage && page == Languages && i <= static_cast<size_t>(Language::English))
        s.language = static_cast<Language>(i);
    else if (op == ResetKeys && page == Bindings) {
        const Settings defaults;
        s.key = defaults.key;
        s.teamKey = defaults.teamKey;
        s.toggle = defaults.toggle;
    }
    else if ((op == ApplyKey || op == Restore) && keyPage) {
        int& target = page == Keys ? s.key : s.teamKey;
        int& other = page == Keys ? s.teamKey : s.key;
        const int value = op == ApplyKey ? recorded : (page == Keys ? Settings{}.key : Settings{}.teamKey);
        if (!value) return Build(page, s, true);
        if (other == value) other = target;
        target = value;
    }
    else if (op == RestoreRendering && page == Overall) {
        s.quality = Settings{}.quality;
        s.layered = Settings{}.layered;
    }
    else if (op == Reset && page == Confirm) s = Settings{};
    else if (op == RestorePage && page >= Style && page <= ParticleColor) {
        Settings defaults;
        const Page child = LayerSubpage(page);
        for (const auto& entry : fields)
            if (entry.page == page || (child != Root && entry.page == child) ||
                (page == Effects && entry.page >= ScanOptions && entry.page <= ParticleColor))
                entry.write(s, entry.read(defaults));
    } else if (op == Restore && page == Edit) {
        f.write(s, f.read(Settings{}));
    } else if (page == Edit && op >= Step && op < Step + 6) {
        const auto& lim = limits[f.kind];
        auto choice = op - Step;
        auto n = f.read(s) + lim.steps[choice / 2] * (choice % 2 ? 1 : -1);
        if (f.kind == Angle || f.kind == SignedAngle) {
            if (n > lim.high) n -= 360;
            if (n < lim.low) n += 360;
        }
        f.assign(s, n);
    } else return nullptr;
    SeparateKeys(s);
    Publish(s);
    warning = Save(s) ? hidden : Caption("（未保存）", " (Not saved)");
    return Build(op == ChooseLanguage ? Root : page, s, true, i);
}

} // namespace

void SetSettingsPath(const wchar_t* fullIniPath) {
    std::lock_guard lock(menuLock);
    prompt = {};
    CancelMenuKey();
    ini = fullIniPath ? fullIniPath : L"";
    Reload();
}

Settings GetSettings() {
    std::lock_guard lock(stateLock);
    return current;
}

const char* Menu(bool title) {
    if (title) return titles[Root].get(EnglishActive());
    std::lock_guard lock(menuLock);
    prompt = {};
    CancelMenuKey();
    return Build(Root, GetSettings(), true);
}

bool RecordingMenuKey() {
    const auto deadline = captureUntil.load();
    return deadline && GetTickCount64() < deadline;
}

void CancelMenuKey() { captureUntil = 0; }

bool RecordMenuKey(int vk) {
    if (!RecordingMenuKey() || vk <= 0 || vk >= 255) return false;
    std::lock_guard lock(menuLock);
    if (!RecordingMenuKey()) return false;
    if (vk == VK_ESCAPE) CancelMenuKey();
    else if (candidate) return false; // Forward the next press to L4N for confirmation.
    else candidate = vk;
    return true;
}

void SetDiagnostics(const char* ascii) {
    std::lock_guard lock(stateLock);
    size_t i = 0;
    for (; ascii && ascii[i] && i + 1 < sizeof diagnostics; ++i) {
        char c = ascii[i];
        diagnostics[i] = (c == '\n' || (c >= ' ' && c <= '~' && c != '"' && c != '\\' &&
                          c != '{' && c != '}')) ? c : ' ';
    }
    diagnostics[i] = 0;
}

void SetDiagnosticProvider(void (*refresh)()) {
    std::lock_guard lock(menuLock);
    refreshDiagnostics=refresh;
}

void SetUpdateProvider(UpdateProvider provider) {
    std::lock_guard lock(menuLock);
    prompt = {};
    updateProvider = provider;
}

} // namespace ib
