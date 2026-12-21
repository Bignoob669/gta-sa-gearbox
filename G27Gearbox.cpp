#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

// ============================================================================
// GTA: San Andreas 1.0 US Addresses & Struct Helpers
// ============================================================================
struct CRect {
    float left, top, right, bottom;
};

struct CRGBA {
    uint8_t r, g, b, a;
    CRGBA(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
        : r(red), g(green), b(blue), a(alpha) {}
};

// Native GTA: SA 1.0 US functions
using FindPlayerVehicle_t = uint8_t* (__cdecl*)(int playerId, bool includeRemote);
static auto FindPlayerVehicle = reinterpret_cast<FindPlayerVehicle_t>(0x56E0D0);

using DrawRect_t = void(__cdecl*)(const CRect& rect, const CRGBA& color);
static auto CSprite2d_DrawRect = reinterpret_cast<DrawRect_t>(0x727B60);

using SetScale_t      = void(__cdecl*)(float w, float h);
using SetColor_t      = void(__cdecl*)(CRGBA color);
using SetFontStyle_t  = void(__cdecl*)(short style);
using SetOrient_t     = void(__cdecl*)(unsigned char align);
using SetShadow_t     = void(__cdecl*)(short shadow);
using SetDropColor_t  = void(__cdecl*)(CRGBA color);
using SetProp_t       = void(__cdecl*)(bool prop);
using SetBg_t         = void(__cdecl*)(bool bg, bool includeWrap);
using SetWrapx_t      = void(__cdecl*)(float wrap);
using PrintString_t   = void(__cdecl*)(float x, float y, const char* text);
using DrawFonts_t     = void(__cdecl*)();

static auto CFont_SetScale              = reinterpret_cast<SetScale_t>(0x719380);
static auto CFont_SetColor              = reinterpret_cast<SetColor_t>(0x719430);
static auto CFont_SetFontStyle          = reinterpret_cast<SetFontStyle_t>(0x719490);
static auto CFont_SetWrapx              = reinterpret_cast<SetWrapx_t>(0x7194D0);
static auto CFont_SetDropColor          = reinterpret_cast<SetDropColor_t>(0x719510);
static auto CFont_SetDropShadowPosition = reinterpret_cast<SetShadow_t>(0x719570);
static auto CFont_SetProportional       = reinterpret_cast<SetProp_t>(0x7195B0);
static auto CFont_SetBackground         = reinterpret_cast<SetBg_t>(0x7195C0);
static auto CFont_SetOrientation        = reinterpret_cast<SetOrient_t>(0x719610);
static auto CFont_PrintString           = reinterpret_cast<PrintString_t>(0x71A700);
static auto CFont_DrawFonts             = reinterpret_cast<DrawFonts_t>(0x71A220);

// ============================================================================
// Configuration (loaded from G27Gearbox.ini)
// ============================================================================
struct Config {
    // [General]
    char  deviceName[64]    = "G27";
    bool  enableLog         = true;
    bool  logAxes           = false;

    // [Modules]
    bool  enableGearbox     = true;
    bool  enableClutch      = true;
    bool  enableHUD         = true;
    bool  enableSteering    = false; // Flip to 1 later when ready
    bool  enablePedals      = false; // Flip to 1 later when ready
    bool  enableFFB         = false; // Flip to 1 with steering later

    // [Clutch]
    char  clutchAxis[16]    = "SLIDER0";
    bool  invertClutch      = true;
    float clutchBitePoint   = 0.60f;
    bool  requireClutchShift= true;

    // [Shifter]
    int   btnGearMin        = 8;
    int   btnGearMax        = 14;
    int   btnReverse        = 15;

    // [HUD]
    float hudX              = 0.80f; // Normalized screen X (0.0 - 1.0)
    float hudY              = 0.72f; // Normalized screen Y (0.0 - 1.0)
    bool  useMPH            = false; // false = KM/H, true = MPH
    float idleRPM           = 850.0f;
    float redlineRPM        = 8000.0f;

    // [Steering] (for later)
    char  steerAxis[16]     = "X";
    bool  invertSteer       = false;
    float steerDeadzone     = 0.01f;
    float wheelRotation     = 900.0f;
    float fullLockDegrees   = 360.0f;
    float steerLinearity    = 1.0f;

    // [Pedals] (for later)
    char  throttleAxis[16]  = "Y";
    char  brakeAxis[16]     = "RZ";
    bool  invertThrottle    = true;
    bool  invertBrake       = true;
    bool  combinedPedals    = false;
    float pedalDeadzone     = 0.04f;

