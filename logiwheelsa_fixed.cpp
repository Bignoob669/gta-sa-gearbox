// LogiWheelSA_Fixed.cpp
// Cleaned-up, fixed GTA San Andreas 1.0 US steering wheel ASI mod core
// Built around the original LogiWheelSA 1.0 addresses & Logitech G27 config
//
// Dependencies (Win32 / x86 build):
//   - DirectInput 8 (dinput8.lib, dxguid.lib)
//   - MinHook (MinHook.h / libMinHook.x86.lib)
//   - Standard Win32 (user32.lib, kernel32.lib)
//
// Fixes applied over decompiled LogiWheelSA 1.0:
//   1. Correct __fastcall detours for CPad __thiscall hooks so `this == CPad::GetPad(0)` works.
//   2. Removed broken pedal latch (which froze throttle/brake at 0 until < 0.15 raw normalized).
//   3. Fixed inverted-axis normalization, deadzone, gamma, and added configurable Clutch axis.
//   4. Added configurable G27 H-shifter support (1-6 + Reverse + Neutral) and Camera button handling.
//   5. Added sim-lite virtual RPM / clutch state (free-rev on clutch-in/Neutral, wheel-coupled when engaged).
//   6. Added live button-press event logging and an FFB debug test hotkey (default F10).

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800

#include <windows.h>
#include <dinput.h>
#include <MinHook.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <string>
#include <algorithm>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

// ============================================================================
// GTA SA 1.0 US Verified Addresses & Offsets
// ============================================================================
namespace GTASA {
    static constexpr uintptr_t ADDR_EXE_CHECK_1       = 0x401000;
    static constexpr uintptr_t ADDR_EXE_CHECK_2       = 0x82457C;

    static constexpr uintptr_t ADDR_CPAD_GETPAD       = 0x53FB70; // CPad* __cdecl(int)
    static constexpr uintptr_t ADDR_FIND_PLAYER_VEH   = 0x56E0D0; // CVehicle* __cdecl(int, bool)

    static constexpr uintptr_t ADDR_UPDATE_PADS       = 0x541DD0; // CPad::UpdatePads
    static constexpr uintptr_t ADDR_STEER_LR          = 0x53FB80; // __thiscall int16_t(void*)
    static constexpr uintptr_t ADDR_ACCEL             = 0x5403F0; // __thiscall int16_t(void*)
    static constexpr uintptr_t ADDR_BRAKE             = 0x540080; // __thiscall int16_t(void*)
    static constexpr uintptr_t ADDR_HANDBRAKE         = 0x540040; // __thiscall int16_t(void*)
    static constexpr uintptr_t ADDR_HORN              = 0x53FEE0; // __thiscall int16_t(void*)
    static constexpr uintptr_t ADDR_HORN_JUST_DOWN    = 0x53FF30; // __thiscall bool(void*)
    static constexpr uintptr_t ADDR_EXIT_VEH          = 0x5400D0; // __thiscall bool(void*)
    static constexpr uintptr_t ADDR_EXIT_VEH_JUSTDOWN = 0x540120; // __thiscall bool(void*)

    static constexpr uintptr_t ADDR_HWND              = 0xC17054;
    static constexpr uintptr_t ADDR_GAME_PAUSED       = 0xB7CB48;
    static constexpr uintptr_t ADDR_USER_PAUSED       = 0xB7CB49;
    static constexpr uintptr_t ADDR_MENU_ACTIVE       = 0xBA67A4;

    // CVehicle / CPhysical offsets (plugin-sdk verified for 1.0 US)
    static constexpr uintptr_t VEH_MOVE_SPEED         = 0x44;     // CVector (float x, y, z)
    static constexpr uintptr_t VEH_STEER_ANGLE        = 0x494;    // float
    static constexpr uintptr_t VEH_GAS_PEDAL          = 0x49C;    // float
    static constexpr uintptr_t VEH_BRAKE_PEDAL        = 0x4A0;    // float
    static constexpr uintptr_t VEH_CURRENT_GEAR       = 0x4B4;    // uint8_t

    using GetPad_t           = void* (__cdecl*)(int padNum);
    using FindPlayerVeh_t    = void* (__cdecl*)(int playerId, bool bIncludeRemote);

    static inline void* GetPad0() {
        return reinterpret_cast<GetPad_t>(ADDR_CPAD_GETPAD)(0);
    }
    static inline void* FindPlayerVehicle() {
        return reinterpret_cast<FindPlayerVeh_t>(ADDR_FIND_PLAYER_VEH)(-1, false);
    }
    struct HwndFindCtx { DWORD pid; HWND hwnd; };
    static BOOL CALLBACK EnumGameHwndProc(HWND h, LPARAM lp) {
        auto* ctx = reinterpret_cast<HwndFindCtx*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == ctx->pid && IsWindowVisible(h) && GetWindow(h, GW_OWNER) == nullptr) {
            ctx->hwnd = h;
            return FALSE;
        }
        return TRUE;
    }
    static inline HWND GetGameHwnd() {
        HWND h = *reinterpret_cast<HWND*>(ADDR_HWND);
        if (h && IsWindow(h)) return h;
        HwndFindCtx ctx = { GetCurrentProcessId(), nullptr };
        EnumWindows(EnumGameHwndProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.hwnd) return ctx.hwnd;
        return GetForegroundWindow();
    }
    static inline bool IsPausedOrInMenu() {
        return (*reinterpret_cast<uint8_t*>(ADDR_GAME_PAUSED) != 0) ||
               (*reinterpret_cast<uint8_t*>(ADDR_USER_PAUSED) != 0) ||
               (*reinterpret_cast<uint8_t*>(ADDR_MENU_ACTIVE) != 0);
    }
}

// ============================================================================
// Public Telemetry Snapshot (ready for ImGui D3D9 Overlay)
// ============================================================================
struct WheelTelemetry {
    bool  deviceReady;
    bool  inVehicle;
    float steer;        // -1.0 .. +1.0
    float throttle;     //  0.0 ..  1.0
    float brake;        //  0.0 ..  1.0
    float clutch;       //  0.0 ..  1.0 (1.0 = fully pressed / disengaged)
    int   gear;         // -1 = R, 0 = N, 1..6 = forward gears
    float speedKmh;
    float rpm;          // sim-lite virtual RPM
    float redlineRpm;
    bool  stalled;
    bool  ffbTestActive;
};

