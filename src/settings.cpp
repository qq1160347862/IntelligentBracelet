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
const char* warning = "";

enum Page { Root, Style, Health, Temp, TextColor, Inspect, CheckPose, InspectMotion, TipOptions,
            Rendering, Overall, OverallAngles, Details, DetailPose, Bars, BarAngles, Outer, OuterAngles,
            Effects, ScanOptions, ParticleOptions, ParticleColor,
            Bindings, Keys, TeamKeys, System, Report, Confirm, Updates, Edit, IniOnly };
constexpr const char* titles[] = {
    "智能手环 IntelligentBracelet", "外观与颜色", "生命颜色",
    "临时生命颜色", "辅助文字颜色", "检视设置", "检视位置", "检视晃动", "动态提示",
    "渲染与分层", "整体界面", "整体界面角度", "详细信息", "详细信息位置与角度", "血量与箭头", "血量与箭头角度", "内圈刻度与指南针", "内圈刻度与指南针角度",
    "全息特效", "扫描设置", "粒子设置", "粒子颜色",
    "编辑按钮", "检视按键", "队友界面切换键", "诊断与重置", "挂载状态", "恢复全部默认设置", "版本与更新", "微调"
};
static_assert(std::size(titles) == Edit + 1);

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

std::string KeyLabel(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
    if (vk == VK_LBUTTON) return "MOUSE1";
    if (vk == VK_RBUTTON) return "MOUSE2";
    if (vk >= VK_MBUTTON && vk <= VK_XBUTTON2) return "MOUSE" + std::to_string(vk-1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "NUMPAD" + std::to_string(vk-VK_NUMPAD0);
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk-VK_F1+1);
    if (vk == VK_OEM_5) return "Backslash";
    const auto code = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
    const auto scan = LONG(((code & 255u) << 16) | (code > 255 ? 1u << 24 : 0u));
    wchar_t name[32]{};
    char label[96]{};
    if (code && GetKeyNameTextW(scan, name, 32) &&
        WideCharToMultiByte(CP_UTF8, 0, name, -1, label, sizeof label, nullptr, nullptr) &&
        std::string_view(label).find_first_of("\"\\{}\n\r") == std::string_view::npos)
        return label;
    return "VK " + std::to_string(vk);
}

void SeparateKeys(Settings& s) {
    // Hold on to the user's inspection key if the other key was unspecified.
    if (s.teamKey == s.key) s.teamKey = s.key == VK_XBUTTON1 ? VK_XBUTTON2 : VK_XBUTTON1;
}

enum Kind { Switch, Pipeline, Mode, LagMode, KeyCode, Channel, Angle, SignedAngle, Shift, Scale,
            Intensity, ParticleScale, Speed, ScanMultiplier, LagSeconds };
struct Limits { float low, high, steps[3]; int decimals; };
constexpr Limits limits[] = {
    {0, 1, {}, 0}, {0, 1, {}, 0}, {0, 1, {}, 0}, {0, 2, {}, 0}, {1, 254, {}, 0},
    {0, 255, {1, 10, 50}, 0},
    {0, 360, {1, 10, 90}, 0}, {-180, 180, {1, 10, 90}, 0},
    {-10, 10, {.01f, .1f, 1}, 2}, {0, 10, {.01f, .1f, 1}, 2},
    {0, 2, {.01f, .1f, .5f}, 2}, {.5f, 2, {.01f, .1f, .5f}, 2}, {0, 3, {.01f, .1f, .5f}, 2},
    {0, 20, {1, 5, 10}, 0}, {0, .50f, {.01f, .05f, .10f}, 2}
};
static_assert(std::size(limits) == LagSeconds + 1);

// The same bindings define the INI spelling, menu grouping, range and precision.
struct Field {
    Page page;
    Kind kind;
    const char* key;
    const char* label;
    float (*read)(const Settings&);
    void (*write)(Settings&, float);