    // [ForceFeedback] (for later)
    int   ffbStrength       = 80;
    int   ffbCentering      = 35;
};

static Config               g_Cfg;
static LPDIRECTINPUT8A      g_pDI       = nullptr;
static LPDIRECTINPUTDEVICE8A g_pWheel   = nullptr;
static LPDIRECTINPUTEFFECT  g_pFFBEffect= nullptr;
static HMODULE              g_hModule   = nullptr;
static uintptr_t            g_OrigCHudDraw = 0;

static char g_IniPath[MAX_PATH] = {0};
static char g_LogPath[MAX_PATH] = {0};

// Live telemetry state
static int   g_CurrentGear  = 0;     // 0 = Neutral, 1..7 = Forward, -1 = Reverse
static float g_Clutch       = 0.0f;  // 0.0 = released, 1.0 = fully pressed
static float g_Throttle     = 0.0f;  // 0.0 - 1.0
static float g_Brake        = 0.0f;  // 0.0 - 1.0
static float g_Steer        = 0.0f;  // -1.0 - +1.0
static float g_SpeedKmh     = 0.0f;
static float g_CurrentRPM   = 850.0f;
static DWORD g_LastTick     = 0;
static DWORD g_LastAxisLog  = 0;

// ============================================================================
// Logging & INI Management
// ============================================================================
static void WriteLog(const char* fmt, ...) {
    if (!g_Cfg.enableLog) return;
    FILE* f = fopen(g_LogPath, "a");
    if (!f) return;
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fprintf(f, "\n");
    fclose(f);
}

static void BuildPaths() {
    char dllPath[MAX_PATH] = {0};
    GetModuleFileNameA(g_hModule, dllPath, MAX_PATH);
    char* lastSlash = strrchr(dllPath, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';

    snprintf(g_IniPath, MAX_PATH, "%sG27Gearbox.ini", dllPath);
    snprintf(g_LogPath, MAX_PATH, "%sG27Gearbox.log", dllPath);
}

static void CreateDefaultIniIfMissing() {
    if (GetFileAttributesA(g_IniPath) != INVALID_FILE_ATTRIBUTES) return;

    FILE* f = fopen(g_IniPath, "w");
    if (!f) return;
    fprintf(f,
        "; G27Gearbox - All-in-one G27 Gearbox, Clutch, HUD & Wheel mod for GTA: SA 1.0 US\n\n"
        "[General]\n"
        "DeviceName=G27\n"
        "Log=1\n"
        "; Set LogAxes=1 to log raw axis values & pressed buttons twice a second\n"
        "LogAxes=0\n\n"
        "[Modules]\n"
        "EnableGearbox=1\n"
        "EnableClutch=1\n"
        "EnableHUD=1\n"
        "; Leave Steering/Pedals/FFB on 0 until you finish testing gears & clutch\n"
        "EnableSteering=0\n"
        "EnablePedals=0\n"
        "EnableFFB=0\n\n"
        "[Clutch]\n"
        "; Axis options: X, Y, Z, RX, RY, RZ, SLIDER0, SLIDER1\n"
        "Axis=SLIDER0\n"
        "Invert=1\n"
        "BitePoint=0.60\n"
        "RequireClutchToShift=1\n\n"
        "[Shifter]\n"
        "; 0-based DirectInput button indices\n"
        "GearMin=8\n"
        "GearMax=14\n"
        "Reverse=15\n\n"
        "[HUD]\n"
        "; Screen position (0.0 = left/top, 1.0 = right/bottom)\n"
        "PosX=0.80\n"
        "PosY=0.72\n"
        "; 0 = KM/H, 1 = MPH\n"
        "UseMPH=0\n"
        "IdleRPM=850\n"
        "RedlineRPM=8000\n\n"
        "[Steering]\n"
        "Axis=X\n"
        "Invert=0\n"
        "Deadzone=0.01\n"
        "WheelRotation=900\n"
        "FullLockDegrees=360\n"
        "Linearity=1.0\n\n"
        "[Pedals]\n"
        "ThrottleAxis=Y\n"
        "BrakeAxis=RZ\n"
        "InvertThrottle=1\n"
        "InvertBrake=1\n"
        "CombinedPedals=0\n"
        "Deadzone=0.04\n\n"
        "[ForceFeedback]\n"
        "Strength=80\n"
        "Centering=35\n"
    );
    fclose(f);
}

static float GetIniFloat(const char* sec, const char* key, float defVal) {
    char buf[32] = {0};
    char defStr[32] = {0};
    snprintf(defStr, sizeof(defStr), "%.4f", defVal);
    GetPrivateProfileStringA(sec, key, defStr, buf, sizeof(buf), g_IniPath);
    return static_cast<float>(atof(buf));
}

static void LoadIni() {
    BuildPaths();
    CreateDefaultIniIfMissing();

    GetPrivateProfileStringA("General", "DeviceName", "G27", g_Cfg.deviceName, sizeof(g_Cfg.deviceName), g_IniPath);
    g_Cfg.enableLog       = GetPrivateProfileIntA("General", "Log", 1, g_IniPath) != 0;
    g_Cfg.logAxes         = GetPrivateProfileIntA("General", "LogAxes", 0, g_IniPath) != 0;

    g_Cfg.enableGearbox   = GetPrivateProfileIntA("Modules", "EnableGearbox", 1, g_IniPath) != 0;
    g_Cfg.enableClutch    = GetPrivateProfileIntA("Modules", "EnableClutch", 1, g_IniPath) != 0;
    g_Cfg.enableHUD       = GetPrivateProfileIntA("Modules", "EnableHUD", 1, g_IniPath) != 0;
    g_Cfg.enableSteering  = GetPrivateProfileIntA("Modules", "EnableSteering", 0, g_IniPath) != 0;
    g_Cfg.enablePedals    = GetPrivateProfileIntA("Modules", "EnablePedals", 0, g_IniPath) != 0;
    g_Cfg.enableFFB       = GetPrivateProfileIntA("Modules", "EnableFFB", 0, g_IniPath) != 0;

    GetPrivateProfileStringA("Clutch", "Axis", "SLIDER0", g_Cfg.clutchAxis, sizeof(g_Cfg.clutchAxis), g_IniPath);
    g_Cfg.invertClutch       = GetPrivateProfileIntA("Clutch", "Invert", 1, g_IniPath) != 0;
    g_Cfg.clutchBitePoint    = GetIniFloat("Clutch", "BitePoint", 0.60f);
    g_Cfg.requireClutchShift = GetPrivateProfileIntA("Clutch", "RequireClutchToShift", 1, g_IniPath) != 0;

    g_Cfg.btnGearMin      = GetPrivateProfileIntA("Shifter", "GearMin", 8, g_IniPath);
    g_Cfg.btnGearMax      = GetPrivateProfileIntA("Shifter", "GearMax", 14, g_IniPath);
    g_Cfg.btnReverse      = GetPrivateProfileIntA("Shifter", "Reverse", 15, g_IniPath);

    g_Cfg.hudX            = GetIniFloat("HUD", "PosX", 0.80f);
    g_Cfg.hudY            = GetIniFloat("HUD", "PosY", 0.72f);
    g_Cfg.useMPH          = GetPrivateProfileIntA("HUD", "UseMPH", 0, g_IniPath) != 0;
    g_Cfg.idleRPM         = GetIniFloat("HUD", "IdleRPM", 850.0f);
    g_Cfg.redlineRPM      = GetIniFloat("HUD", "RedlineRPM", 8000.0f);

    GetPrivateProfileStringA("Steering", "Axis", "X", g_Cfg.steerAxis, sizeof(g_Cfg.steerAxis), g_IniPath);
    g_Cfg.invertSteer     = GetPrivateProfileIntA("Steering", "Invert", 0, g_IniPath) != 0;
    g_Cfg.steerDeadzone   = GetIniFloat("Steering", "Deadzone", 0.01f);
    g_Cfg.wheelRotation   = GetIniFloat("Steering", "WheelRotation", 900.0f);
    g_Cfg.fullLockDegrees = GetIniFloat("Steering", "FullLockDegrees", 360.0f);
    g_Cfg.steerLinearity  = GetIniFloat("Steering", "Linearity", 1.0f);

    GetPrivateProfileStringA("Pedals", "ThrottleAxis", "Y", g_Cfg.throttleAxis, sizeof(g_Cfg.throttleAxis), g_IniPath);
    GetPrivateProfileStringA("Pedals", "BrakeAxis", "RZ", g_Cfg.brakeAxis, sizeof(g_Cfg.brakeAxis), g_IniPath);
    g_Cfg.invertThrottle  = GetPrivateProfileIntA("Pedals", "InvertThrottle", 1, g_IniPath) != 0;
    g_Cfg.invertBrake     = GetPrivateProfileIntA("Pedals", "InvertBrake", 1, g_IniPath) != 0;
    g_Cfg.combinedPedals  = GetPrivateProfileIntA("Pedals", "CombinedPedals", 0, g_IniPath) != 0;
    g_Cfg.pedalDeadzone   = GetIniFloat("Pedals", "Deadzone", 0.04f);

    g_Cfg.ffbStrength     = GetPrivateProfileIntA("ForceFeedback", "Strength", 80, g_IniPath);
    g_Cfg.ffbCentering    = GetPrivateProfileIntA("ForceFeedback", "Centering", 35, g_IniPath);

    WriteLog("INI loaded: Device=%s Gearbox=%d Clutch=%d(%s) HUD=%d Steer=%d Pedals=%d",
             g_Cfg.deviceName, g_Cfg.enableGearbox, g_Cfg.enableClutch, g_Cfg.clutchAxis,
             g_Cfg.enableHUD, g_Cfg.enableSteering, g_Cfg.enablePedals);
}

// ============================================================================
// DirectInput8 Device Setup & Polling
// ============================================================================
static LONG ReadNamedAxis(const DIJOYSTATE2& js, const char* name) {
    if (_stricmp(name, "X") == 0)       return js.lX;
    if (_stricmp(name, "Y") == 0)       return js.lY;
    if (_stricmp(name, "Z") == 0)       return js.lZ;
    if (_stricmp(name, "RX") == 0)      return js.lRx;
    if (_stricmp(name, "RY") == 0)      return js.lRy;
    if (_stricmp(name, "RZ") == 0)      return js.lRz;
    if (_stricmp(name, "SLIDER1") == 0) return js.rglSlider[1];
    return js.rglSlider[0]; // default SLIDER0
}

static BOOL CALLBACK EnumDevicesCallback(const DIDEVICEINSTANCEA* pdidInstance, VOID*) {
    if (g_Cfg.deviceName[0] == '\0' || strstr(pdidInstance->tszProductName, g_Cfg.deviceName) != nullptr) {
        if (SUCCEEDED(g_pDI->CreateDevice(pdidInstance->guidInstance, &g_pWheel, nullptr))) {
            WriteLog("Connected DirectInput device: %s", pdidInstance->tszProductName);
            return DIENUM_STOP;
        }
    }
    return DIENUM_CONTINUE;
}

static void InitFFB() {
    if (!g_Cfg.enableFFB || !g_pWheel) return;

    DWORD rgdwAxes[1] = { DIJOFS_X };
    LONG  rglDirection[1] = { 0 };
    DICONSTANTFORCE cf = { 0 };

    DIEFFECT eff{};
    eff.dwSize                  = sizeof(DIEFFECT);
    eff.dwFlags                 = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    eff.dwDuration              = INFINITE;
    eff.dwGain                  = DI_FFNOMINALMAX;
    eff.dwTriggerButton         = DIEB_NOTRIGGER;
    eff.cAxes                   = 1;
    eff.rgdwAxes                = rgdwAxes;
    eff.rglDirection            = rglDirection;
    eff.cbTypeSpecificParams    = sizeof(DICONSTANTFORCE);
    eff.lpvTypeSpecificParams   = &cf;

    if (SUCCEEDED(g_pWheel->CreateEffect(GUID_ConstantForce, &eff, &g_pFFBEffect, nullptr))) {
        g_pFFBEffect->Start(1, 0);
        WriteLog("Force feedback initialized.");
    } else {
        WriteLog("Force feedback unavailable (continuing without FFB).");
    }
}

static bool EnsureDirectInput() {
    if (g_pWheel) return true;

    HWND hWnd = GetForegroundWindow();
    if (!hWnd) hWnd = FindWindowA(nullptr, "GTA: San Andreas");
    if (!hWnd) return false;

    if (!g_pDI) {
        if (FAILED(DirectInput8Create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION,
                                      IID_IDirectInput8A, (void**)&g_pDI, nullptr))) {
            return false;
        }
    }

    g_pDI->EnumDevices(DI8DEVCLASS_GAMECTRL, EnumDevicesCallback, nullptr, DIEDFL_ATTACHEDONLY);
    if (!g_pWheel) return false;

    if (FAILED(g_pWheel->SetDataFormat(&c_dfDIJoystick2))) {
        g_pWheel->Release();
        g_pWheel = nullptr;
        return false;
    }

    DWORD coopFlags = g_Cfg.enableFFB
        ? (DISCL_FOREGROUND | DISCL_EXCLUSIVE)
        : (DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);

    if (FAILED(g_pWheel->SetCooperativeLevel(hWnd, coopFlags))) {
        g_pWheel->SetCooperativeLevel(hWnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
    }

    DIPROPRANGE diprg{};
    diprg.diph.dwSize       = sizeof(DIPROPRANGE);
    diprg.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    diprg.diph.dwHow        = DIPH_DEVICE;
    diprg.diph.dwObj        = 0;
    diprg.lMin              = 0;
    diprg.lMax              = 65535;
    g_pWheel->SetProperty(DIPROP_RANGE, &diprg.diph);

    g_pWheel->Acquire();
    InitFFB();
    return true;
}

// ============================================================================
// Physics, Gearbox, Clutch, RPM & Optional Steering/Pedals
// ============================================================================
static float Clamp01(float v) {
    return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
}

static void UpdateWheelAndPhysics() {
    DWORD now = GetTickCount();
    float dt = (g_LastTick == 0) ? 0.016f : ((now - g_LastTick) / 1000.0f);
    if (dt > 0.1f) dt = 0.1f;
    g_LastTick = now;

    if (!EnsureDirectInput()) return;

    DIJOYSTATE2 js{};
    HRESULT hr = g_pWheel->Poll();
    if (FAILED(hr)) {
        g_pWheel->Acquire();
        return;
    }
    if (FAILED(g_pWheel->GetDeviceState(sizeof(DIJOYSTATE2), &js))) return;

    // Optional raw axis/button dump for troubleshooting
    if (g_Cfg.logAxes && (now - g_LastAxisLog >= 500)) {
        g_LastAxisLog = now;
        char btns[128] = {0};
        int pos = 0;
        for (int i = 0; i < 32 && pos < 110; ++i) {
            if (js.rgbButtons[i] & 0x80) {
                pos += snprintf(btns + pos, sizeof(btns) - pos, "%d ", i);
            }
        }
        WriteLog("AXES X=%ld Y=%ld Z=%ld RX=%ld RY=%ld RZ=%ld S0=%ld S1=%ld | BTNS: %s",
                 js.lX, js.lY, js.lZ, js.lRx, js.lRy, js.lRz,
                 js.rglSlider[0], js.rglSlider[1], btns[0] ? btns : "none");
    }

    // 1. Read Clutch
    if (g_Cfg.enableClutch) {
        float rawC = static_cast<float>(ReadNamedAxis(js, g_Cfg.clutchAxis)) / 65535.0f;
        g_Clutch = Clamp01(g_Cfg.invertClutch ? (1.0f - rawC) : rawC);
    } else {
        g_Clutch = 0.0f;
    }

    // 2. Read Steering & Pedals (if enabled)
    if (g_Cfg.enableSteering) {
        float rawS = (static_cast<float>(ReadNamedAxis(js, g_Cfg.steerAxis)) - 32767.5f) / 32767.5f;
        if (g_Cfg.invertSteer) rawS = -rawS;
        float ratio = (g_Cfg.fullLockDegrees > 1.0f) ? (g_Cfg.wheelRotation / g_Cfg.fullLockDegrees) : 1.0f;
        rawS *= ratio;
        if (fabsf(rawS) < g_Cfg.steerDeadzone) rawS = 0.0f;
        if (rawS > 1.0f) rawS = 1.0f;
        if (rawS < -1.0f) rawS = -1.0f;
        float sign = (rawS < 0.0f) ? -1.0f : 1.0f;
        g_Steer = sign * powf(fabsf(rawS), g_Cfg.steerLinearity);
    }

    if (g_Cfg.enablePedals) {
        if (g_Cfg.combinedPedals) {
            float comb = (static_cast<float>(ReadNamedAxis(js, g_Cfg.throttleAxis)) - 32767.5f) / 32767.5f;
            if (g_Cfg.invertThrottle) comb = -comb;
            g_Throttle = Clamp01(comb);
            g_Brake    = Clamp01(-comb);
        } else {
            float rawT = static_cast<float>(ReadNamedAxis(js, g_Cfg.throttleAxis)) / 65535.0f;
            float rawB = static_cast<float>(ReadNamedAxis(js, g_Cfg.brakeAxis)) / 65535.0f;
            g_Throttle = Clamp01(g_Cfg.invertThrottle ? (1.0f - rawT) : rawT);
            g_Brake    = Clamp01(g_Cfg.invertBrake    ? (1.0f - rawB) : rawB);
        }
        if (g_Throttle < g_Cfg.pedalDeadzone) g_Throttle = 0.0f;
        if (g_Brake    < g_Cfg.pedalDeadzone) g_Brake    = 0.0f;
    }

    // 3. Read H-Shifter
    if (g_Cfg.enableGearbox) {
        int requestedGear = 0;
        if (g_Cfg.btnReverse >= 0 && g_Cfg.btnReverse < 128 && (js.rgbButtons[g_Cfg.btnReverse] & 0x80)) {
            requestedGear = -1;
        } else {
            for (int b = g_Cfg.btnGearMin; b <= g_Cfg.btnGearMax && b < 128; ++b) {
                if (b >= 0 && (js.rgbButtons[b] & 0x80)) {
                    requestedGear = (b - g_Cfg.btnGearMin) + 1;
                    break;
                }
            }
        }

        if (requestedGear == 0) {
            g_CurrentGear = 0;
        } else if (requestedGear != g_CurrentGear) {
            bool canShift = !g_Cfg.enableClutch || !g_Cfg.requireClutchShift || (g_Clutch >= g_Cfg.clutchBitePoint);
            if (canShift) {
                g_CurrentGear = requestedGear;
            }
        }
    }

    // 4. Apply to player's current vehicle
    uint8_t* vehicle = FindPlayerVehicle(-1, false);
    if (!vehicle) {
        g_SpeedKmh = 0.0f;
        g_CurrentRPM = g_Cfg.idleRPM;
        return;
    }

    // Speed from CVehicle->m_vecMoveSpeed (+0x44)
    float vx = *reinterpret_cast<float*>(vehicle + 0x44);
    float vy = *reinterpret_cast<float*>(vehicle + 0x48);
    float vz = *reinterpret_cast<float*>(vehicle + 0x4C);
    g_SpeedKmh = sqrtf(vx * vx + vy * vy + vz * vz) * 180.0f;

    // Apply steering & pedals to CPad::GetPad(0) (0xB73458) if enabled
    uint8_t* pad0 = reinterpret_cast<uint8_t*>(0xB73458);
    if (g_Cfg.enableSteering) {
        *reinterpret_cast<int16_t*>(pad0 + 0x00) = static_cast<int16_t>(g_Steer * 128.0f);
    }
    if (g_Cfg.enablePedals) {
        *reinterpret_cast<uint8_t*>(pad0 + 0x20) = static_cast<uint8_t>(g_Throttle * 255.0f); // Cross (Gas)
        *reinterpret_cast<uint8_t*>(pad0 + 0x22) = static_cast<uint8_t>(g_Brake * 255.0f);    // Square (Brake)
    }

    // Read effective gas input (either from G27 pedals or keyboard/gamepad)
    float gasInput = g_Cfg.enablePedals
        ? g_Throttle
        : (static_cast<float>(*reinterpret_cast<uint8_t*>(pad0 + 0x20)) / 255.0f);

    bool clutchDisengaged = g_Cfg.enableClutch && (g_Clutch >= g_Cfg.clutchBitePoint);
    bool inNeutral        = g_Cfg.enableGearbox && (g_CurrentGear == 0);

    // Disconnect drive force when in Neutral or clutch is pushed past bite point
    if (inNeutral || clutchDisengaged) {
        *reinterpret_cast<float*>(vehicle + 0x49C) = 0.0f; // m_fGasPedal = 0 (coasts / free-revs)
    } else if (g_Cfg.enableGearbox && g_CurrentGear != 0) {
        // Safely clamp gear index to 0..5 for GTA: SA's m_aGears[6] array
        uint8_t saGear = 1;
        if (g_CurrentGear == -1) {
            saGear = 0;
        } else if (g_CurrentGear >= 5) {
            saGear = 5;
        } else {
            saGear = static_cast<uint8_t>(g_CurrentGear);
        }
        *reinterpret_cast<uint8_t*>(vehicle + 0x4B4) = saGear; // CVehicle->m_nCurrentGear
    }

    // 5. Simulate realistic Tachometer RPM
    static const float kGearSpeedMax[] = { 45.0f, 55.0f, 95.0f, 135.0f, 175.0f, 215.0f, 255.0f, 290.0f };
    float targetRPM = g_Cfg.idleRPM;

    if (inNeutral || clutchDisengaged || !g_Cfg.enableGearbox) {
        // Free-rev smoothly with gas pedal
        targetRPM = g_Cfg.idleRPM + gasInput * (g_Cfg.redlineRPM - g_Cfg.idleRPM);
    } else {
        int idx = (g_CurrentGear == -1) ? 0 : ((g_CurrentGear > 7) ? 7 : g_CurrentGear);
        float maxSpdForGear = kGearSpeedMax[idx];
        float wheelRPM = g_Cfg.idleRPM + (g_SpeedKmh / maxSpdForGear) * (g_Cfg.redlineRPM - g_Cfg.idleRPM);
        // Blend partial clutch slip near bite point
        float slip = g_Cfg.enableClutch ? Clamp01(g_Clutch / g_Cfg.clutchBitePoint) : 0.0f;
        float freeRPM = g_Cfg.idleRPM + gasInput * (g_Cfg.redlineRPM - g_Cfg.idleRPM);
        targetRPM = wheelRPM * (1.0f - slip * 0.4f) + freeRPM * (slip * 0.4f);
    }

    if (targetRPM > g_Cfg.redlineRPM) targetRPM = g_Cfg.redlineRPM;
    if (targetRPM < g_Cfg.idleRPM)    targetRPM = g_Cfg.idleRPM;

    // Smooth needle response
    float lerpRate = (targetRPM > g_CurrentRPM) ? 14.0f : 9.0f;
    g_CurrentRPM += (targetRPM - g_CurrentRPM) * Clamp01(lerpRate * dt);

    // 6. Basic FFB centering spring (if enabled)
    if (g_Cfg.enableFFB && g_pFFBEffect) {
        float speedFactor = Clamp01(g_SpeedKmh / 120.0f);
        float gain = (g_Cfg.ffbStrength / 100.0f) * (g_Cfg.ffbCentering / 100.0f) * (0.35f + 0.65f * speedFactor);
        LONG force = static_cast<LONG>(-g_Steer * gain * DI_FFNOMINALMAX);
        if (force > DI_FFNOMINALMAX)  force = DI_FFNOMINALMAX;
        if (force < -DI_FFNOMINALMAX) force = -DI_FFNOMINALMAX;

        DICONSTANTFORCE cf = { force };
        DIEFFECT eff{};
        eff.dwSize = sizeof(DIEFFECT);
        eff.cbTypeSpecificParams = sizeof(DICONSTANTFORCE);
        eff.lpvTypeSpecificParams = &cf;
        g_pFFBEffect->SetParameters(&eff, DIEP_TYPESPECIFICPARAMS);
    }
}

// ============================================================================
// Native On-Screen HUD (Gear + Speedometer + RPM Bar + Clutch Bar)
// ============================================================================
static void DrawHudText(float x, float y, float scaleW, float scaleH, CRGBA color, short style, const char* text) {
    CFont_SetBackground(false, false);
    CFont_SetFontStyle(style);
    CFont_SetScale(scaleW, scaleH);
    CFont_SetColor(color);
    CFont_SetOrientation(1); // Left align
    CFont_SetDropShadowPosition(1);
    CFont_SetDropColor(CRGBA(0, 0, 0, 220));
    CFont_SetProportional(true);
    CFont_SetWrapx(2000.0f);
    CFont_PrintString(x, y, text);
}

static void DrawCustomHUD() {
    if (!g_Cfg.enableHUD) return;

    uint8_t* vehicle = FindPlayerVehicle(-1, false);
    if (!vehicle) return;

    float scrW = static_cast<float>(*reinterpret_cast<int*>(0xC17044));
    float scrH = static_cast<float>(*reinterpret_cast<int*>(0xC17048));
    if (scrW <= 0.0f || scrH <= 0.0f) return;

    float x = g_Cfg.hudX * scrW;
    float y = g_Cfg.hudY * scrH;
    float boxW = scrW * 0.165f;
    float boxH = scrH * 0.145f;

    // Translucent dark backdrop panel
    CSprite2d_DrawRect(CRect{ x - 10.0f, y - 8.0f, x + boxW, y + boxH }, CRGBA(12, 14, 18, 175));

    // 1. Gear readout
    char gearStr[8] = "N";
    if (g_CurrentGear == -1) {
        strcpy(gearStr, "R");
    } else if (g_CurrentGear > 0) {
        snprintf(gearStr, sizeof(gearStr), "%d", g_CurrentGear);
    }

    float rpmRatio = Clamp01((g_CurrentRPM - g_Cfg.idleRPM) / (g_Cfg.redlineRPM - g_Cfg.idleRPM));
    CRGBA gearColor = (rpmRatio >= 0.90f)
        ? CRGBA(255, 65, 65, 255)
        : ((g_CurrentGear == 0) ? CRGBA(180, 190, 205, 255) : CRGBA(255, 255, 255, 255));

    DrawHudText(x, y - 4.0f, 1.15f * (scrW / 1280.0f), 2.15f * (scrH / 720.0f), gearColor, 2, gearStr);

    // 2. Speedometer readout
    float displaySpeed = g_Cfg.useMPH ? (g_SpeedKmh * 0.621371f) : g_SpeedKmh;
    char speedStr[32] = {0};
    snprintf(speedStr, sizeof(speedStr), "%.0f %s", displaySpeed, g_Cfg.useMPH ? "MPH" : "KM/H");
    DrawHudText(x + boxW * 0.28f, y + 4.0f, 0.58f * (scrW / 1280.0f), 1.25f * (scrH / 720.0f),
                CRGBA(235, 240, 245, 255), 1, speedStr);

    // 3. RPM numeric + bar
    char rpmStr[32] = {0};
    snprintf(rpmStr, sizeof(rpmStr), "%.0f RPM", g_CurrentRPM);
    DrawHudText(x, y + boxH * 0.42f, 0.42f * (scrW / 1280.0f), 0.90f * (scrH / 720.0f),
                CRGBA(200, 205, 215, 255), 1, rpmStr);

    float barX = x;
    float barY = y + boxH * 0.60f;
    float barW = boxW - 14.0f;
    float barH = 7.0f * (scrH / 720.0f);

    CSprite2d_DrawRect(CRect{ barX, barY, barX + barW, barY + barH }, CRGBA(45, 50, 60, 220));
    CRGBA rpmBarColor = (rpmRatio >= 0.88f)
        ? CRGBA(255, 55, 55, 255)
        : ((rpmRatio >= 0.68f) ? CRGBA(255, 200, 45, 255) : CRGBA(70, 215, 115, 255));
    CSprite2d_DrawRect(CRect{ barX, barY, barX + barW * rpmRatio, barY + barH }, rpmBarColor);

    // 4. Clutch bar (helpful to verify clutch travel & bite point live)
    if (g_Cfg.enableClutch) {
        char clutchStr[32] = {0};
        snprintf(clutchStr, sizeof(clutchStr), "CLUTCH %.0f%%", g_Clutch * 100.0f);
        DrawHudText(x, y + boxH * 0.72f, 0.36f * (scrW / 1280.0f), 0.80f * (scrH / 720.0f),
                    CRGBA(165, 185, 215, 255), 1, clutchStr);

        float cBarY = y + boxH * 0.88f;
        float cBarH = 5.0f * (scrH / 720.0f);
        CSprite2d_DrawRect(CRect{ barX, cBarY, barX + barW, cBarY + cBarH }, CRGBA(45, 50, 60, 220));
        CRGBA clutchColor = (g_Clutch >= g_Cfg.clutchBitePoint)
            ? CRGBA(80, 185, 255, 255)
            : CRGBA(140, 155, 175, 255);
        CSprite2d_DrawRect(CRect{ barX, cBarY, barX + barW * g_Clutch, cBarY + cBarH }, clutchColor);

        // Bite point tick mark
        float biteX = barX + barW * Clamp01(g_Cfg.clutchBitePoint);
        CSprite2d_DrawRect(CRect{ biteX - 1.0f, cBarY - 2.0f, biteX + 1.0f, cBarY + cBarH + 2.0f },
                           CRGBA(255, 255, 255, 230));
    }

    CFont_DrawFonts();
}

// ============================================================================
// Main Render Loop Hook (0x53E4FF -> CHud::Draw)
// ============================================================================
static void __cdecl Hook_CHudDraw() {
    if (g_OrigCHudDraw) {
        reinterpret_cast<void(__cdecl*)()>(g_OrigCHudDraw)();
    }
    UpdateWheelAndPhysics();
    DrawCustomHUD();
}

static void InstallHook() {
    // Verify GTA: SA 1.0 US CALL instruction at 0x53E4FF (E8 <rel32> -> 0x58FAE0)
    const uintptr_t kHookAddr = 0x53E4FF;
    if (*reinterpret_cast<uint8_t*>(kHookAddr) != 0xE8) {
        WriteLog("ERROR: Unexpected opcode at 0x53E4FF (not GTA: SA 1.0 US). Hook aborted safely.");
        return;
    }

    int32_t origRel = *reinterpret_cast<int32_t*>(kHookAddr + 1);
    g_OrigCHudDraw = (kHookAddr + 5) + origRel;

    DWORD oldProt = 0;
    if (VirtualProtect(reinterpret_cast<void*>(kHookAddr), 5, PAGE_EXECUTE_READWRITE, &oldProt)) {
        int32_t newRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&Hook_CHudDraw) - (kHookAddr + 5));
        *reinterpret_cast<int32_t*>(kHookAddr + 1) = newRel;
        VirtualProtect(reinterpret_cast<void*>(kHookAddr), 5, oldProt, &oldProt);
        WriteLog("Hook installed at 0x53E4FF (original target: 0x%08X).", static_cast<unsigned int>(g_OrigCHudDraw));
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        LoadIni();
        InstallHook();
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        if (g_pFFBEffect) {
            g_pFFBEffect->Stop();
            g_pFFBEffect->Release();
            g_pFFBEffect = nullptr;
        }
        if (g_pWheel) {
            g_pWheel->Unacquire();
            g_pWheel->Release();
            g_pWheel = nullptr;
        }
        if (g_pDI) {
            g_pDI->Release();
            g_pDI = nullptr;
        }
    }
    return TRUE;
}