static WheelTelemetry g_telemetry = {};

extern "C" __declspec(dllexport) WheelTelemetry GetWheelTelemetry() {
    return g_telemetry;
}

// ============================================================================
// Configuration Structure (loaded from LogiWheelSA.ini)
// ============================================================================
struct Config {
    // [General]
    bool        enabled             = true;
    bool        log                 = true;
    bool        logAxes             = true;
    int         logAxesIntervalMs   = 500;
    bool        logButtonEvents     = true;
    std::string deviceName          = "G27";
    bool        blockGameJoystick   = true;
    bool        hideWheelFromXInput = true;

    // [Steering]
    std::string steerAxis           = "X";
    bool        steerInvert         = false;
    float       steerDeadzone       = 0.01f;
    float       wheelRotation       = 900.0f;
    float       fullLockDegrees     = 360.0f;
    float       steerLinearity      = 1.0f;

    // [Pedals]
    std::string throttleAxis        = "Y";
    std::string brakeAxis           = "RZ";
    bool        invertThrottle      = true;
    bool        invertBrake         = true;
    bool        combinedPedals      = false;
    float       pedalDeadzone       = 0.04f;
    float       throttleGamma       = 1.0f;
    float       brakeGamma          = 1.0f;

    // [Clutch]
    bool        clutchEnabled       = true;
    std::string clutchAxis          = "SL1";
    bool        invertClutch        = true;
    float       clutchDeadzone      = 0.05f;
    float       clutchBitePoint     = 0.35f;

    // [Buttons] (0-based DirectInput rgbButtons[] index; -1 = NONE)
    int btnHandbrake                = 0;
    int btnHorn                     = 10;
    int btnFireNitro                = 2;
    int btnEnterExit                = 3;
    int btnHydraulics               = 1;
    int btnCamera                   = 8;  // Preserved from your INI (Button 8)

    // [Gearbox] (0-based DirectInput rgbButtons[] index; -1 = unassigned)
    bool gearboxEnabled             = true;
    bool neutralBlocksThrottle      = false;
    bool shifterWriteGameGear       = true;
    int  btnGear1                   = 8;  // Note: overlaps Camera=8 on many G27 setups; check log!
    int  btnGear2                   = 9;
    int  btnGear3                   = 10;
    int  btnGear4                   = 11;
    int  btnGear5                   = 12;
    int  btnGear6                   = 13;
    int  btnGearReverse             = 14;
    bool requireClutchForShift      = false;

    // [ForceFeedback]
    bool  ffbEnabled                = true;
    bool  exclusiveMode             = true;
    int   ffbStrength               = 100;
    int   ffbCentering              = 35;
    int   ffbCenteringSpeedGain     = 45;
    int   ffbDamper                 = 15;
    int   ffbSlipForce              = 50;
    bool  ffbInvertSlip             = false;
    int   ffbCollisionRumble        = 70;
    int   ffbOnFootCentering        = 20;

    // [Debug]
    int ffbTestHotkeyVK             = VK_F10;
};

static Config g_cfg;

// ============================================================================
// Logging
// ============================================================================
static std::string g_logPath;
static std::string g_iniPath;
static CRITICAL_SECTION g_logCs;

static void LogMsg(const char* fmt, ...) {
    if (!g_cfg.log) return;
    EnterCriticalSection(&g_logCs);
    FILE* f = nullptr;
    if (fopen_s(&f, g_logPath.c_str(), "a") == 0 && f) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list args;
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fprintf(f, "\n");
        fclose(f);
    }
    LeaveCriticalSection(&g_logCs);
}

// ============================================================================
// INI Helpers
// ============================================================================
static std::string ReadIniStr(const char* section, const char* key, const char* def) {
    char buf[256] = {};
    GetPrivateProfileStringA(section, key, def, buf, sizeof(buf), g_iniPath.c_str());
    return std::string(buf);
}

static int ReadIniInt(const char* section, const char* key, int def) {
    return GetPrivateProfileIntA(section, key, def, g_iniPath.c_str());
}

static bool ReadIniBool(const char* section, const char* key, bool def) {
    return ReadIniInt(section, key, def ? 1 : 0) != 0;
}

static float ReadIniFloat(const char* section, const char* key, float def) {
    char defBuf[64];
    sprintf_s(defBuf, "%.4f", def);
    std::string s = ReadIniStr(section, key, defBuf);
    return static_cast<float>(atof(s.c_str()));
}

static int ParseButtonToken(const std::string& tok, int defVal) {
    if (tok.empty()) return defVal;
    if (_stricmp(tok.c_str(), "NONE") == 0) return -1;
    if (_strnicmp(tok.c_str(), "POV_", 4) == 0) return -2; // handled separately if needed
    return atoi(tok.c_str());
}

