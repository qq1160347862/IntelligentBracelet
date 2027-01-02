#pragma once
#include "bone_offsets.h"
#include "language.h"
#include <cstdint>
#include <string>

namespace ib {

struct Offset {
    float x = 0, y = 0, z = 0;
};

struct Rgba {
    int r = 255, g = 255, b = 255, a = 255;
};

struct Layer {
    float scale = 1;
    Offset pos, rot;
};

enum class ViewLag { Off = 0, Sync = 1, Custom = 2 };

struct Settings {
    bool enabled = true;
    bool spin = true;
    float radius = 1;
    Offset pos, rot;
    Rgba health, temp, text;

    bool quality = true;
    bool layered = true;
    Layer overall, details, bars, outer;

    bool particles = true;
    bool scanlines = true;
    float scanlineStrength = 10;  // Multiplier relative to the original scanlines.
    bool scanWave = true;
    bool panelReveal = true;
    bool dynamicOpacity = true;
    bool digitalGlitch = true;
    float particleDensity = 1;
    float particleSize = 1;
    float particleSpeed = 1;
    float particleBrightness = 1;
    Rgba particleColor;

    bool tips = true;
    bool infoTips = true;

    bool ammo = true;
    bool ammoEye = true;
    bool throwableIcons = true;
    bool upgradeIcons = true;
    float ammoScale = 1;
    Offset ammoPos, ammoRot;

    bool inspection = true;
    bool toggle = true;
    int key = 0x06;     // VK_XBUTTON2 (MOUSE5), stored as a Windows virtual key.
    int teamKey = 0x05; // VK_XBUTTON1 (MOUSE4) unless bound in the game.
    bool status = true;
    bool compass = true;
    Offset checkPos;
    bool inspectBob = true;
    BoneOffsets boneOffsetMode = BoneOffsets::Auto;
    ViewLag viewLag = ViewLag::Sync;
    float viewLagTime = .10f; // Custom time in seconds, independent of L4N's live value.
    bool autoCheckUpdates = true;
    int updateTipSeconds = 30;
    Language language = Language::Auto;

    bool particlesVisible() const {
        return particles && particleDensity>0 && particleBrightness>0 &&
               particleColor.a>0 && bars.scale>0;
    }
};

// Called by the host with an absolute path. Reads the INI or uses defaults.
void SetSettingsPath(const wchar_t* fullIniPath);
Settings GetSettings();
const char* Menu(bool title);
bool RecordingMenuKey();
bool RecordMenuKey(int vk);
void CancelMenuKey();
void SetDiagnostics(const char* ascii);
void SetDiagnosticProvider(void (*refresh)());

struct UpdateMenuState {
    static constexpr Caption initial{"更新服务未就绪", "Updater not ready"};
    std::string status = initial.get(EnglishActive()), available;
    bool canInstall = false, canRollback = false;
    std::uint64_t generation = 0;
};
enum class UpdateAction { Query, Check, Install, Rollback };
// Query reads a cached snapshot. The provider must revalidate the confirmed
// generation before changing files, even if the menu has already checked it.
using UpdateProvider = UpdateMenuState (*)(UpdateAction, std::uint64_t);
void SetUpdateProvider(UpdateProvider provider);

} // namespace ib