    void assign(Settings& s, float v) const {
        const auto& lim = limits[kind];
        if (!std::isfinite(v) || (kind == KeyCode && (v < 1 || v > 254))) return;
        if (kind == LagMode && (v < lim.low || v > lim.high || v != std::round(v))) return;
        v = std::clamp(v, lim.low, lim.high);
        write(s, lim.decimals ? std::round(v * 100) / 100 : std::round(v));
    }
};
#define BIND(page, kind, key, label, member) \
    {page, kind, #key, label, [](const Settings& s) { return static_cast<float>(s.member); }, \
        [](Settings& s, float n) { s.member = static_cast<decltype(s.member)>(n); }}
#define BIND_LAYER(page, position, angles, label, layer) \
    BIND(page, Scale, layer##Scale, label "缩放", layer.scale), \
    BIND(position, Shift, layer##X, label "位置 X", layer.pos.x), \
    BIND(position, Shift, layer##Y, label "位置 Y", layer.pos.y), \
    BIND(position, Shift, layer##Z, label "位置 Z", layer.pos.z), \
    BIND(angles, SignedAngle, layer##RX, label "角度 X", layer.rot.x), \
    BIND(angles, SignedAngle, layer##RY, label "角度 Y", layer.rot.y), \
    BIND(angles, SignedAngle, layer##RZ, label "角度 Z", layer.rot.z)
constexpr Field fields[] = {
    BIND(Root, Switch, wristband_enabled, "启用手环", enabled),
    BIND(Rendering, Pipeline, quality, "渲染模式", quality),
    BIND(Rendering, Switch, layered, "立体模式", layered),
    BIND_LAYER(Overall, Overall, OverallAngles, "整体界面", overall),
    // L4N has seven rows per page. Keep all four switches directly on Details.
    BIND_LAYER(Details, DetailPose, DetailPose, "详细信息", details),
    BIND_LAYER(Bars, Bars, BarAngles, "血量与箭头", bars),
    BIND_LAYER(Outer, Outer, OuterAngles, "内圈刻度与指南针", outer),
    BIND(Effects, Switch, particles, "粒子场", particles),
    BIND(ScanOptions, Switch, scanlines, "全息扫描线", scanlines),
    BIND(ScanOptions, ScanMultiplier, scanlineMultiplier, "扫描线强度", scanlineStrength),
    BIND(ScanOptions, Switch, scanWave, "扫描波", scanWave),
    BIND(Effects, Switch, panelReveal, "检视分层展开", panelReveal),
    BIND(Effects, Switch, dynamicOpacity, "动态透明度", dynamicOpacity),
    BIND(Effects, Switch, digitalGlitch, "信息层故障干扰", digitalGlitch),
    BIND(ParticleOptions, Intensity, particleDensity, "粒子密度", particleDensity),
    BIND(ParticleOptions, ParticleScale, particleSize, "粒子大小", particleSize),
    BIND(ParticleOptions, Speed, particleSpeed, "粒子速度", particleSpeed),
    BIND(ParticleOptions, Intensity, particleBrightness, "粒子亮度", particleBrightness),
    BIND(ParticleColor, Channel, particleColorR, "粒子 红", particleColor.r),
    BIND(ParticleColor, Channel, particleColorG, "粒子 绿", particleColor.g),
    BIND(ParticleColor, Channel, particleColorB, "粒子 蓝", particleColor.b),
    BIND(ParticleColor, Channel, particleColorA, "粒子 不透明度", particleColor.a),
    BIND(TipOptions, Switch, tips, "启用提示框", tips),
    BIND(TipOptions, Switch, infoTips, "空闲小贴士", infoTips),
    BIND(Style, Switch, spin, "自动旋转", spin),
    // Preserve existing calibrations when saving unrelated menu changes.
    BIND(IniOnly, Scale, wristbandR, nullptr, radius),
    BIND(IniOnly, Shift, wristbandX, nullptr, pos.x),
    BIND(IniOnly, Shift, wristbandY, nullptr, pos.y),
    BIND(IniOnly, Shift, wristbandZ, nullptr, pos.z),
    BIND(IniOnly, Angle, wristbandRX, nullptr, rot.x),
    BIND(IniOnly, Angle, wristbandRY, nullptr, rot.y),
    BIND(IniOnly, Angle, wristbandRZ, nullptr, rot.z),
    BIND(Health, Channel, ColorR, "生命 红", health.r),
    BIND(Health, Channel, ColorG, "生命 绿", health.g),
    BIND(Health, Channel, ColorB, "生命 蓝", health.b),
    BIND(Health, Channel, ColorA, "生命 不透明度", health.a),
    BIND(Temp, Channel, ColorAR, "临时生命 红", temp.r),
    BIND(Temp, Channel, ColorAG, "临时生命 绿", temp.g),
    BIND(Temp, Channel, ColorAB, "临时生命 蓝", temp.b),
    BIND(Temp, Channel, ColorAA, "临时生命 不透明度", temp.a),
    BIND(TextColor, Channel, ColorTR, "辅助文字 红", text.r),
    BIND(TextColor, Channel, ColorTG, "辅助文字 绿", text.g),
    BIND(TextColor, Channel, ColorTB, "辅助文字 蓝", text.b),
    BIND(TextColor, Channel, ColorTA, "辅助文字 不透明度", text.a),
    BIND(Details, Switch, AmmoCount_enable, "显示弹药", ammo),
    BIND(Details, Switch, AmmoCountEye, "跟随视角", ammoEye),
    BIND(IniOnly, Scale, AmmoCountS, nullptr, ammoScale),
    BIND(Details, Switch, throwable_icons, "投掷物类型图标", throwableIcons),
    BIND(Details, Switch, upgraded_ammo_icons, "特殊弹药图标", upgradeIcons),
    BIND(IniOnly, Shift, AmmoCountX, nullptr, ammoPos.x),
    BIND(IniOnly, Shift, AmmoCountY, nullptr, ammoPos.y),
    BIND(IniOnly, Shift, AmmoCountZ, nullptr, ammoPos.z),
    BIND(IniOnly, SignedAngle, AmmoCountRX, nullptr, ammoRot.x),
    BIND(IniOnly, SignedAngle, AmmoCountRY, nullptr, ammoRot.y),
    BIND(IniOnly, SignedAngle, AmmoCountRZ, nullptr, ammoRot.z),
    BIND(Inspect, Switch, Inspection, "启用检视", inspection),
    BIND(Inspect, Mode, inspection_toggle, "触发方式", toggle),
    BIND(Inspect, Switch, status_enable, "显示生命状态", status),
    BIND(Inspect, Switch, compass_enable, "显示罗盘", compass),
    BIND(CheckPose, Shift, checkX, "检视位置 X", checkPos.x),
    BIND(CheckPose, Shift, checkY, "检视位置 Y", checkPos.y),
    BIND(CheckPose, Shift, checkZ, "检视位置 Z", checkPos.z),
    BIND(InspectMotion, Switch, inspectBob, "走动晃动", inspectBob),
    BIND(InspectMotion, LagMode, viewLag, "随视角滞后时间", viewLag),
    BIND(InspectMotion, LagSeconds, viewLagTime, "自定义滞后时间", viewLagTime),
    // Key fields own their capture pages. Only Bindings lists these actions.
    BIND(Keys, KeyCode, inpect_bind, titles[Keys], key),
    BIND(TeamKeys, KeyCode, team_bind, titles[TeamKeys], teamKey),
    BIND(Updates, Switch, autoCheckUpdates, "启动时自动检查", autoCheckUpdates),
};
#undef BIND_LAYER
#undef BIND

std::string Number(float n, Kind kind) {
    char buf[24];
    auto r = std::to_chars(buf, buf + sizeof buf, n == 0 ? 0.f : n,
                           std::chars_format::fixed, limits[kind].decimals);
    return {buf, r.ptr};
}

std::string DisplayNumber(float n, Kind kind) {
    auto value = Number(n, kind);
    if (kind == ScanMultiplier) value += "倍";
    if (kind == LagSeconds) value += " 秒";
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
        for (const auto& f : fields) {
            if (key != f.key) continue;
            f.assign(s, n);
            if (f.kind == ScanMultiplier) legacy = false;
            if (f.page == Keys && n >= 1 && n <= 254) hasInspectKey = true;
            break;
        }
    }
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
}

void Reload() {
    Settings s;
    bool ok = Load(s);
    SeparateKeys(s);
    warning = ok ? "" : "（配置读写失败）";
    if (ok) Publish(s);
}

// L4N passes user_data unchanged. Encode only small, validated choices so that
// a previous page can still be used after returning from a nested page.
enum Op { Open, Refresh, Flip, Listen, ApplyKey, ResetKeys, ReadIni, Reset, RestorePage, RestoreRendering, Restore,
          CheckUpdate, AskInstall, AskRollback, ApplyUpdate, Step };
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
        return {"更新失败，请重新检查", {}};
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
    std::string heading = titles[page];
    if (page == Effects) heading += "（仅质量模式）";
    bool recording = capturePage == page && RecordingMenuKey();
    if (page == Keys || page == TeamKeys) {
        heading += "   " + KeyLabel(page == Keys ? s.key : s.teamKey);
        if (recording) heading += "  请按新键（10 秒）";
    }
    if (page == Edit) {
        const auto& f = fields[index];
        heading = std::string(f.label) + "   " + DisplayNumber(f.read(s), f.kind);
    }
    text = "\"" + heading + warning + "\" {\n";
    if (refresh) text += "  \"_refresh\" \"1\"\n";
    auto item = [&](const std::string& label, Page dest, int op = Open, size_t id = 0) {
        auto token = static_cast<unsigned>((id << 16) | (op << 8) | (dest + 1));
        char row[96];
        std::snprintf(row, sizeof row, "\" { \"callback\" \"0x%p\" \"user_data\" \"0x%X\" }\n",
                      reinterpret_cast<void*>(&Select), token);
        text += "  \"" + label + row;
    };
    auto sub = [&](Page dest) { item(titles[dest], dest); };
    for (size_t i = 0; i < std::size(fields); ++i) {
        const auto& f = fields[i];
        if (f.kind == KeyCode) {
            if (page == Bindings)
                item(std::string(f.label) + "   " + KeyLabel(static_cast<int>(f.read(s))), f.page);
            continue;
        }
        if (page != f.page || (page == Updates && prompt.deadline)) continue;
        std::string label(f.label);
        if (f.kind == Switch) item(label + (f.read(s) ? "   开" : "   关"), page, Flip, i);
        else if (f.kind == Pipeline) item(label + (s.quality ? "   质量" : "   兼容"), page, Flip, i);
        else if (f.kind == Mode) item(label + (s.toggle ? "   点按切换" : "   按住 0.4 秒"), page, Flip, i);
        else if (f.kind == LagMode)
            item(label + (s.viewLag == ViewLag::Sync ? "   同步 L4N" :
                          s.viewLag == ViewLag::Custom ? "   自定义" : "   关闭"), page, Flip, i);
        else if (f.kind == LagSeconds) {
            if (s.viewLag == ViewLag::Custom)
                item(label + "   " + DisplayNumber(f.read(s), f.kind), Edit, Open, i);
        }
        else item(label, Edit, Open, i);
    }
    switch (page) {
    case Root: sub(Rendering); sub(Style); sub(Inspect); sub(Bindings); sub(TipOptions); sub(System); break;
    case Rendering: sub(Overall); sub(Details); sub(Bars); sub(Outer); sub(Effects); break;
    case Effects: sub(ScanOptions); sub(ParticleOptions); break;
    case ParticleOptions: sub(ParticleColor); break;
    case Style: sub(Health); sub(Temp); sub(TextColor); break;
    case Inspect: sub(CheckPose); sub(InspectMotion); break;
    case Bindings: item("恢复默认按键和触发方式", Bindings, ResetKeys); break;
    case Keys:
    case TeamKeys: {
        if (recording) {
            item("按下新键后选此项保存（同键交换）", page, ApplyKey);
            item("取消录入（Esc）", page, Refresh);
        } else {
            item("录入新按键", page, Listen);
            item("恢复此项默认值", page, Restore);
        }
        break;
    }
    case System:
        sub(Report);
        item("重新读取配置", System, ReadIni);
        sub(Confirm);
        sub(Updates);
        break;
    case Updates: {
        auto update = result ? *result : ReadUpdate();
        auto available = update.available.empty() ? "暂无" : UpdateLabel(update.available);
        if (prompt.deadline) {
            auto label = prompt.action == UpdateAction::Install ? "确认安装 " + available : "确认回滚上一版";
            item("取消", Updates, Refresh);
            item(label + "（手动重启游戏后生效）", Updates, ApplyUpdate, promptId);
            break;
        }
        item(std::string("当前版本   ") + kVersion + "  #" + std::to_string(kBuild), Updates, Refresh);
        item("状态   " + UpdateLabel(update.status), Updates, Refresh);
        item("可用版本   " + available, Updates, Refresh);
        item("检查更新", Updates, CheckUpdate);
        if (update.canInstall && !update.available.empty())
            item("安装更新（重启游戏后生效）", Updates, AskInstall);
        if (update.canRollback) item("回滚上一版", Updates, AskRollback);
        break;
    }
    case Report: {
        if (refreshDiagnostics) refreshDiagnostics();
        std::string info;
        { std::lock_guard lock(stateLock); info = diagnostics; }
        item("刷新挂载状态", Report, Refresh);
        if (info.empty()) item("等待第一人称模型", Report, Refresh);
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
        item(refresh ? "已恢复默认设置" : "确认恢复所有手环设置", Confirm, refresh ? Refresh : Reset);
        break;
    case Edit: {
        const auto& f = fields[index];
        for (int i = 0; i < 6; ++i) {
            auto delta = DisplayNumber(limits[f.kind].steps[i / 2], f.kind);
            item(DisplayNumber(f.read(s), f.kind) + (i % 2 ? "    + " : "    - ") + delta, Edit, Step + i, index);
        }
        item("恢复此项默认值", Edit, Restore, index);
        break;
    }
    default: break;
    }
    if (auto child = LayerSubpage(page); child != Root) {
        sub(child);
        item(page == Overall ? "恢复整体界面默认值" : "恢复本层默认值", page, RestorePage);
        // The parent is full (seven L4N rows). Keep both reset scopes independent.
        if (page == Overall) item("恢复渲染与立体模式", Overall, RestoreRendering);
    } else if (page == Effects)
        item("恢复特效默认值", page, RestorePage);
    else if (page >= Style && page <= ParticleColor && page != Rendering)
        item("恢复本页默认值", page, RestorePage);
    text += "}\n";
    return text.c_str();
}

const char* __cdecl Select(void* data) {
    std::lock_guard lock(menuLock);
    auto token = reinterpret_cast<std::uintptr_t>(data);
    unsigned p = (token & 255u), op = (token >> 8) & 255u;
    size_t i = token >> 16;
    if (!p || p > Edit + 1) return nullptr;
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
            else update.status = "确认已失效，请重新选择";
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
    warning = Save(s) ? "" : "（未保存）";
    return Build(page, s, true, i);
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
    if (title) return titles[Root];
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