static void LoadConfig() {
    g_cfg.enabled             = ReadIniBool("General", "Enabled", true);
    g_cfg.log                 = ReadIniBool("General", "Log", true);
    g_cfg.logAxes             = ReadIniBool("General", "LogAxes", true);
    g_cfg.logAxesIntervalMs   = ReadIniInt("General", "LogAxesIntervalMs", 500);
    g_cfg.logButtonEvents     = ReadIniBool("General", "LogButtonEvents", true);
    g_cfg.deviceName          = ReadIniStr("General", "DeviceName", "G27");
    g_cfg.blockGameJoystick   = ReadIniBool("General", "BlockGameJoystick", true);
    g_cfg.hideWheelFromXInput = ReadIniBool("General", "HideWheelFromXInput", true);

    g_cfg.steerAxis           = ReadIniStr("Steering", "Axis", "X");
    g_cfg.steerInvert         = ReadIniBool("Steering", "Invert", false);
    g_cfg.steerDeadzone       = ReadIniFloat("Steering", "Deadzone", 0.01f);
    g_cfg.wheelRotation       = ReadIniFloat("Steering", "WheelRotation", 900.0f);
    g_cfg.fullLockDegrees     = ReadIniFloat("Steering", "FullLockDegrees", 360.0f);
    g_cfg.steerLinearity      = ReadIniFloat("Steering", "Linearity", 1.0f);

    g_cfg.throttleAxis        = ReadIniStr("Pedals", "ThrottleAxis", "Y");
    g_cfg.brakeAxis           = ReadIniStr("Pedals", "BrakeAxis", "RZ");
    g_cfg.invertThrottle      = ReadIniBool("Pedals", "InvertThrottle", true);
    g_cfg.invertBrake         = ReadIniBool("Pedals", "InvertBrake", true);
    g_cfg.combinedPedals      = ReadIniBool("Pedals", "CombinedPedals", false);
    g_cfg.pedalDeadzone       = ReadIniFloat("Pedals", "Deadzone", 0.04f);
    g_cfg.throttleGamma       = ReadIniFloat("Pedals", "ThrottleGamma", 1.0f);
    g_cfg.brakeGamma          = ReadIniFloat("Pedals", "BrakeGamma", 1.0f);

    g_cfg.clutchEnabled       = ReadIniBool("Clutch", "Enabled", true);
    g_cfg.clutchAxis          = ReadIniStr("Clutch", "Axis", "SL1");
    g_cfg.invertClutch        = ReadIniBool("Clutch", "Invert", true);
    g_cfg.clutchDeadzone      = ReadIniFloat("Clutch", "Deadzone", 0.05f);
    g_cfg.clutchBitePoint     = ReadIniFloat("Clutch", "BitePoint", 0.35f);

    g_cfg.btnHandbrake        = ParseButtonToken(ReadIniStr("Buttons", "Handbrake", "0"), 0);
    g_cfg.btnHorn             = ParseButtonToken(ReadIniStr("Buttons", "Horn", "10"), 10);
    g_cfg.btnFireNitro        = ParseButtonToken(ReadIniStr("Buttons", "FireNitro", "2"), 2);
    g_cfg.btnEnterExit        = ParseButtonToken(ReadIniStr("Buttons", "EnterExit", "3"), 3);
    g_cfg.btnHydraulics       = ParseButtonToken(ReadIniStr("Buttons", "Hydraulics", "1"), 1);
    g_cfg.btnCamera           = ParseButtonToken(ReadIniStr("Buttons", "Camera", "8"), 8);

    g_cfg.gearboxEnabled        = ReadIniBool("Gearbox", "Enabled", true);
    g_cfg.neutralBlocksThrottle = ReadIniBool("Gearbox", "NeutralBlocksThrottle", false);
    g_cfg.shifterWriteGameGear  = ReadIniBool("Gearbox", "WriteGameGear", true);
    g_cfg.btnGear1              = ReadIniInt("Gearbox", "Gear1Button", 8);
    g_cfg.btnGear2              = ReadIniInt("Gearbox", "Gear2Button", 9);
    g_cfg.btnGear3              = ReadIniInt("Gearbox", "Gear3Button", 10);
    g_cfg.btnGear4              = ReadIniInt("Gearbox", "Gear4Button", 11);
    g_cfg.btnGear5              = ReadIniInt("Gearbox", "Gear5Button", 12);
    g_cfg.btnGear6              = ReadIniInt("Gearbox", "Gear6Button", 13);
    g_cfg.btnGearReverse        = ReadIniInt("Gearbox", "ReverseButton", 14);
    g_cfg.requireClutchForShift = ReadIniBool("Gearbox", "RequireClutch", false);

    g_cfg.ffbEnabled          = ReadIniBool("ForceFeedback", "Enabled", true);
    g_cfg.exclusiveMode       = ReadIniBool("ForceFeedback", "ExclusiveMode", true);
    g_cfg.ffbStrength         = ReadIniInt("ForceFeedback", "Strength", 100);
    g_cfg.ffbCentering        = ReadIniInt("ForceFeedback", "Centering", 35);
    g_cfg.ffbCenteringSpeedGain = ReadIniInt("ForceFeedback", "CenteringSpeedGain", 45);
    g_cfg.ffbDamper           = ReadIniInt("ForceFeedback", "Damper", 15);
    g_cfg.ffbSlipForce        = ReadIniInt("ForceFeedback", "SlipForce", 50);
    g_cfg.ffbInvertSlip       = ReadIniBool("ForceFeedback", "InvertSlip", false);
    g_cfg.ffbCollisionRumble  = ReadIniInt("ForceFeedback", "CollisionRumble", 70);
    g_cfg.ffbOnFootCentering  = ReadIniInt("ForceFeedback", "OnFootCentering", 20);

    g_cfg.ffbTestHotkeyVK     = ReadIniInt("Debug", "FFBTestHotkeyVK", VK_F10);

    if (g_cfg.gearboxEnabled && g_cfg.btnCamera >= 0 &&
        (g_cfg.btnCamera == g_cfg.btnGear1 || g_cfg.btnCamera == g_cfg.btnGear2 ||
         g_cfg.btnCamera == g_cfg.btnGear3 || g_cfg.btnCamera == g_cfg.btnGear4 ||
         g_cfg.btnCamera == g_cfg.btnGear5 || g_cfg.btnCamera == g_cfg.btnGear6 ||
         g_cfg.btnCamera == g_cfg.btnGearReverse)) {
        LogMsg("WARNING: [Buttons] Camera=%d overlaps a [Gearbox] button! Remap Camera or Gearbox in LogiWheelSA.ini.", g_cfg.btnCamera);
    }
}

// ============================================================================
// DirectInput 8 Device & FFB State
// ============================================================================
static LPDIRECTINPUT8       g_di          = nullptr;
static LPDIRECTINPUTDEVICE8 g_wheel       = nullptr;
static LPDIRECTINPUTEFFECT  g_fxSpring    = nullptr;
static LPDIRECTINPUTEFFECT  g_fxDamper    = nullptr;
static LPDIRECTINPUTEFFECT  g_fxConstant  = nullptr;
static LPDIRECTINPUTEFFECT  g_fxRumble    = nullptr;

static DIJOYSTATE2          g_state       = {};
static BYTE                 g_prevButtons[128] = {};
static DWORD                g_lastAxisLog = 0;

// FFB Debug Test State
static bool                 g_ffbTestRunning = false;
static DWORD                g_ffbTestStart   = 0;
static bool                 g_prevTestKey    = false;

static void ReleaseFFB() {
    if (g_fxSpring)   { g_fxSpring->Release();   g_fxSpring   = nullptr; }
    if (g_fxDamper)   { g_fxDamper->Release();   g_fxDamper   = nullptr; }
    if (g_fxConstant) { g_fxConstant->Release(); g_fxConstant = nullptr; }
    if (g_fxRumble)   { g_fxRumble->Release();   g_fxRumble   = nullptr; }
}

static BOOL CALLBACK EnumWheelCallback(LPCDIDEVICEINSTANCE lpddi, LPVOID pvRef) {
    auto* foundGuid = reinterpret_cast<GUID*>(pvRef);
    std::string prod = lpddi->tszProductName;
    std::string inst = lpddi->tszInstanceName;
    LogMsg("DI Device: \"%s\" (instance: \"%s\")", prod.c_str(), inst.c_str());

    if (g_cfg.deviceName.empty() ||
        strstr(prod.c_str(), g_cfg.deviceName.c_str()) != nullptr ||
        strstr(inst.c_str(), g_cfg.deviceName.c_str()) != nullptr) {
        *foundGuid = lpddi->guidInstance;
        return DIENUM_STOP;
    }
    return DIENUM_CONTINUE;
}

static void SetAxisRange(LPDIRECTINPUTDEVICE8 dev) {
    DIPROPRANGE diprg = {};
    diprg.diph.dwSize       = sizeof(DIPROPRANGE);
    diprg.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    diprg.diph.dwHow        = DIPH_DEVICE;
    diprg.diph.dwObj        = 0;
    diprg.lMin              = -32768;
    diprg.lMax              =  32767;
    HRESULT hr = dev->SetProperty(DIPROP_RANGE, &diprg.diph);
    LogMsg("SetProperty(DIPROP_RANGE -32768..32767) hr=0x%08lX", hr);
}

static void CreateFFBEffects() {
    if (!g_wheel || !g_cfg.ffbEnabled) return;
    ReleaseFFB();

    DWORD rgdwAxes[1] = { DIJOFS_X };
    LONG  rglDir[1]   = { 0 };

    // Spring centering
    DICONDITION springCond = {};
    springCond.lPositiveCoefficient = 5000;
    springCond.lNegativeCoefficient = 5000;
    springCond.dwPositiveSaturation = 10000;
    springCond.dwNegativeSaturation = 10000;
    DIEFFECT eff = {};
    eff.dwSize                  = sizeof(DIEFFECT);
    eff.dwFlags                 = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    eff.dwDuration              = INFINITE;
    eff.dwGain                  = DI_FFNOMINALMAX;
    eff.dwTriggerButton         = DIEB_NOTRIGGER;
    eff.cAxes                   = 1;
    eff.rgdwAxes                = rgdwAxes;
    eff.rglDirection            = rglDir;
    eff.cbTypeSpecificParams    = sizeof(DICONDITION);
    eff.lpvTypeSpecificParams   = &springCond;
    HRESULT hr = g_wheel->CreateEffect(GUID_Spring, &eff, &g_fxSpring, nullptr);
    LogMsg("CreateEffect(Spring) hr=0x%08lX", hr);
    if (g_fxSpring) g_fxSpring->Start(1, 0);

    // Damper
    DICONDITION damperCond = {};
    damperCond.lPositiveCoefficient = g_cfg.ffbDamper * 100;
    damperCond.lNegativeCoefficient = g_cfg.ffbDamper * 100;
    damperCond.dwPositiveSaturation = 10000;
    damperCond.dwNegativeSaturation = 10000;
    eff.lpvTypeSpecificParams = &damperCond;
    hr = g_wheel->CreateEffect(GUID_Damper, &eff, &g_fxDamper, nullptr);
    LogMsg("CreateEffect(Damper) hr=0x%08lX", hr);
    if (g_fxDamper) g_fxDamper->Start(1, 0);

    // Constant force (used for slip / FFB debug left-right test)
    DICONSTANTFORCE cf = {};
    cf.lMagnitude = 0;
    eff.cbTypeSpecificParams  = sizeof(DICONSTANTFORCE);
    eff.lpvTypeSpecificParams = &cf;
    hr = g_wheel->CreateEffect(GUID_ConstantForce, &eff, &g_fxConstant, nullptr);
    LogMsg("CreateEffect(ConstantForce) hr=0x%08lX", hr);
    if (g_fxConstant) g_fxConstant->Start(1, 0);

    // Sine rumble (collision / FFB debug test)
    DIPERIODIC per = {};
    per.dwMagnitude = 0;
    per.lOffset     = 0;
    per.dwPhase     = 0;
    per.dwPeriod    = 50000; // 20 Hz
    eff.cbTypeSpecificParams  = sizeof(DIPERIODIC);
    eff.lpvTypeSpecificParams = &per;
    hr = g_wheel->CreateEffect(GUID_Sine, &eff, &g_fxRumble, nullptr);
    LogMsg("CreateEffect(Sine) hr=0x%08lX", hr);
}

static bool InitDirectInput() {
    if (g_wheel) return true;

    HRESULT hr = DirectInput8Create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION,
                                    IID_IDirectInput8, reinterpret_cast<void**>(&g_di), nullptr);
    if (FAILED(hr) || !g_di) {
        LogMsg("DirectInput8Create failed hr=0x%08lX", hr);
        return false;
    }

    GUID targetGuid = {};
    g_di->EnumDevices(DI8DEVCLASS_GAMECTRL, EnumWheelCallback, &targetGuid, DIEDFL_ATTACHEDONLY);
    if (targetGuid == GUID{}) {
        LogMsg("No wheel matching '%s' found.", g_cfg.deviceName.c_str());
        return false;
    }

    hr = g_di->CreateDevice(targetGuid, &g_wheel, nullptr);
    if (FAILED(hr) || !g_wheel) {
        LogMsg("CreateDevice failed hr=0x%08lX", hr);
        return false;
    }

    hr = g_wheel->SetDataFormat(&c_dfDIJoystick2);
    if (FAILED(hr)) {
        LogMsg("SetDataFormat failed hr=0x%08lX", hr);
        return false;
    }

    HWND hwnd = GTASA::GetGameHwnd();
    if (!hwnd) {
        LogMsg("Game HWND not ready yet; retrying DirectInput init later.");
        g_wheel->Release();
        g_wheel = nullptr;
        return false;
    }
    // DirectInput requires DISCL_FOREGROUND with DISCL_EXCLUSIVE for force feedback.
    DWORD coop = g_cfg.exclusiveMode
        ? (DISCL_EXCLUSIVE | DISCL_FOREGROUND)
        : (DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    hr = g_wheel->SetCooperativeLevel(hwnd, coop);
    LogMsg("SetCooperativeLevel(hwnd=%p, exclusive=%d) hr=0x%08lX", hwnd, g_cfg.exclusiveMode ? 1 : 0, hr);

    SetAxisRange(g_wheel);
    g_wheel->Acquire();
    CreateFFBEffects();

    g_telemetry.deviceReady = true;
    LogMsg("Wheel initialized successfully.");
    return true;
}

// ============================================================================
// Axis & Pedal Normalization (NO broken latch!)
// ============================================================================
static LONG GetRawAxis(const std::string& name) {
    if (_stricmp(name.c_str(), "X")   == 0) return g_state.lX;
    if (_stricmp(name.c_str(), "Y")   == 0) return g_state.lY;
    if (_stricmp(name.c_str(), "Z")   == 0) return g_state.lZ;
    if (_stricmp(name.c_str(), "RX")  == 0) return g_state.lRx;
    if (_stricmp(name.c_str(), "RY")  == 0) return g_state.lRy;
    if (_stricmp(name.c_str(), "RZ")  == 0) return g_state.lRz;
    if (_stricmp(name.c_str(), "SL0") == 0 || _stricmp(name.c_str(), "S0") == 0) return g_state.rglSlider[0];
    if (_stricmp(name.c_str(), "SL1") == 0 || _stricmp(name.c_str(), "S1") == 0) return g_state.rglSlider[1];
    return 0;
}

static float NormalizeSteering() {
    float raw = static_cast<float>(GetRawAxis(g_cfg.steerAxis)) / 32767.0f;
    raw = std::clamp(raw, -1.0f, 1.0f);
    if (g_cfg.steerInvert) raw = -raw;

    // Scale full wheel rotation to desired lock degrees
    float lockScale = g_cfg.wheelRotation / std::max(90.0f, g_cfg.fullLockDegrees);
    float val = std::clamp(raw * lockScale, -1.0f, 1.0f);

    float mag = fabsf(val);
    if (mag < g_cfg.steerDeadzone) return 0.0f;
    mag = (mag - g_cfg.steerDeadzone) / (1.0f - g_cfg.steerDeadzone);
    mag = powf(std::clamp(mag, 0.0f, 1.0f), g_cfg.steerLinearity);
    return (val < 0.0f) ? -mag : mag;
}

static float NormalizePedal(const std::string& axisName, bool invert, float deadzone, float gamma) {
    // Raw range is -32768..32767 -> 0.0..1.0
    float norm = (static_cast<float>(GetRawAxis(axisName)) + 32768.0f) / 65535.0f;
    norm = std::clamp(norm, 0.0f, 1.0f);
    if (invert) norm = 1.0f - norm;

    if (norm < deadzone) return 0.0f;
    norm = (norm - deadzone) / (1.0f - deadzone);
    return powf(std::clamp(norm, 0.0f, 1.0f), gamma);
}

static bool IsButtonDown(int idx) {
    if (idx < 0 || idx >= 128) return false;
    return (g_state.rgbButtons[idx] & 0x80) != 0;
}

static bool IsButtonJustPressed(int idx) {
    if (idx < 0 || idx >= 128) return false;
    return ((g_state.rgbButtons[idx] & 0x80) != 0) && ((g_prevButtons[idx] & 0x80) == 0);
}

// ============================================================================
// FFB Update & Debug Test Routine
// ============================================================================
static void SetConstantForce(LONG mag) {
    if (!g_fxConstant) return;
    DICONSTANTFORCE cf = { mag };
    DIEFFECT eff = {};
    eff.dwSize                = sizeof(DIEFFECT);
    eff.cbTypeSpecificParams  = sizeof(DICONSTANTFORCE);
    eff.lpvTypeSpecificParams = &cf;
    g_fxConstant->SetParameters(&eff, DIEP_TYPESPECIFICPARAMS);
}

static void SetSpringGain(LONG coeff) {
    if (!g_fxSpring) return;
    DICONDITION c = {};
    c.lPositiveCoefficient = coeff;
    c.lNegativeCoefficient = coeff;
    c.dwPositiveSaturation = 10000;
    c.dwNegativeSaturation = 10000;
    DIEFFECT eff = {};
    eff.dwSize                = sizeof(DIEFFECT);
    eff.cbTypeSpecificParams  = sizeof(DICONDITION);
    eff.lpvTypeSpecificParams = &c;
    g_fxSpring->SetParameters(&eff, DIEP_TYPESPECIFICPARAMS);
}

static void TriggerRumble(DWORD mag, DWORD durationMs) {
    if (!g_fxRumble) return;
    DIPERIODIC per = {};
    per.dwMagnitude = mag;
    per.dwPeriod    = 50000;
    DIEFFECT eff = {};
    eff.dwSize                = sizeof(DIEFFECT);
    eff.dwDuration            = durationMs * 1000;
    eff.cbTypeSpecificParams  = sizeof(DIPERIODIC);
    eff.lpvTypeSpecificParams = &per;
    g_fxRumble->SetParameters(&eff, DIEP_DURATION | DIEP_TYPESPECIFICPARAMS | DIEP_START);
}

static void UpdateFFB(bool inVehicle, float speedKmh) {
    if (!g_cfg.ffbEnabled || !g_wheel) return;

    // Debug hotkey toggles the stepped FFB self-test
    bool keyDown = (GetAsyncKeyState(g_cfg.ffbTestHotkeyVK) & 0x8000) != 0;
    if (keyDown && !g_prevTestKey && !g_ffbTestRunning) {
        g_ffbTestRunning = true;
        g_ffbTestStart   = GetTickCount();
        LogMsg("FFB DEBUG TEST started (Hotkey VK=0x%X).", g_cfg.ffbTestHotkeyVK);
    }
    g_prevTestKey = keyDown;
    g_telemetry.ffbTestActive = g_ffbTestRunning;

    if (g_ffbTestRunning) {
        DWORD elapsed = GetTickCount() - g_ffbTestStart;
        if (elapsed < 1000) {
            SetSpringGain(6500);
            SetConstantForce(0);
        } else if (elapsed < 2000) {
            SetSpringGain(0);
            SetConstantForce(-4500); // Pull left
        } else if (elapsed < 3000) {
            SetConstantForce(4500);  // Pull right
        } else if (elapsed < 4000) {
            SetConstantForce(0);
            if (elapsed < 3080) TriggerRumble(6000, 800);
        } else {
            g_ffbTestRunning = false;
            SetConstantForce(0);
            LogMsg("FFB DEBUG TEST finished.");
        }
        return;
    }

    // Normal centering spring scaled by speed
    float baseSpring = inVehicle
        ? (g_cfg.ffbCentering + std::min(1.0f, speedKmh / 140.0f) * g_cfg.ffbCenteringSpeedGain)
        : static_cast<float>(g_cfg.ffbOnFootCentering);

    float scaled = baseSpring * (static_cast<float>(g_cfg.ffbStrength) / 100.0f) * 100.0f;
    SetSpringGain(static_cast<LONG>(std::clamp(scaled, 0.0f, 10000.0f)));
    SetConstantForce(0);
}

// ============================================================================
// Sim-Lite Virtual RPM & H-Shifter Logic
// ============================================================================
static float g_virtualRpm = 850.0f;
static int   g_currentGear = 0;

static void UpdateGearboxAndRPM(void* veh, float dt) {
    // 1. Read G27 H-shifter buttons
    int desiredGear = g_currentGear;
    if (g_cfg.gearboxEnabled) {
        if      (IsButtonDown(g_cfg.btnGear1))       desiredGear = 1;
        else if (IsButtonDown(g_cfg.btnGear2))       desiredGear = 2;
        else if (IsButtonDown(g_cfg.btnGear3))       desiredGear = 3;
        else if (IsButtonDown(g_cfg.btnGear4))       desiredGear = 4;
        else if (IsButtonDown(g_cfg.btnGear5))       desiredGear = 5;
        else if (IsButtonDown(g_cfg.btnGear6))       desiredGear = 6;
        else if (IsButtonDown(g_cfg.btnGearReverse)) desiredGear = -1;
        else                                         desiredGear = 0; // Neutral

        bool clutchAllows = !g_cfg.requireClutchForShift || (g_telemetry.clutch > g_cfg.clutchBitePoint);
        if (desiredGear != g_currentGear && (clutchAllows || desiredGear == 0)) {
            g_currentGear = desiredGear;
            LogMsg("Gear changed -> %s (clutch=%.2f)",
                   g_currentGear == -1 ? "R" : (g_currentGear == 0 ? "N" : std::to_string(g_currentGear).c_str()),
                   g_telemetry.clutch);
        }
    }
    g_telemetry.gear = g_currentGear;

    // 2. Speed from CVehicle::m_vecMoveSpeed (GTA units/frame * ~180 ≈ km/h)
    float speedKmh = 0.0f;
    if (veh) {
        float vx = *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(veh) + GTASA::VEH_MOVE_SPEED + 0);
        float vy = *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(veh) + GTASA::VEH_MOVE_SPEED + 4);
        float vz = *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(veh) + GTASA::VEH_MOVE_SPEED + 8);
        speedKmh = sqrtf(vx * vx + vy * vy + vz * vz) * 180.0f;

        if (g_cfg.gearboxEnabled && g_cfg.shifterWriteGameGear && g_currentGear >= 0) {
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(veh) + GTASA::VEH_CURRENT_GEAR) =
                static_cast<uint8_t>(g_currentGear);
        }
    }
    g_telemetry.speedKmh = speedKmh;

    // 3. Sim-lite virtual RPM model (inspired by Assetto Corsa feel, on top of GTA physics)
    static constexpr float kIdleRpm    = 850.0f;
    static constexpr float kRedlineRpm = 7200.0f;
    static constexpr float kGearTopKmh[7] = { 0.0f, 55.0f, 95.0f, 138.0f, 180.0f, 225.0f, 270.0f };
    g_telemetry.redlineRpm = kRedlineRpm;

    float freeRevTarget = kIdleRpm + g_telemetry.throttle * (kRedlineRpm - kIdleRpm);
    bool disengaged = (g_currentGear == 0) || (g_telemetry.clutch > 0.75f);

    float targetRpm = kIdleRpm;
    if (disengaged) {
        targetRpm = freeRevTarget;
    } else {
        int absGear = std::clamp(abs(g_currentGear), 1, 6);
        float topSpd = (g_currentGear == -1) ? 45.0f : kGearTopKmh[absGear];
        float wheelRpm = kIdleRpm + (speedKmh / std::max(1.0f, topSpd)) * (kRedlineRpm - kIdleRpm);
        float slipBlend = std::clamp(g_telemetry.clutch, 0.0f, 1.0f);
        targetRpm = wheelRpm * (1.0f - slipBlend) + freeRevTarget * slipBlend;
    }

    float rate = (targetRpm > g_virtualRpm) ? 9.0f : 6.0f;
    g_virtualRpm += (targetRpm - g_virtualRpm) * std::clamp(dt * rate, 0.0f, 1.0f);
    g_virtualRpm = std::clamp(g_virtualRpm, kIdleRpm, kRedlineRpm);
    g_telemetry.rpm = g_virtualRpm;
    g_telemetry.stalled = false;
}

// ============================================================================
// Wheel Polling & Camera Button Pulse
// ============================================================================
static DWORD g_lastPollTick = 0;

static void PollWheel() {
    if (!g_cfg.enabled) return;
    if (!g_wheel && !InitDirectInput()) return;

    HRESULT hr = g_wheel->Poll();
    if (FAILED(hr)) {
        hr = g_wheel->Acquire();
        if (FAILED(hr)) return;
        g_wheel->Poll();
    }

    memcpy(g_prevButtons, g_state.rgbButtons, sizeof(g_prevButtons));
    hr = g_wheel->GetDeviceState(sizeof(DIJOYSTATE2), &g_state);
    if (FAILED(hr)) {
        g_wheel->Acquire();
        return;
    }

    DWORD now = GetTickCount();
    float dt = (g_lastPollTick == 0) ? 0.016f : std::clamp((now - g_lastPollTick) / 1000.0f, 0.001f, 0.1f);
    g_lastPollTick = now;

    // Normalize controls
    g_telemetry.steer = NormalizeSteering();

    if (g_cfg.combinedPedals) {
        float raw = static_cast<float>(GetRawAxis(g_cfg.throttleAxis)) / 32767.0f;
        raw = std::clamp(raw, -1.0f, 1.0f);
        if (g_cfg.invertThrottle) raw = -raw;
        g_telemetry.throttle = (raw > g_cfg.pedalDeadzone) ? (raw - g_cfg.pedalDeadzone) / (1.0f - g_cfg.pedalDeadzone) : 0.0f;
        g_telemetry.brake    = (raw < -g_cfg.pedalDeadzone) ? (-raw - g_cfg.pedalDeadzone) / (1.0f - g_cfg.pedalDeadzone) : 0.0f;
    } else {
        g_telemetry.throttle = NormalizePedal(g_cfg.throttleAxis, g_cfg.invertThrottle, g_cfg.pedalDeadzone, g_cfg.throttleGamma);
        g_telemetry.brake    = NormalizePedal(g_cfg.brakeAxis,    g_cfg.invertBrake,    g_cfg.pedalDeadzone, g_cfg.brakeGamma);
    }

    if (g_cfg.clutchEnabled) {
        g_telemetry.clutch = NormalizePedal(g_cfg.clutchAxis, g_cfg.invertClutch, g_cfg.clutchDeadzone, 1.0f);
    } else {
        g_telemetry.clutch = 0.0f;
    }

    void* veh = GTASA::FindPlayerVehicle();
    g_telemetry.inVehicle = (veh != nullptr) && !GTASA::IsPausedOrInMenu();

    UpdateGearboxAndRPM(veh, dt);
    UpdateFFB(g_telemetry.inVehicle, g_telemetry.speedKmh);

    // Camera button (Button 8 in your INI) sends GTA SA default change-camera key 'V'
    if (g_telemetry.inVehicle && IsButtonJustPressed(g_cfg.btnCamera)) {
        keybd_event('V', 0, 0, 0);
        keybd_event('V', 0, KEYEVENTF_KEYUP, 0);
        LogMsg("Camera button (%d) pressed -> sent 'V'", g_cfg.btnCamera);
    }

    // Log button press events so you can verify exact button IDs on your G27
    if (g_cfg.logButtonEvents) {
        for (int i = 0; i < 32; ++i) {
            if (IsButtonJustPressed(i)) {
                LogMsg("BTN DOWN: %d", i);
            }
        }
    }

    // Periodic axis dump
    if (g_cfg.logAxes && (now - g_lastAxisLog >= static_cast<DWORD>(g_cfg.logAxesIntervalMs))) {
        g_lastAxisLog = now;
        std::string pressed;
        for (int i = 0; i < 32; ++i) {
            if (IsButtonDown(i)) {
                pressed += std::to_string(i) + " ";
            }
        }
        LogMsg("X=%6ld Y=%6ld Z=%6ld RX=%6ld RY=%6ld RZ=%6ld S0=%6ld S1=%6ld | btns: %s| steer=%.2f thr=%.2f brk=%.2f clu=%.2f gear=%d rpm=%.0f spd=%.1f",
               g_state.lX, g_state.lY, g_state.lZ,
               g_state.lRx, g_state.lRy, g_state.lRz,
               g_state.rglSlider[0], g_state.rglSlider[1],
               pressed.c_str(),
               g_telemetry.steer, g_telemetry.throttle, g_telemetry.brake,
               g_telemetry.clutch, g_telemetry.gear, g_telemetry.rpm, g_telemetry.speedKmh);
    }
}

// ============================================================================
// MinHook Detours — Fixed __fastcall Calling Convention for __thiscall CPad
// ============================================================================
using UpdatePads_t     = void     (__cdecl*)();
using PadAxisFn_t      = int16_t  (__thiscall*)(void* thisPtr);
using PadBoolFn_t      = bool     (__thiscall*)(void* thisPtr);

static UpdatePads_t orig_UpdatePads         = nullptr;
static PadAxisFn_t  orig_GetSteeringLR      = nullptr;
static PadAxisFn_t  orig_GetAccelerate      = nullptr;
static PadAxisFn_t  orig_GetBrake           = nullptr;
static PadAxisFn_t  orig_GetHandBrake       = nullptr;
static PadAxisFn_t  orig_GetHorn            = nullptr;
static PadBoolFn_t  orig_HornJustDown       = nullptr;
static PadBoolFn_t  orig_GetExitVehicle     = nullptr;
static PadBoolFn_t  orig_ExitVehicleJustDown= nullptr;

static void __cdecl Hook_UpdatePads() {
    orig_UpdatePads();
    PollWheel();
}

static int16_t __fastcall Hook_GetSteeringLR(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetSteeringLR(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0()) {
        int16_t wheelVal = static_cast<int16_t>(g_telemetry.steer * 128.0f);
        if (abs(wheelVal) >= abs(gameVal)) return wheelVal;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetAccelerate(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetAccelerate(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0()) {
        // Hold throttle to 0 while in Neutral when gearbox is active (sim-lite free rev only!)
        float thr = (g_cfg.gearboxEnabled && g_cfg.neutralBlocksThrottle && g_currentGear == 0) ? 0.0f : g_telemetry.throttle;
        // Reverse gear maps throttle to GTA reverse (brake pedal) inside Hook_GetBrake
        if (g_cfg.gearboxEnabled && g_currentGear == -1) thr = 0.0f;
        int16_t wheelVal = static_cast<int16_t>(thr * 255.0f);
        if (wheelVal >= gameVal) return wheelVal;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetBrake(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetBrake(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0()) {
        float brk = g_telemetry.brake;
        if (g_cfg.gearboxEnabled && g_currentGear == -1) {
            // In Reverse gear, pressing throttle drives backwards
            brk = std::max(brk, g_telemetry.throttle);
        }
        int16_t wheelVal = static_cast<int16_t>(brk * 255.0f);
        if (wheelVal >= gameVal) return wheelVal;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetHandBrake(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetHandBrake(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0() && IsButtonDown(g_cfg.btnHandbrake)) {
        return 255;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetHorn(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetHorn(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0() && IsButtonDown(g_cfg.btnHorn)) {
        return 255;
    }
    return gameVal;
}

static bool __fastcall Hook_HornJustDown(void* thisPtr, void* /*edx*/) {
    bool gameVal = orig_HornJustDown(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0() && IsButtonJustPressed(g_cfg.btnHorn)) {
        return true;
    }
    return gameVal;
}

static bool __fastcall Hook_GetExitVehicle(void* thisPtr, void* /*edx*/) {
    bool gameVal = orig_GetExitVehicle(thisPtr);
    if (thisPtr == GTASA::GetPad0() && IsButtonDown(g_cfg.btnEnterExit)) {
        return true;
    }
    return gameVal;
}

static bool __fastcall Hook_ExitVehicleJustDown(void* thisPtr, void* /*edx*/) {
    bool gameVal = orig_ExitVehicleJustDown(thisPtr);
    if (thisPtr == GTASA::GetPad0() && IsButtonJustPressed(g_cfg.btnEnterExit)) {
        return true;
    }
    return gameVal;
}

// ============================================================================
// Version Check & Initialization
// ============================================================================
static bool CheckGameVersion() {
    uint32_t v1 = *reinterpret_cast<uint32_t*>(GTASA::ADDR_EXE_CHECK_1);
    uint16_t v2 = *reinterpret_cast<uint16_t*>(GTASA::ADDR_EXE_CHECK_2);
    // Matches original LogiWheelSA 1.0 US check
    if (v1 != 370768873u && v1 != 1408011093u && v2 != 38079u) {
        LogMsg("Unsupported gta_sa.exe! (0x401000=0x%08X, 0x82457C=0x%04X). Requires 1.0 US.", v1, v2);
        return false;
    }
    LogMsg("GTA SA 1.0 US detected (0x401000=0x%08X, 0x82457C=0x%04X).", v1, v2);
    return true;
}

static void InstallHooks() {
    if (MH_Initialize() != MH_OK) {
        LogMsg("MH_Initialize failed.");
        return;
    }

    auto addHook = [](uintptr_t addr, LPVOID detour, LPVOID* orig, const char* name) {
        MH_STATUS st = MH_CreateHook(reinterpret_cast<LPVOID>(addr), detour, orig);
        if (st != MH_OK) {
            LogMsg("MH_CreateHook(%s @ 0x%08X) failed: %d", name, addr, st);
        } else {
            LogMsg("Hooked %s @ 0x%08X", name, addr);
        }
    };

    addHook(GTASA::ADDR_UPDATE_PADS,       &Hook_UpdatePads,           reinterpret_cast<LPVOID*>(&orig_UpdatePads),         "CPad::UpdatePads");
    addHook(GTASA::ADDR_STEER_LR,          &Hook_GetSteeringLR,        reinterpret_cast<LPVOID*>(&orig_GetSteeringLR),      "CPad::GetSteeringLeftRight");
    addHook(GTASA::ADDR_ACCEL,             &Hook_GetAccelerate,        reinterpret_cast<LPVOID*>(&orig_GetAccelerate),      "CPad::GetAccelerate");
    addHook(GTASA::ADDR_BRAKE,             &Hook_GetBrake,             reinterpret_cast<LPVOID*>(&orig_GetBrake),           "CPad::GetBrake");
    addHook(GTASA::ADDR_HANDBRAKE,         &Hook_GetHandBrake,         reinterpret_cast<LPVOID*>(&orig_GetHandBrake),       "CPad::GetHandBrake");
    addHook(GTASA::ADDR_HORN,              &Hook_GetHorn,              reinterpret_cast<LPVOID*>(&orig_GetHorn),            "CPad::GetHorn");
    addHook(GTASA::ADDR_HORN_JUST_DOWN,    &Hook_HornJustDown,         reinterpret_cast<LPVOID*>(&orig_HornJustDown),       "CPad::HornJustDown");
    addHook(GTASA::ADDR_EXIT_VEH,          &Hook_GetExitVehicle,       reinterpret_cast<LPVOID*>(&orig_GetExitVehicle),     "CPad::GetExitVehicle");
    addHook(GTASA::ADDR_EXIT_VEH_JUSTDOWN, &Hook_ExitVehicleJustDown,  reinterpret_cast<LPVOID*>(&orig_ExitVehicleJustDown),"CPad::ExitVehicleJustDown");

    MH_EnableHook(MH_ALL_HOOKS);
}

static DWORD WINAPI InitThread(LPVOID hMod) {
    char modPath[MAX_PATH] = {};
    GetModuleFileNameA(static_cast<HMODULE>(hMod), modPath, MAX_PATH);
    std::string dir(modPath);
    size_t slash = dir.find_last_of("\\/");
    if (slash != std::string::npos) dir = dir.substr(0, slash + 1);

    g_iniPath = dir + "LogiWheelSA.ini";
    g_logPath = dir + "LogiWheelSA.log";

    LoadConfig();
    LogMsg("=== LogiWheelSA Fixed starting ===");
    LogMsg("INI: %s", g_iniPath.c_str());

    if (!g_cfg.enabled) {
        LogMsg("Disabled via INI.");
        return 0;
    }

    if (!CheckGameVersion()) return 0;
    InstallHooks();
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_logCs);
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, hModule, 0, nullptr);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        ReleaseFFB();
        if (g_wheel) { g_wheel->Unacquire(); g_wheel->Release(); g_wheel = nullptr; }
        if (g_di)    { g_di->Release(); g_di = nullptr; }
        DeleteCriticalSection(&g_logCs);
    }
    return TRUE;
}
