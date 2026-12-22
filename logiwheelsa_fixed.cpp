// ============================================================================
// LogiWheelSA - GTA SA 1.0 US Steering Wheel ASI Mod (Logitech G27)
// ============================================================================
// Build: GitHub Actions (Bignoob669/gta-sa-gearbox), Release Win32
// Features in this build:
//   - Cars-only filter (CVehicle::m_nVehicleSubClass 0x594: Automobile & Monster Truck)
//   - Built-in Vice City camera lock (CCamera::Restore 0x50B930, F9 toggle)
//   - Engine ignition (G27 Profiler Button 4 -> rgbButtons[3]) & realistic stalling
//   - Drivetrain-aware clutch kick (RWD / AWD / FWD from handling.cfg driveType)
//   - Handling-driven gear counts & gear speed caps (m_pHandlingData 0x384)
//   - Dynamic FFB (impact jolt + rumble + speed-scaled self-aligning pull)
//   - Initial D Arcade-style smooth D3D9 HUD (circular RPM, KM/H, C/B/T bars, H-gate)
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800

#include <windows.h>
#include <dinput.h>
#include <d3d9.h>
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
#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "gdi32.lib")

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

    // Camera (plugin-sdk verified for 1.0 US)
    static constexpr uintptr_t ADDR_THE_CAMERA        = 0xB6F028; // CCamera TheCamera
    static constexpr uintptr_t ADDR_CAM_RESTORE       = 0x50B930; // CCamera::Restore() __thiscall
    static constexpr uintptr_t ADDR_CAM_RESTORE_JUMP  = 0x50BAB0; // CCamera::RestoreWithJumpCut() __thiscall

    static constexpr uintptr_t ADDR_HWND_PS           = 0xC17054;
    static constexpr uintptr_t ADDR_D3D_HWND          = 0xC97C1C; // DirectX HWND copy
    static constexpr uintptr_t ADDR_D3D_DEVICE        = 0xC97C28; // IDirect3DDevice9**
    static constexpr uintptr_t ADDR_GAME_PAUSED       = 0xB7CB48;
    static constexpr uintptr_t ADDR_USER_PAUSED       = 0xB7CB49;
    static constexpr uintptr_t ADDR_MENU_ACTIVE       = 0xBA67A4;

    // CVehicle / CPhysical offsets (plugin-sdk verified for 1.0 US)
    static constexpr uintptr_t VEH_MATRIX_PTR         = 0x14;     // CMatrixLink* (right=+0x00, forward=+0x10, pos=+0x30)
    static constexpr uintptr_t VEH_MOVE_SPEED         = 0x44;     // CVector (float x, y, z)
    static constexpr uintptr_t VEH_TURN_SPEED         = 0x50;     // CVector (float x, y, z) angular velocity
    static constexpr uintptr_t VEH_STEER_ANGLE        = 0x494;    // float (radians; + = left, - = right)
    static constexpr uintptr_t VEH_GAS_PEDAL          = 0x49C;    // float (-1.0 reverse .. +1.0 forward)
    static constexpr uintptr_t VEH_BRAKE_PEDAL        = 0x4A0;    // float (0.0 .. 1.0)
    static constexpr uintptr_t VEH_HANDLING_PTR       = 0x384;    // tHandlingData* (plugin-sdk verified)
    static constexpr uintptr_t VEH_SUBCLASS           = 0x594;    // uint32_t m_nVehicleSubClass (0=Auto, 1=MonsterTruck)
    static constexpr uintptr_t HANDLING_TRANS_BASE    = 0x30;     // cTransmission inside tHandlingData
    static constexpr uintptr_t TRANS_DRIVE_TYPE       = 0x48;     // char 'F', 'R', '4'
    static constexpr uintptr_t TRANS_ENGINE_TYPE      = 0x49;     // char 'P', 'D', 'E'
    static constexpr uintptr_t TRANS_NUM_GEARS        = 0x4A;     // uint8_t (1..6)
    static constexpr uintptr_t TRANS_MAX_GEAR_VEL     = 0x58;     // float (0x30+0x58=0x88)

    // eVehicleType subclass values
    static constexpr uint32_t VEHICLE_AUTOMOBILE      = 0;
    static constexpr uint32_t VEHICLE_MTRUCK          = 1;

    using GetPad_t        = void* (__cdecl*)(int padNum);
    using FindPlayerVeh_t = void* (__cdecl*)(int playerId, bool bIncludeRemote);
    using CamVoidFn_t     = void  (__thiscall*)(void* thisPtr);

    static inline void* GetPad0() {
        return reinterpret_cast<GetPad_t>(ADDR_CPAD_GETPAD)(0);
    }
    static inline void* FindPlayerVehicle() {
        return reinterpret_cast<FindPlayerVeh_t>(ADDR_FIND_PLAYER_VEH)(-1, false);
    }
    static inline bool IsSupportedCar(void* veh) {
        if (!veh) return false;
        uint32_t sub = *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(veh) + VEH_SUBCLASS);
        return (sub == VEHICLE_AUTOMOBILE || sub == VEHICLE_MTRUCK);
    }
    static inline void RestoreCameraBehindVehicle() {
        reinterpret_cast<CamVoidFn_t>(ADDR_CAM_RESTORE)(reinterpret_cast<void*>(ADDR_THE_CAMERA));
    }
    static inline IDirect3DDevice9* GetD3DDevice() {
        return *reinterpret_cast<IDirect3DDevice9**>(ADDR_D3D_DEVICE);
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
        HWND h = *reinterpret_cast<HWND*>(ADDR_D3D_HWND);
        if (h && IsWindow(h)) return h;
        h = *reinterpret_cast<HWND*>(ADDR_HWND_PS);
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
// Telemetry Snapshot
// ============================================================================
struct WheelTelemetry {
    bool  deviceReady;
    bool  inVehicle;    // True ONLY when inside a supported car (not heli/bike/boat/plane/train)
    bool  engineOn;
    bool  engineStalled;
    bool  camLockActive;
    char  driveType;    // 'R', '4', 'F'
    float steer;        // -1.0 (left) .. +1.0 (right)
    float throttle;     //  0.0 ..  1.0 (raw pedal)
    float appliedGas;   // -1.0 ..  1.0 (after gearbox / speed cap / ignition)
    float brake;        //  0.0 ..  1.0 (raw pedal)
    float appliedBrake; //  0.0 ..  1.0 (softened + anti-reverse at stop)
    float clutch;       //  0.0 ..  1.0
    int   gear;         // -1 = R, 0 = N, 1..6 = forward gears
    int   maxGears;     // 1..6 from vehicle handling data
    float speedKmh;
    float gearMaxKmh;
    float rpmNorm;      // 0.0 .. 1.0 arcade tachometer
    bool  hitLimiter;
    bool  ffbTestActive;
    bool  clutchKickActive;
    float gLat;         // Lateral G (-1.5 .. +1.5, + = right)
    float gLon;         // Longitudinal G (-1.5 .. +1.5, + = accel)
    float boostBar;     // Live turbo pressure (-0.4 vac .. +MaxBoostBar)
    float boostNorm;    // 0.0 .. 1.0 gauge sweep
};

static WheelTelemetry g_telemetry = {};

extern "C" __declspec(dllexport) WheelTelemetry GetWheelTelemetry() {
    return g_telemetry;
}

// ============================================================================
// Configuration (LogiWheelSA.ini)
// ============================================================================
struct Config {
    bool        enabled               = true;
    bool        log                   = true;
    bool        logAxes               = true;
    int         logAxesIntervalMs     = 500;
    bool        logButtonEvents       = true;
    std::string deviceName            = "G27";

    std::string steerAxis             = "X";
    bool        steerInvert           = false;
    float       steerDeadzone         = 0.01f;
    float       wheelRotation         = 900.0f;
    float       fullLockDegrees       = 360.0f;
    float       steerLinearity        = 1.0f;
    float       maxSteerAngleRad      = 0.61f;

    std::string throttleAxis          = "Y";
    std::string brakeAxis             = "RZ";
    bool        invertThrottle        = true;
    bool        invertBrake           = true;
    bool        combinedPedals        = false;
    float       pedalDeadzone         = 0.04f;
    float       throttleGamma         = 1.0f;
    float       brakeGamma            = 1.8f;
    float       brakeStrength         = 0.50f;

    bool        clutchEnabled         = true;
    std::string clutchAxis            = "SL1";
    bool        invertClutch          = true;
    float       clutchDeadzone        = 0.05f;
    float       clutchBitePoint       = 0.35f;

    int btnHandbrake                  = 0;
    int btnHorn                       = -1;
    int btnFireNitro                  = 2;
    int btnEnterExit                  = -1;
    int btnHydraulics                 = 1;
    int btnCamera                     = -1;

    bool  gearboxEnabled              = true;
    bool  directVehicleWrite          = true;
    bool  neutralBlocksThrottle       = true;
    bool  requireClutchForShift       = true;
    bool  blockNativeJoystickAxes     = true;
    bool  lockCarCamera               = true;
    int   cameraLockToggleVK          = VK_F9; // 120
    int   btnGear1                    = 8;
    int   btnGear2                    = 9;
    int   btnGear3                    = 10;
    int   btnGear4                    = 11;
    int   btnGear5                    = 12;
    int   btnGear6                    = 13;
    int   btnGearReverse              = 14;
    float gearMaxKmh[7]               = { 0.0f, 45.0f, 85.0f, 125.0f, 165.0f, 205.0f, 250.0f };
    float reverseMaxKmh               = 35.0f;

    // Engine ignition & stalling
    bool  requireIgnition             = true;
    int   btnIgnition                 = 3;    // Button 4 in Logitech G27 Profiler (0-based = 3)
    int   ignitionKeyVK               = 0;    // Optional keyboard VK (71 = 'G')
    bool  requireNeutralOrClutchStart = true;
    bool  enableStalling              = true;
    float stallSpeedKmh               = 4.0f;

    // Clutch kick
    bool  clutchKickEnabled           = true;
    float clutchKickStrength          = 1.0f;
    float clutchKickYawStrength       = 0.035f;

    // Turbo Boost Gauge
    bool  turboEnabled                = true;
    float turboMaxBar                 = 1.2f;
    float turboSpoolRpm               = 0.36f;
    float turboBoostPower             = 0.20f; // Extra throttle multiplier at full boost (0 = visual only)

    bool  ffbEnabled                  = true;
    bool  exclusiveMode               = true;
    int   ffbStrength                 = 100;
    int   ffbCentering                = 35;
    int   ffbCenteringSpeedGain       = 45;
    int   ffbDamper                   = 15;
    int   ffbOnFootCentering          = 20;

    bool  hudEnabled                  = true;
    int   hudOffsetRight              = 24;
    int   hudOffsetBottom             = 24;
    float hudScale                    = 1.0f;

    int ffbTestHotkeyVK               = VK_F10;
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
static std::string ReadIniStr(const char* s, const char* k, const char* d) {
    char buf[256] = {};
    GetPrivateProfileStringA(s, k, d, buf, sizeof(buf), g_iniPath.c_str());
    return std::string(buf);
}
static int ReadIniInt(const char* s, const char* k, int d) {
    return GetPrivateProfileIntA(s, k, d, g_iniPath.c_str());
}
static bool ReadIniBool(const char* s, const char* k, bool d) {
    return ReadIniInt(s, k, d ? 1 : 0) != 0;
}
static float ReadIniFloat(const char* s, const char* k, float d) {
    char defBuf[64];
    sprintf_s(defBuf, "%.4f", d);
    return static_cast<float>(atof(ReadIniStr(s, k, defBuf).c_str()));
}
static int ParseButtonToken(const std::string& tok, int defVal) {
    if (tok.empty()) return defVal;
    if (_stricmp(tok.c_str(), "NONE") == 0) return -1;
    if (_strnicmp(tok.c_str(), "POV_", 4) == 0) return -2;
    return atoi(tok.c_str());
}

static bool g_camLockActive = true;

static void LoadConfig() {
    g_cfg.enabled               = ReadIniBool("General", "Enabled", true);
    g_cfg.log                   = ReadIniBool("General", "Log", true);
    g_cfg.logAxes               = ReadIniBool("General", "LogAxes", true);
    g_cfg.logAxesIntervalMs     = ReadIniInt("General", "LogAxesIntervalMs", 500);
    g_cfg.logButtonEvents       = ReadIniBool("General", "LogButtonEvents", true);
    g_cfg.deviceName            = ReadIniStr("General", "DeviceName", "G27");

    g_cfg.steerAxis             = ReadIniStr("Steering", "Axis", "X");
    g_cfg.steerInvert           = ReadIniBool("Steering", "Invert", false);
    g_cfg.steerDeadzone         = ReadIniFloat("Steering", "Deadzone", 0.01f);
    g_cfg.wheelRotation         = ReadIniFloat("Steering", "WheelRotation", 900.0f);
    g_cfg.fullLockDegrees       = ReadIniFloat("Steering", "FullLockDegrees", 360.0f);
    g_cfg.steerLinearity        = ReadIniFloat("Steering", "Linearity", 1.0f);
    g_cfg.maxSteerAngleRad      = ReadIniFloat("Steering", "MaxSteerAngleRad", 0.61f);

    g_cfg.throttleAxis          = ReadIniStr("Pedals", "ThrottleAxis", "Y");
    g_cfg.brakeAxis             = ReadIniStr("Pedals", "BrakeAxis", "RZ");
    g_cfg.invertThrottle        = ReadIniBool("Pedals", "InvertThrottle", true);
    g_cfg.invertBrake           = ReadIniBool("Pedals", "InvertBrake", true);
    g_cfg.combinedPedals        = ReadIniBool("Pedals", "CombinedPedals", false);
    g_cfg.pedalDeadzone         = ReadIniFloat("Pedals", "Deadzone", 0.04f);
    g_cfg.throttleGamma         = ReadIniFloat("Pedals", "ThrottleGamma", 1.0f);
    g_cfg.brakeGamma            = ReadIniFloat("Pedals", "BrakeGamma", 1.8f);
    g_cfg.brakeStrength         = ReadIniFloat("Pedals", "BrakeStrength", 0.50f);

    g_cfg.clutchEnabled         = ReadIniBool("Clutch", "Enabled", true);
    g_cfg.clutchAxis            = ReadIniStr("Clutch", "Axis", "SL1");
    g_cfg.invertClutch          = ReadIniBool("Clutch", "Invert", true);
    g_cfg.clutchDeadzone        = ReadIniFloat("Clutch", "Deadzone", 0.05f);
    g_cfg.clutchBitePoint       = ReadIniFloat("Clutch", "BitePoint", 0.35f);

    g_cfg.btnHandbrake          = ParseButtonToken(ReadIniStr("Buttons", "Handbrake", "0"), 0);
    g_cfg.btnHorn               = ParseButtonToken(ReadIniStr("Buttons", "Horn", "NONE"), -1);
    g_cfg.btnFireNitro          = ParseButtonToken(ReadIniStr("Buttons", "FireNitro", "2"), 2);
    g_cfg.btnEnterExit          = ParseButtonToken(ReadIniStr("Buttons", "EnterExit", "NONE"), -1);
    g_cfg.btnHydraulics         = ParseButtonToken(ReadIniStr("Buttons", "Hydraulics", "1"), 1);
    g_cfg.btnCamera             = ParseButtonToken(ReadIniStr("Buttons", "Camera", "NONE"), -1);

    g_cfg.gearboxEnabled        = ReadIniBool("Gearbox", "Enabled", true);
    g_cfg.directVehicleWrite    = ReadIniBool("Gearbox", "DirectVehicleWrite", true);
    g_cfg.neutralBlocksThrottle = ReadIniBool("Gearbox", "NeutralBlocksThrottle", true);
    g_cfg.requireClutchForShift = ReadIniBool("Gearbox", "RequireClutch", true);
    g_cfg.blockNativeJoystickAxes = ReadIniBool("Gearbox", "BlockNativeJoystickAxes", true);
    g_cfg.lockCarCamera           = ReadIniBool("Gearbox", "LockCarCamera", true);
    g_cfg.cameraLockToggleVK      = ReadIniInt("Gearbox", "CameraLockToggleVK", VK_F9);
    g_cfg.btnGear1              = ReadIniInt("Gearbox", "Gear1Button", 8);
    g_cfg.btnGear2              = ReadIniInt("Gearbox", "Gear2Button", 9);
    g_cfg.btnGear3              = ReadIniInt("Gearbox", "Gear3Button", 10);
    g_cfg.btnGear4              = ReadIniInt("Gearbox", "Gear4Button", 11);
    g_cfg.btnGear5              = ReadIniInt("Gearbox", "Gear5Button", 12);
    g_cfg.btnGear6              = ReadIniInt("Gearbox", "Gear6Button", 13);
    g_cfg.btnGearReverse        = ReadIniInt("Gearbox", "ReverseButton", 14);
    g_cfg.gearMaxKmh[1]         = ReadIniFloat("Gearbox", "Gear1MaxKmh", 45.0f);
    g_cfg.gearMaxKmh[2]         = ReadIniFloat("Gearbox", "Gear2MaxKmh", 85.0f);
    g_cfg.gearMaxKmh[3]         = ReadIniFloat("Gearbox", "Gear3MaxKmh", 125.0f);
    g_cfg.gearMaxKmh[4]         = ReadIniFloat("Gearbox", "Gear4MaxKmh", 165.0f);
    g_cfg.gearMaxKmh[5]         = ReadIniFloat("Gearbox", "Gear5MaxKmh", 205.0f);
    g_cfg.gearMaxKmh[6]         = ReadIniFloat("Gearbox", "Gear6MaxKmh", 250.0f);
    g_cfg.reverseMaxKmh         = ReadIniFloat("Gearbox", "ReverseMaxKmh", 35.0f);

    g_cfg.requireIgnition             = ReadIniBool("Engine", "RequireIgnition", true);
    g_cfg.btnIgnition                 = ParseButtonToken(ReadIniStr("Engine", "IgnitionButton", "3"), 3);
    g_cfg.ignitionKeyVK               = ReadIniInt("Engine", "IgnitionKeyVK", 0);
    g_cfg.requireNeutralOrClutchStart = ReadIniBool("Engine", "RequireNeutralOrClutchToStart", true);
    g_cfg.enableStalling              = ReadIniBool("Engine", "EnableStalling", true);
    g_cfg.stallSpeedKmh               = ReadIniFloat("Engine", "StallSpeedKmh", 4.0f);

    g_cfg.clutchKickEnabled     = ReadIniBool("ClutchKick", "Enabled", true);
    g_cfg.clutchKickStrength    = ReadIniFloat("ClutchKick", "Strength", 1.0f);
    g_cfg.clutchKickYawStrength = ReadIniFloat("ClutchKick", "YawStrength", 0.035f);

    g_cfg.turboEnabled          = ReadIniBool("Turbo", "Enabled", true);
    g_cfg.turboMaxBar           = ReadIniFloat("Turbo", "MaxBoostBar", 1.2f);
    g_cfg.turboSpoolRpm         = ReadIniFloat("Turbo", "SpoolRpm", 0.36f);
    g_cfg.turboBoostPower       = ReadIniFloat("Turbo", "BoostPower", 0.20f);

    g_cfg.ffbEnabled            = ReadIniBool("ForceFeedback", "Enabled", true);
    g_cfg.exclusiveMode         = ReadIniBool("ForceFeedback", "ExclusiveMode", true);
    g_cfg.ffbStrength           = ReadIniInt("ForceFeedback", "Strength", 100);
    g_cfg.ffbCentering          = ReadIniInt("ForceFeedback", "Centering", 35);
    g_cfg.ffbCenteringSpeedGain = ReadIniInt("ForceFeedback", "CenteringSpeedGain", 45);
    g_cfg.ffbDamper             = ReadIniInt("ForceFeedback", "Damper", 15);
    g_cfg.ffbOnFootCentering    = ReadIniInt("ForceFeedback", "OnFootCentering", 20);

    g_cfg.hudEnabled            = ReadIniBool("HUD", "Enabled", true);
    g_cfg.hudOffsetRight        = ReadIniInt("HUD", "OffsetRight", 24);
    g_cfg.hudOffsetBottom       = ReadIniInt("HUD", "OffsetBottom", 24);
    g_cfg.hudScale              = ReadIniFloat("HUD", "Scale", 1.0f);

    g_cfg.ffbTestHotkeyVK       = ReadIniInt("Debug", "FFBTestHotkeyVK", VK_F10);

    g_camLockActive = g_cfg.lockCarCamera;
}

// ============================================================================
// DirectInput 8 Device & FFB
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

static bool                 g_ffbTestRunning = false;
static DWORD                g_ffbTestStart   = 0;
static bool                 g_prevTestKey    = false;
static bool                 g_prevCamLockKey = false;

static void ReleaseFFB() {
    if (g_fxSpring)   { g_fxSpring->Release();   g_fxSpring   = nullptr; }
    if (g_fxDamper)   { g_fxDamper->Release();   g_fxDamper   = nullptr; }
    if (g_fxConstant) { g_fxConstant->Release(); g_fxConstant = nullptr; }
    if (g_fxRumble)   { g_fxRumble->Release();   g_fxRumble   = nullptr; }
}

static BOOL CALLBACK EnumWheelCallback(LPCDIDEVICEINSTANCE lpddi, LPVOID pvRef) {
    auto* foundGuid = reinterpret_cast<GUID*>(pvRef);
    LogMsg("DI Device: \"%s\" (instance: \"%s\")", lpddi->tszProductName, lpddi->tszInstanceName);
    if (g_cfg.deviceName.empty() ||
        strstr(lpddi->tszProductName, g_cfg.deviceName.c_str()) != nullptr ||
        strstr(lpddi->tszInstanceName, g_cfg.deviceName.c_str()) != nullptr) {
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

    DICONDITION springCond = {};
    springCond.lPositiveCoefficient = 5000;
    springCond.lNegativeCoefficient = 5000;
    springCond.dwPositiveSaturation = 10000;
    springCond.dwNegativeSaturation = 10000;
    DIEFFECT eff = {};
    eff.dwSize                = sizeof(DIEFFECT);
    eff.dwFlags               = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    eff.dwDuration            = INFINITE;
    eff.dwGain                = DI_FFNOMINALMAX;
    eff.dwTriggerButton       = DIEB_NOTRIGGER;
    eff.cAxes                 = 1;
    eff.rgdwAxes              = rgdwAxes;
    eff.rglDirection          = rglDir;
    eff.cbTypeSpecificParams  = sizeof(DICONDITION);
    eff.lpvTypeSpecificParams = &springCond;
    HRESULT hr = g_wheel->CreateEffect(GUID_Spring, &eff, &g_fxSpring, nullptr);
    LogMsg("CreateEffect(Spring) hr=0x%08lX", hr);
    if (g_fxSpring) g_fxSpring->Start(1, 0);

    DICONDITION damperCond = {};
    damperCond.lPositiveCoefficient = g_cfg.ffbDamper * 100;
    damperCond.lNegativeCoefficient = g_cfg.ffbDamper * 100;
    damperCond.dwPositiveSaturation = 10000;
    damperCond.dwNegativeSaturation = 10000;
    eff.lpvTypeSpecificParams = &damperCond;
    hr = g_wheel->CreateEffect(GUID_Damper, &eff, &g_fxDamper, nullptr);
    LogMsg("CreateEffect(Damper) hr=0x%08lX", hr);
    if (g_fxDamper) g_fxDamper->Start(1, 0);

    DICONSTANTFORCE cf = { 0 };
    eff.cbTypeSpecificParams  = sizeof(DICONSTANTFORCE);
    eff.lpvTypeSpecificParams = &cf;
    hr = g_wheel->CreateEffect(GUID_ConstantForce, &eff, &g_fxConstant, nullptr);
    LogMsg("CreateEffect(ConstantForce) hr=0x%08lX", hr);
    if (g_fxConstant) g_fxConstant->Start(1, 0);

    DIPERIODIC per = {};
    per.dwPeriod = 50000;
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
// Axis & Pedal Normalization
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
    float raw = std::clamp(static_cast<float>(GetRawAxis(g_cfg.steerAxis)) / 32767.0f, -1.0f, 1.0f);
    if (g_cfg.steerInvert) raw = -raw;
    float lockScale = g_cfg.wheelRotation / std::max(90.0f, g_cfg.fullLockDegrees);
    float val = std::clamp(raw * lockScale, -1.0f, 1.0f);
    float mag = fabsf(val);
    if (mag < g_cfg.steerDeadzone) return 0.0f;
    mag = (mag - g_cfg.steerDeadzone) / (1.0f - g_cfg.steerDeadzone);
    mag = powf(std::clamp(mag, 0.0f, 1.0f), g_cfg.steerLinearity);
    return (val < 0.0f) ? -mag : mag;
}

static float NormalizePedal(const std::string& axisName, bool invert, float deadzone, float gamma) {
    float norm = std::clamp((static_cast<float>(GetRawAxis(axisName)) + 32768.0f) / 65535.0f, 0.0f, 1.0f);
    if (invert) norm = 1.0f - norm;
    if (norm < deadzone) return 0.0f;
    norm = (norm - deadzone) / (1.0f - deadzone);
    return powf(std::clamp(norm, 0.0f, 1.0f), gamma);
}

static bool IsButtonDown(int idx) {
    return (idx >= 0 && idx < 128) && ((g_state.rgbButtons[idx] & 0x80) != 0);
}
static bool IsButtonJustPressed(int idx) {
    return (idx >= 0 && idx < 128) &&
           ((g_state.rgbButtons[idx] & 0x80) != 0) &&
           ((g_prevButtons[idx] & 0x80) == 0);
}

// ============================================================================
// FFB Update & Stepped Debug Test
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

static void UpdateFFB(bool inCar, float speedKmh) {
    if (!g_cfg.ffbEnabled || !g_wheel) return;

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
        if (elapsed < 1000)      { SetSpringGain(6500); SetConstantForce(0); }
        else if (elapsed < 2000) { SetSpringGain(0);    SetConstantForce(-4500); }
        else if (elapsed < 3000) { SetConstantForce(4500); }
        else if (elapsed < 4000) { SetConstantForce(0); if (elapsed < 3080) TriggerRumble(6000, 800); }
        else { g_ffbTestRunning = false; SetConstantForce(0); LogMsg("FFB DEBUG TEST finished."); }
        return;
    }

    float baseSpring = inCar
        ? (g_cfg.ffbCentering + std::min(1.0f, speedKmh / 140.0f) * g_cfg.ffbCenteringSpeedGain)
        : static_cast<float>(g_cfg.ffbOnFootCentering);

    static bool  s_hasPrevVel   = false;
    static float s_prevVx       = 0.0f;
    static float s_prevVy       = 0.0f;
    static float s_prevVz       = 0.0f;
    static float s_prevSpeedKmh = 0.0f;
    static DWORD s_lastTick     = 0;
    static float s_impactForce  = 0.0f;
    static DWORD s_lastRumbleMs = 0;

    DWORD now = GetTickCount();
    float dt = (s_lastTick > 0) ? std::clamp((now - s_lastTick) / 1000.0f, 0.004f, 0.1f) : 0.016f;
    s_lastTick = now;

    float constForce = 0.0f;
    float strengthScale = std::clamp(static_cast<float>(g_cfg.ffbStrength) / 100.0f, 0.0f, 2.0f);

    if (inCar) {
        void* veh = GTASA::FindPlayerVehicle();
        if (veh && GTASA::IsSupportedCar(veh)) {
            uintptr_t v = reinterpret_cast<uintptr_t>(veh);
            float vx = *reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED + 0);
            float vy = *reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED + 4);
            float vz = *reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED + 8);
            float steerRad = *reinterpret_cast<float*>(v + GTASA::VEH_STEER_ANGLE);

            if (s_hasPrevVel) {
                float dvx = vx - s_prevVx;
                float dvy = vy - s_prevVy;
                float dvz = vz - s_prevVz;
                float dvMag = sqrtf(dvx * dvx + dvy * dvy + dvz * dvz) * 180.0f;
                float dSpeed = s_prevSpeedKmh - speedKmh;

                if (dvMag > 8.0f || dSpeed > 7.0f) {
                    float impact = std::min(1.0f, std::max(dvMag, dSpeed) / 35.0f);
                    float sign = (dvx * vy - dvy * vx >= 0.0f) ? 1.0f : -1.0f;
                    float kick = sign * impact * 8500.0f * strengthScale;
                    if (fabsf(kick) > fabsf(s_impactForce)) s_impactForce = kick;
                    if (now - s_lastRumbleMs > 120) {
                        TriggerRumble(static_cast<DWORD>(std::clamp(impact * 8000.0f * strengthScale, 1500.0f, 9500.0f)),
                                      static_cast<DWORD>(100 + impact * 220.0f));
                        s_lastRumbleMs = now;
                    }
                }
            }

            s_prevVx = vx;
            s_prevVy = vy;
            s_prevVz = vz;
            s_prevSpeedKmh = speedKmh;
            s_hasPrevVel = true;

            float speedFactor = std::min(1.0f, speedKmh / 100.0f);
            float alignPull = steerRad * speedFactor * 4200.0f * strengthScale;
            constForce += alignPull;
        }
    } else {
        s_hasPrevVel = false;
        s_impactForce = 0.0f;
    }

    s_impactForce *= powf(0.08f, dt);
    if (fabsf(s_impactForce) < 50.0f) s_impactForce = 0.0f;
    constForce += s_impactForce;

    float scaled = baseSpring * strengthScale * 100.0f;
    SetSpringGain(static_cast<LONG>(std::clamp(scaled, 0.0f, 10000.0f)));
    SetConstantForce(static_cast<LONG>(std::clamp(constForce, -10000.0f, 10000.0f)));
}

// ============================================================================
// Safe Manual Gearbox, Ignition/Stalling & Drivetrain-Aware Clutch Kick
// (NO unsafe writes to m_nCurrentGear 0x4B4!)
// ============================================================================
static int   g_currentGear    = 0;
static int   g_carMaxGears    = 6;
static char  g_carDriveType   = 'R';
static void* g_lastVehPtr     = nullptr;
static void* g_lastAnyVehPtr  = nullptr;
static bool  g_engineOn       = false;
static bool  g_engineStalled  = false;
static float g_carGearCaps[7] = { 0.0f, 45.0f, 85.0f, 125.0f, 165.0f, 205.0f, 250.0f };

// Higher gears accelerate slower (real-world torque multiplication curve)
static const float kGearTorque[7] = { 0.0f, 1.00f, 0.72f, 0.48f, 0.30f, 0.20f, 0.14f };
static constexpr float kReverseTorque = 0.75f;

static void RefreshVehicleHandling(void* veh) {
    if (!veh) {
        g_lastVehPtr = nullptr;
        g_carMaxGears = 6;
        g_carDriveType = 'R';
        g_engineOn = !g_cfg.requireIgnition;
        g_engineStalled = false;
        return;
    }
    if (veh == g_lastVehPtr) return;
    g_lastVehPtr = veh;

    // Entering a new car: reset engine ignition state & stall flag
    g_engineOn = !g_cfg.requireIgnition;
    g_engineStalled = false;

    // Reset defaults from INI
    g_carMaxGears = 6;
    g_carDriveType = 'R';
    for (int i = 1; i <= 6; ++i) g_carGearCaps[i] = g_cfg.gearMaxKmh[i];

    uintptr_t v = reinterpret_cast<uintptr_t>(veh);
    uintptr_t handling = *reinterpret_cast<uintptr_t*>(v + GTASA::VEH_HANDLING_PTR);
    if (!handling || handling < 0x10000) return;

    uintptr_t trans = handling + GTASA::HANDLING_TRANS_BASE;
    char driveType  = *reinterpret_cast<char*>(trans + GTASA::TRANS_DRIVE_TYPE);
    char engineType = *reinterpret_cast<char*>(trans + GTASA::TRANS_ENGINE_TYPE);
    uint8_t nGears  = *reinterpret_cast<uint8_t*>(trans + GTASA::TRANS_NUM_GEARS);

    bool validDrive  = (driveType == 'F' || driveType == 'R' || driveType == '4');
    bool validEngine = (engineType == 'P' || engineType == 'D' || engineType == 'E');

    if (validDrive && validEngine && nGears >= 1 && nGears <= 6) {
        g_carMaxGears = static_cast<int>(nGears);
        g_carDriveType = driveType;
        float revRaw = *reinterpret_cast<float*>(trans + 0);
        float revKmh = fabsf(revRaw) * 180.0f;
        g_carGearCaps[0] = (revKmh >= 12.0f && revKmh <= 90.0f) ? revKmh : g_cfg.reverseMaxKmh;
        for (int g = 1; g <= g_carMaxGears; ++g) {
            float gearMaxRaw = *reinterpret_cast<float*>(trans + g * 12);
            float gearKmh = gearMaxRaw * 180.0f;
            if (gearKmh >= 18.0f && gearKmh <= 320.0f) g_carGearCaps[g] = gearKmh;
        }
        LogMsg("Handling loaded: drive=%c eng=%c gears=%d | R=%.0f 1=%.0f 2=%.0f 3=%.0f 4=%.0f 5=%.0f 6=%.0f",
               driveType, engineType, g_carMaxGears,
               g_carGearCaps[0], g_carGearCaps[1], g_carGearCaps[2], g_carGearCaps[3],
               g_carGearCaps[4], g_carGearCaps[5], g_carGearCaps[6]);
    } else {
        LogMsg("Handling check skipped (drive=0x%02X eng=0x%02X nGears=%u); using INI defaults (6 gears).",
               static_cast<unsigned char>(driveType), static_cast<unsigned char>(engineType), nGears);
    }

    if (g_currentGear > g_carMaxGears) g_currentGear = 0;
}

static void UpdateGearboxAndVehicle(void* veh) {
    static DWORD s_lastTick = 0;
    DWORD now = GetTickCount();
    float dt = (s_lastTick > 0) ? std::clamp((now - s_lastTick) / 1000.0f, 0.004f, 0.1f) : 0.016f;
    s_lastTick = now;

    RefreshVehicleHandling(veh);
    g_telemetry.maxGears = g_carMaxGears;
    g_telemetry.driveType = g_carDriveType;

    // Only run manual gearbox/ignition/stall/clutch-kick when inside a supported car
    if (!veh || !g_telemetry.inVehicle) {
        g_telemetry.appliedGas = 0.0f;
        g_telemetry.appliedBrake = 0.0f;
        g_telemetry.clutchKickActive = false;
        return;
    }

    // Read current shifter gear
    if (g_cfg.gearboxEnabled) {
        int desiredGear = 0;
        if      (IsButtonDown(g_cfg.btnGear1))       desiredGear = 1;
        else if (IsButtonDown(g_cfg.btnGear2))       desiredGear = 2;
        else if (IsButtonDown(g_cfg.btnGear3))       desiredGear = 3;
        else if (IsButtonDown(g_cfg.btnGear4))       desiredGear = 4;
        else if (IsButtonDown(g_cfg.btnGear5))       desiredGear = 5;
        else if (IsButtonDown(g_cfg.btnGear6))       desiredGear = 6;
        else if (IsButtonDown(g_cfg.btnGearReverse)) desiredGear = -1;

        if (desiredGear > g_carMaxGears) desiredGear = g_carMaxGears;

        bool clutchAllows = !g_cfg.requireClutchForShift || (g_telemetry.clutch > g_cfg.clutchBitePoint);
        if (desiredGear != g_currentGear && (clutchAllows || desiredGear == 0)) {
            g_currentGear = desiredGear;
            const char* name = (g_currentGear == -1) ? "R" :
                               (g_currentGear == 0)  ? "N" :
                               (g_currentGear == 1)  ? "1" :
                               (g_currentGear == 2)  ? "2" :
                               (g_currentGear == 3)  ? "3" :
                               (g_currentGear == 4)  ? "4" :
                               (g_currentGear == 5)  ? "5" : "6";
            LogMsg("Gear changed -> %s/%d (clutch=%.2f)", name, g_carMaxGears, g_telemetry.clutch);
        }
    }
    g_telemetry.gear = g_currentGear;

    // Speed from CPhysical::m_vecMoveSpeed
    uintptr_t v = reinterpret_cast<uintptr_t>(veh);
    float vx = *reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED + 0);
    float vy = *reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED + 4);
    float vz = *reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED + 8);
    float speedKmh = sqrtf(vx * vx + vy * vy + vz * vz) * 180.0f;
    g_telemetry.speedKmh = speedKmh;

    bool clutchPressed = g_cfg.clutchEnabled && (g_telemetry.clutch > g_cfg.clutchBitePoint);

    // Engine ignition button (G27 Profiler Button 4 = DirectInput rgbButtons[3])
    static bool s_prevIgnKey = false;
    bool ignKeyPressed = false;
    if (g_cfg.ignitionKeyVK > 0) {
        bool down = (GetAsyncKeyState(g_cfg.ignitionKeyVK) & 0x8000) != 0;
        ignKeyPressed = down && !s_prevIgnKey;
        s_prevIgnKey = down;
    }
    bool ignTriggered = (g_cfg.btnIgnition >= 0 && IsButtonJustPressed(g_cfg.btnIgnition)) || ignKeyPressed;
    if (ignTriggered) {
        if (!g_engineOn) {
            bool canStart = !g_cfg.requireNeutralOrClutchStart || (g_currentGear == 0) || clutchPressed;
            if (canStart) {
                g_engineOn = true;
                g_engineStalled = false;
                if (g_cfg.ffbEnabled) TriggerRumble(3500, 180);
                LogMsg("Engine STARTED (btn=%d gear=%d clu=%.2f)", g_cfg.btnIgnition, g_currentGear, g_telemetry.clutch);
            } else {
                LogMsg("Ignition blocked: shift to Neutral or press clutch.");
            }
        } else {
            g_engineOn = false;
            g_engineStalled = false;
            LogMsg("Engine STOPPED (btn=%d)", g_cfg.btnIgnition);
        }
    }

    // Engine RPM & stalling logic
    static float s_rpmNorm = 0.08f;
    static float s_stallAccum = 0.0f;

    float gearMax = 0.0f;
    float gas = g_telemetry.throttle;
    bool hitLimit = false;

    if (g_cfg.gearboxEnabled) {
        if (g_currentGear == 0) {
            gearMax = 0.0f;
            if (g_cfg.neutralBlocksThrottle) gas = 0.0f;
        } else if (g_currentGear == -1) {
            gearMax = (g_carGearCaps[0] > 5.0f) ? g_carGearCaps[0] : g_cfg.reverseMaxKmh;
            if (speedKmh >= gearMax) {
                gas = 0.0f;
                hitLimit = true;
            } else {
                gas = -g_telemetry.throttle * kReverseTorque;
            }
        } else if (g_currentGear >= 1 && g_currentGear <= 6) {
            gearMax = g_carGearCaps[g_currentGear];
            if (speedKmh >= gearMax) {
                gas = 0.0f;
                hitLimit = true;
            } else {
                float tq = kGearTorque[g_currentGear];
                if (g_currentGear >= 3 && gearMax > 1.0f && speedKmh < gearMax * 0.35f) {
                    tq *= 0.45f;
                }
                gas = g_telemetry.throttle * tq;
            }
        }
    }

    if (clutchPressed) gas = 0.0f;

    // Stall check (only when engine is running, gearbox active, in gear, clutch engaged)
    if (g_engineOn && g_cfg.enableStalling && g_cfg.gearboxEnabled && g_currentGear != 0 && !clutchPressed) {
        bool launchStall = (speedKmh < g_cfg.stallSpeedKmh && g_telemetry.throttle < 0.22f && s_rpmNorm < 0.22f);
        bool highGearBog = (g_currentGear >= 3 && speedKmh < 8.0f && g_telemetry.throttle < 0.35f);
        if (launchStall || highGearBog) {
            s_stallAccum += dt * (highGearBog ? 1.8f : 1.0f);
            if (s_stallAccum >= 0.35f) {
                g_engineOn = false;
                g_engineStalled = true;
                s_stallAccum = 0.0f;
                if (g_cfg.ffbEnabled) TriggerRumble(7500, 260);
                LogMsg("Engine STALLED in gear %d (spd=%.1f thr=%.2f)", g_currentGear, speedKmh, g_telemetry.throttle);
            }
        } else {
            s_stallAccum = std::max(0.0f, s_stallAccum - dt * 2.0f);
        }
    } else {
        s_stallAccum = 0.0f;
    }

    // Engine off / stalled blocks throttle completely
    if (!g_engineOn) {
        gas = 0.0f;
    }

    // Smooth arcade RPM
    float targetRpm = 0.0f;
    if (g_engineOn) {
        bool freeRev = (g_currentGear == 0) || clutchPressed;
        if (freeRev) {
            targetRpm = 0.08f + g_telemetry.throttle * 0.87f;
        } else if (gearMax > 1.0f) {
            targetRpm = 0.12f + std::clamp(speedKmh / gearMax, 0.0f, 1.0f) * 0.85f;
        } else {
            targetRpm = 0.08f;
        }
    }
    float rpmLerp = (targetRpm > s_rpmNorm) ? 0.18f : 0.10f;
    s_rpmNorm += (targetRpm - s_rpmNorm) * rpmLerp;
    g_telemetry.rpmNorm = std::clamp(s_rpmNorm, 0.0f, 1.0f);

    // Drivetrain-aware Clutch Kick (RWD / AWD / FWD from handling.cfg)
    static bool  s_wasClutchDown   = false;
    static float s_peakClutchRpm   = 0.0f;
    static float s_kickTimer       = 0.0f;
    static float s_kickStrength    = 0.0f;

    if (g_cfg.clutchKickEnabled && g_cfg.clutchEnabled && g_engineOn) {
        if (clutchPressed) {
            s_wasClutchDown = true;
            if (g_telemetry.rpmNorm > s_peakClutchRpm) s_peakClutchRpm = g_telemetry.rpmNorm;
        } else if (s_wasClutchDown && g_telemetry.clutch < g_cfg.clutchBitePoint * 0.7f) {
            if (g_currentGear >= 1 && g_currentGear <= 3 &&
                g_telemetry.throttle > 0.35f && s_peakClutchRpm > 0.45f) {
                s_kickTimer = 0.28f;
                s_kickStrength = std::clamp((s_peakClutchRpm - 0.35f) / 0.65f, 0.3f, 1.0f) * g_cfg.clutchKickStrength;
                LogMsg("CLUTCH KICK! drive=%c gear=%d peakRpm=%.2f steer=%.2f",
                       g_carDriveType, g_currentGear, s_peakClutchRpm, g_telemetry.steer);
                if (g_cfg.ffbEnabled) TriggerRumble(5500, 150);
            }
            s_wasClutchDown = false;
            s_peakClutchRpm = 0.0f;
        }
    } else {
        s_wasClutchDown = false;
        s_peakClutchRpm = 0.0f;
        s_kickTimer = 0.0f;
    }

    g_telemetry.clutchKickActive = (s_kickTimer > 0.0f);
    if (s_kickTimer > 0.0f) {
        float kickFade = s_kickTimer / 0.28f;
        s_kickTimer = std::max(0.0f, s_kickTimer - dt);

        // Torque surge while kicking
        if (gas > 0.0f) {
            gas = std::min(1.0f, gas + 0.35f * s_kickStrength * kickFade);
        }

        // Yaw angular-velocity kick (GTA SA m_vecTurnSpeed.z: + = left, - = right)
        float steerDir = -g_telemetry.steer;
        if (fabsf(steerDir) > 0.08f) {
            float yawFactor = 0.0f;
            if (g_carDriveType == 'R')      yawFactor =  1.00f; // RWD / FR: strong rear breakaway
            else if (g_carDriveType == '4') yawFactor =  0.45f; // AWD / 4WD: tight power-slide
            else if (g_carDriveType == 'F') yawFactor = -0.20f; // FWD / FF: slight understeer push

            float* turnZ = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 8);
            float deltaYaw = steerDir * yawFactor * g_cfg.clutchKickYawStrength * s_kickStrength * kickFade * (dt * 60.0f);
            *turnZ = std::clamp(*turnZ + deltaYaw, -0.35f, 0.35f);
        }
    }

    // Realistic softer brake + prevent brake pedal from reversing unless in R
    float brkOut = std::clamp(g_telemetry.brake * g_cfg.brakeStrength, 0.0f, 1.0f);
    if (g_cfg.gearboxEnabled && g_currentGear != -1 && speedKmh < 3.0f) {
        brkOut = 0.0f;
    }

    g_telemetry.engineOn      = g_engineOn;
    g_telemetry.engineStalled = g_engineStalled;
    g_telemetry.gearMaxKmh    = gearMax;
    g_telemetry.appliedGas    = gas;
    g_telemetry.appliedBrake  = brkOut;
    g_telemetry.hitLimiter    = hitLimit;

    // Live G-Force calculation (projected onto vehicle's CMatrix forward/right axes)
    static bool  s_hasPrevG = false;
    static float s_prevGVx  = 0.0f, s_prevGVy = 0.0f, s_prevGVz = 0.0f;
    static float s_gLatSm   = 0.0f, s_gLonSm  = 0.0f;
    if (s_hasPrevG && dt > 0.002f) {
        float ax = (vx - s_prevGVx) * 50.0f / dt; // m/s^2 approx (GTA speed units * 50 ~ m/s)
        float ay = (vy - s_prevGVy) * 50.0f / dt;
        float az = (vz - s_prevGVz) * 50.0f / dt;
        float rawLon = 0.0f, rawLat = 0.0f;
        uintptr_t matPtr = *reinterpret_cast<uintptr_t*>(v + GTASA::VEH_MATRIX_PTR);
        if (matPtr && matPtr > 0x10000) {
            float rx = *reinterpret_cast<float*>(matPtr + 0x00);
            float ry = *reinterpret_cast<float*>(matPtr + 0x04);
            float rz = *reinterpret_cast<float*>(matPtr + 0x08);
            float fx = *reinterpret_cast<float*>(matPtr + 0x10);
            float fy = *reinterpret_cast<float*>(matPtr + 0x14);
            float fz = *reinterpret_cast<float*>(matPtr + 0x18);
            rawLat = (ax * rx + ay * ry + az * rz) / 9.81f;
            rawLon = (ax * fx + ay * fy + az * fz) / 9.81f;
        }
        rawLat = std::clamp(rawLat, -1.8f, 1.8f);
        rawLon = std::clamp(rawLon, -1.8f, 1.8f);
        s_gLatSm += (rawLat - s_gLatSm) * 0.22f;
        s_gLonSm += (rawLon - s_gLonSm) * 0.22f;
    }
    s_prevGVx = vx; s_prevGVy = vy; s_prevGVz = vz; s_hasPrevG = true;
    g_telemetry.gLat = s_gLatSm;
    g_telemetry.gLon = s_gLonSm;

    // Turbo boost simulation (works on every car; round gauge displays vacuum -> boost BAR)
    static float s_boostNorm = 0.0f;
    float maxBar = std::max(0.2f, g_cfg.turboMaxBar);
    float targetBoost = 0.0f;
    if (g_cfg.turboEnabled && g_engineOn) {
        if (g_telemetry.throttle > 0.08f && g_telemetry.rpmNorm > g_cfg.turboSpoolRpm && !clutchPressed && g_currentGear != 0) {
            float rpmBand = std::clamp((g_telemetry.rpmNorm - g_cfg.turboSpoolRpm) / std::max(0.1f, 1.0f - g_cfg.turboSpoolRpm), 0.0f, 1.0f);
            targetBoost = rpmBand * g_telemetry.throttle;
        }
        float spoolRate = (targetBoost > s_boostNorm) ? (2.2f * dt) : (5.5f * dt); // Lag on spool, fast drop on lift-off
        s_boostNorm += (targetBoost - s_boostNorm) * std::clamp(spoolRate, 0.0f, 1.0f);
        // Subtle boost torque surge when building pressure
        if (gas > 0.0f && g_cfg.turboBoostPower > 0.0f) {
            gas = std::min(1.0f, gas * (1.0f + s_boostNorm * g_cfg.turboBoostPower));
        }
    } else {
        s_boostNorm *= std::max(0.0f, 1.0f - 6.0f * dt);
    }
    g_telemetry.boostNorm = std::clamp(s_boostNorm, 0.0f, 1.0f);
    // Vacuum (-0.4 BAR off throttle) smoothly sweeps to +maxBar at full boost
    g_telemetry.boostBar = g_engineOn
        ? (-0.4f * (1.0f - g_telemetry.boostNorm) + maxBar * g_telemetry.boostNorm)
        : 0.0f;

    // Direct CVehicle input injection
    if (g_cfg.directVehicleWrite) {
        float steerRad = -g_telemetry.steer * g_cfg.maxSteerAngleRad;
        *reinterpret_cast<float*>(v + GTASA::VEH_STEER_ANGLE) = steerRad;
        *reinterpret_cast<float*>(v + GTASA::VEH_GAS_PEDAL)   = gas;
        *reinterpret_cast<float*>(v + GTASA::VEH_BRAKE_PEDAL) = brkOut;
        static bool s_loggedDirect = false;
        if (!s_loggedDirect && (fabsf(gas) > 0.05f || fabsf(g_telemetry.steer) > 0.1f)) {
            s_loggedDirect = true;
            LogMsg("DIRECT WRITE HIT: steerRad=%.2f gas=%.2f brk=%.2f", steerRad, gas, g_telemetry.brake);
        }
    }
}

// ============================================================================
// Direct3D 9 Initial D Arcade-Style HUD (Smooth Circular RPM + Crisp GDI Font)
// ============================================================================
struct HudVertex {
    float x, y, z, rhw;
    DWORD color;
};
struct HudTexVertex {
    float x, y, z, rhw;
    DWORD color;
    float u, v;
};
static constexpr DWORD HUD_FVF     = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;
static constexpr DWORD HUD_TEX_FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

using EndScene_t = HRESULT (WINAPI*)(IDirect3DDevice9*);
static EndScene_t         orig_EndScene = nullptr;
static bool               g_d3dHooked   = false;
static IDirect3DTexture9* g_fontTex     = nullptr;
static IDirect3DTexture9* g_poolBallTex = nullptr;
static float              g_charW[128]  = {};
static constexpr int      FONT_CELL     = 32;
static constexpr int      FONT_ATLAS_SZ = 512;

static void BuildSmoothFontAtlas(IDirect3DDevice9* dev) {
    if (g_fontTex) return;

    HDC hdc = CreateCompatibleDC(nullptr);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = FONT_ATLAS_SZ;
    bmi.bmiHeader.biHeight      = -FONT_ATLAS_SZ;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(hdc);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(hdc, bmp);
    memset(bits, 0, FONT_ATLAS_SZ * FONT_ATLAS_SZ * 4);

    HFONT font = CreateFontA(
        26, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        ANSI_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Arial");
    HGDIOBJ oldFont = SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    for (int ch = 32; ch < 127; ++ch) {
        int col = ch % 16;
        int row = ch / 16;
        char s[2] = { static_cast<char>(ch), 0 };
        SIZE sz = {};
        GetTextExtentPoint32A(hdc, s, 1, &sz);
        g_charW[ch] = static_cast<float>(sz.cx);
        TextOutA(hdc, col * FONT_CELL + 2, row * FONT_CELL + 2, s, 1);
    }

    IDirect3DTexture9* tex = nullptr;
    if (SUCCEEDED(dev->CreateTexture(FONT_ATLAS_SZ, FONT_ATLAS_SZ, 1, 0,
                                     D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) && tex) {
        D3DLOCKED_RECT lr = {};
        if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
            auto* src = static_cast<uint32_t*>(bits);
            for (int y = 0; y < FONT_ATLAS_SZ; ++y) {
                auto* dst = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
                for (int x = 0; x < FONT_ATLAS_SZ; ++x) {
                    uint32_t p = src[y * FONT_ATLAS_SZ + x];
                    uint8_t lum = static_cast<uint8_t>(p & 0xFF);
                    dst[x] = (static_cast<uint32_t>(lum) << 24) | 0x00FFFFFF;
                }
            }
            tex->UnlockRect(0);
            g_fontTex = tex;
        } else {
            tex->Release();
        }
    }

    SelectObject(hdc, oldFont);
    SelectObject(hdc, oldBmp);
    DeleteObject(font);
    DeleteObject(bmp);
    DeleteDC(hdc);
}

static void DrawRect(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD col) {
    HudVertex v[4] = {
        { x,     y,     0.0f, 1.0f, col },
        { x + w, y,     0.0f, 1.0f, col },
        { x,     y + h, 0.0f, 1.0f, col },
        { x + w, y + h, 0.0f, 1.0f, col },
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudVertex));
}

static void DrawSmoothText(IDirect3DDevice9* dev, float x, float y, float scale, DWORD col, const char* txt) {
    if (!g_fontTex || !txt) return;
    dev->SetTexture(0, g_fontTex);
    dev->SetFVF(HUD_TEX_FVF);
    float cx = x;
    for (const char* p = txt; *p; ++p) {
        int ch = static_cast<unsigned char>(*p);
        if (ch < 32 || ch >= 127) continue;
        int colIdx = ch % 16;
        int rowIdx = ch / 16;
        float u0 = static_cast<float>(colIdx * FONT_CELL) / FONT_ATLAS_SZ;
        float v0 = static_cast<float>(rowIdx * FONT_CELL) / FONT_ATLAS_SZ;
        float u1 = static_cast<float>(colIdx * FONT_CELL + FONT_CELL) / FONT_ATLAS_SZ;
        float v1 = static_cast<float>(rowIdx * FONT_CELL + FONT_CELL) / FONT_ATLAS_SZ;
        float w  = FONT_CELL * scale;
        float h  = FONT_CELL * scale;
        HudTexVertex v[4] = {
            { cx,     y,     0.0f, 1.0f, col, u0, v0 },
            { cx + w, y,     0.0f, 1.0f, col, u1, v0 },
            { cx,     y + h, 0.0f, 1.0f, col, u0, v1 },
            { cx + w, y + h, 0.0f, 1.0f, col, u1, v1 },
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudTexVertex));
        cx += std::max(8.0f, g_charW[ch]) * scale;
    }
    dev->SetTexture(0, nullptr);
    dev->SetFVF(HUD_FVF);
}

static void DrawArcRing(IDirect3DDevice9* dev, float cx, float cy,
                        float rInner, float rOuter, float startDeg, float endDeg,
                        int segments, DWORD col) {
    if (segments < 2) return;
    static HudVertex verts[130];
    if (segments > 64) segments = 64;
    const float kDeg2Rad = 3.14159265f / 180.0f;
    for (int i = 0; i <= segments; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segments);
        float ang = (startDeg + (endDeg - startDeg) * t) * kDeg2Rad;
        float cs = cosf(ang);
        float sn = sinf(ang);
        verts[i * 2 + 0] = { cx + cs * rInner, cy + sn * rInner, 0.0f, 1.0f, col };
        verts[i * 2 + 1] = { cx + cs * rOuter, cy + sn * rOuter, 0.0f, 1.0f, col };
    }
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, segments * 2, verts, sizeof(HudVertex));
}

static void DrawFilledCircle(IDirect3DDevice9* dev, float cx, float cy, float r, int segments, DWORD col) {
    static HudVertex verts[66];
    if (segments > 64) segments = 64;
    verts[0] = { cx, cy, 0.0f, 1.0f, col };
    const float kTwoPi = 6.2831853f;
    for (int i = 0; i <= segments; ++i) {
        float ang = (static_cast<float>(i) / segments) * kTwoPi;
        verts[i + 1] = { cx + cosf(ang) * r, cy + sinf(ang) * r, 0.0f, 1.0f, col };
    }
    dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segments, verts, sizeof(HudVertex));
}

static void BuildPoolBallTexture(IDirect3DDevice9* dev) {
    if (g_poolBallTex) return;
    constexpr int SZ = 128;
    IDirect3DTexture9* tex = nullptr;
    if (FAILED(dev->CreateTexture(SZ, SZ, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex)
        return;

    D3DLOCKED_RECT lr = {};
    if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
        const float half = (SZ - 1) * 0.5f;
        for (int y = 0; y < SZ; ++y) {
            auto* dst = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
            for (int x = 0; x < SZ; ++x) {
                float nx = (x - half) / half;
                float ny = (y - half) / half;
                float r2 = nx * nx + ny * ny;
                if (r2 > 1.0f) {
                    dst[x] = 0x00000000;
                    continue;
                }
                float nz = sqrtf(std::max(0.0f, 1.0f - r2));
                // Glossy pool-ball 3D Lambert + tight specular highlight
                float lx = -0.35f, ly = -0.45f, lz = 0.82f;
                float diff = std::max(0.0f, nx * lx + ny * ly + nz * lz);
                float hx = lx, hy = ly, hz = lz + 1.0f;
                float hLen = sqrtf(hx * hx + hy * hy + hz * hz);
                hx /= hLen; hy /= hLen; hz /= hLen;
                float spec = powf(std::max(0.0f, nx * hx + ny * hy + nz * hz), 28.0f);

                // Dark obsidian 8-ball style sheen with crisp concentric G-rings
                float rDist = sqrtf(r2);
                bool ring = (fabsf(rDist - 0.35f) < 0.018f) || (fabsf(rDist - 0.70f) < 0.018f);
                bool cross = (fabsf(nx) < 0.014f || fabsf(ny) < 0.014f) && rDist < 0.90f;

                float baseR = 26.0f + diff * 68.0f + spec * 210.0f;
                float baseG = 30.0f + diff * 74.0f + spec * 215.0f;
                float baseB = 38.0f + diff * 86.0f + spec * 225.0f;

                // Subtle white rim near edge of ball
                if (rDist > 0.92f) {
                    baseR += 35.0f; baseG += 45.0f; baseB += 60.0f;
                }
                if (ring || cross) {
                    baseR += 48.0f; baseG += 70.0f; baseB += 90.0f;
                }

                uint8_t cr = static_cast<uint8_t>(std::clamp(baseR, 0.0f, 255.0f));
                uint8_t cg = static_cast<uint8_t>(std::clamp(baseG, 0.0f, 255.0f));
                uint8_t cb = static_cast<uint8_t>(std::clamp(baseB, 0.0f, 255.0f));
                uint8_t ca = (rDist > 0.96f) ? static_cast<uint8_t>(std::clamp((1.0f - rDist) / 0.04f, 0.0f, 1.0f) * 230.0f) : 230;
                dst[x] = (static_cast<uint32_t>(ca) << 24) | (static_cast<uint32_t>(cr) << 16) | (static_cast<uint32_t>(cg) << 8) | static_cast<uint32_t>(cb);
            }
        }
        tex->UnlockRect(0);
        g_poolBallTex = tex;
    } else {
        tex->Release();
    }
}

static void DrawTexturedQuad(IDirect3DDevice9* dev, IDirect3DTexture9* tex, float x, float y, float w, float h, DWORD col) {
    if (!tex) return;
    dev->SetTexture(0, tex);
    dev->SetFVF(HUD_TEX_FVF);
    HudTexVertex v[4] = {
        { x,     y,     0.0f, 1.0f, col, 0.0f, 0.0f },
        { x + w, y,     0.0f, 1.0f, col, 1.0f, 0.0f },
        { x,     y + h, 0.0f, 1.0f, col, 0.0f, 1.0f },
        { x + w, y + h, 0.0f, 1.0f, col, 1.0f, 1.0f },
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudTexVertex));
    dev->SetTexture(0, nullptr);
    dev->SetFVF(HUD_FVF);
}

static void RenderHUD(IDirect3DDevice9* dev) {
    if (!g_cfg.hudEnabled || !g_telemetry.inVehicle) return;
    BuildSmoothFontAtlas(dev);
    BuildPoolBallTexture(dev);

    D3DVIEWPORT9 vp = {};
    if (FAILED(dev->GetViewport(&vp))) return;

    IDirect3DStateBlock9* sb = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &sb)) || !sb) return;
    sb->Capture();

    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetTexture(0, nullptr);
    dev->SetFVF(HUD_FVF);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);

    const float s = std::clamp(g_cfg.hudScale, 0.7f, 2.0f);

    const float rOuter = 68.0f * s;
    const float rInner = 54.0f * s;
    const float rightAreaW = 148.0f * s;
    const float cx = static_cast<float>(vp.Width) - rightAreaW - rOuter - g_cfg.hudOffsetRight;
    const float cy = static_cast<float>(vp.Height) - rOuter - g_cfg.hudOffsetBottom - 10.0f * s;

    // 1. Circular dark dial backing
    DrawFilledCircle(dev, cx, cy, rOuter + 6.0f * s, 48, 0xCC0D1017);

    // 2. Track arc
    const float startDeg = 135.0f;
    const float sweepDeg = 270.0f;
    DrawArcRing(dev, cx, cy, rInner, rOuter, startDeg, startDeg + sweepDeg, 48, 0xAA232936);

    // 3. Redline zone
    DrawArcRing(dev, cx, cy, rInner, rOuter, startDeg + sweepDeg * 0.80f, startDeg + sweepDeg, 16, 0x66FF2B2B);

    // 4. Live RPM arc fill
    float rpm = std::clamp(g_telemetry.rpmNorm, 0.0f, 1.0f);
    if (g_telemetry.hitLimiter && g_telemetry.engineOn) rpm = 0.98f;
    DWORD arcCol = (rpm >= 0.82f || (g_telemetry.hitLimiter && g_telemetry.engineOn)) ? 0xFFFF3030 :
                   (rpm >= 0.65f) ? 0xFFFFAA22 : 0xFF33B8FF;
    DrawArcRing(dev, cx, cy, rInner, rOuter, startDeg, startDeg + sweepDeg * rpm, 48, arcCol);

    // 5. Big smooth Gear letter centered inside circle
    char gearStr[2] = { 'N', 0 };
    if (g_telemetry.gear == -1) gearStr[0] = 'R';
    else if (g_telemetry.gear >= 1 && g_telemetry.gear <= 6) gearStr[0] = static_cast<char>('0' + g_telemetry.gear);
    DWORD gearCol = (g_telemetry.gear == -1) ? 0xFFFF4D4D : (g_telemetry.hitLimiter ? 0xFFFFCC33 : 0xFFFFFFFF);
    DrawSmoothText(dev, cx - 14.0f * s, cy - 26.0f * s, 2.0f * s, gearCol, gearStr);

    // Subtle RPM label at bottom of circle
    char rpmBuf[16];
    sprintf_s(rpmBuf, "%4.0f", rpm * 8000.0f);
    DrawSmoothText(dev, cx - 18.0f * s, cy + 28.0f * s, 0.62f * s, 0xFFB5C0D0, rpmBuf);

    // Status badges (OFF / STALL / KICK / CAM LOCK) above circle
    if (!g_telemetry.engineOn) {
        DWORD badgeCol = g_telemetry.engineStalled ? 0xEEFF3030 : 0xEEFFAA22;
        const char* badgeTxt = g_telemetry.engineStalled ? "STALL" : "ENG OFF";
        DrawRect(dev, cx - 42.0f * s, cy - rOuter - 28.0f * s, 84.0f * s, 18.0f * s, badgeCol);
        DrawSmoothText(dev, cx - (g_telemetry.engineStalled ? 22.0f : 30.0f) * s,
                       cy - rOuter - 27.0f * s, 0.54f * s, 0xFF111111, badgeTxt);
    } else if (g_telemetry.clutchKickActive) {
        DrawRect(dev, cx - 34.0f * s, cy - rOuter - 28.0f * s, 68.0f * s, 18.0f * s, 0xEE3BE374);
        DrawSmoothText(dev, cx - 22.0f * s, cy - rOuter - 27.0f * s, 0.54f * s, 0xFF111111, "KICK");
    } else if (g_telemetry.ffbTestActive) {
        DrawRect(dev, cx - 42.0f * s, cy - rOuter - 28.0f * s, 84.0f * s, 18.0f * s, 0xEEFF9800);
        DrawSmoothText(dev, cx - 34.0f * s, cy - rOuter - 27.0f * s, 0.54f * s, 0xFF111111, "FFB TEST");
    }

    // 6. Right-side readout: Speed (KM/H) next to circle
    const float rx = cx + rOuter + 18.0f * s;
    const float ry = cy - 42.0f * s;
    DrawRect(dev, rx - 8.0f * s, ry - 12.0f * s, 138.0f * s, 108.0f * s, 0xCC0D1017);
    DrawRect(dev, rx - 8.0f * s, ry - 12.0f * s, 138.0f * s, 2.5f * s,
             (!g_telemetry.engineOn) ? 0xFFFFAA22 : (g_telemetry.hitLimiter ? 0xFFFF3030 : 0xFF33B8FF));

    char spdBuf[16];
    sprintf_s(spdBuf, "%3.0f", g_telemetry.speedKmh);
    DrawSmoothText(dev, rx, ry - 2.0f * s, 1.35f * s, 0xFFFFFFFF, spdBuf);
    DrawSmoothText(dev, rx + 4.0f * s, ry + 34.0f * s, 0.62f * s, 0xFF9AA4B2, "KM/H");

    // Drivetrain badge (RWD / AWD / FWD) under KM/H
    const char* dtLbl = (g_telemetry.driveType == '4') ? "AWD" :
                        (g_telemetry.driveType == 'F') ? "FWD" : "RWD";
    DrawSmoothText(dev, rx + 4.0f * s, ry + 56.0f * s, 0.50f * s, 0xFF33B8FF, dtLbl);

    // 7. Three straight vertical pedal bars on the right side (C / B / T)
    const float barBaseY = ry + 78.0f * s;
    const float barH     = 72.0f * s;
    const float barW     = 11.0f * s;
    const float barX0    = rx + 78.0f * s;
    auto drawBar = [&](float bx, float val, DWORD col, const char* lbl) {
        DrawRect(dev, bx, barBaseY - barH, barW, barH, 0xAA232936);
        float fh = std::clamp(val, 0.0f, 1.0f) * barH;
        DrawRect(dev, bx, barBaseY - fh, barW, fh, col);
        DrawSmoothText(dev, bx + 1.0f * s, barBaseY + 2.0f * s, 0.45f * s, 0xFF9AA4B2, lbl);
    };
    drawBar(barX0 +  0.0f * s, g_telemetry.clutch,   0xFF3DA5FF, "C");
    drawBar(barX0 + 16.0f * s, g_telemetry.brake,    0xFFFF4545, "B");
    drawBar(barX0 + 32.0f * s, g_telemetry.throttle, 0xFF3BE374, "T");

    // 8. Real G27 H-shifter gate diagram above the right panel (1 3 5 / N/R / 2 4 6)
    const int mg = std::clamp(g_telemetry.maxGears, 1, 6);
    const float gx = rx - 8.0f * s;
    const float gy = ry - 68.0f * s;
    DrawRect(dev, gx, gy, 84.0f * s, 50.0f * s, 0xCC0D1017);
    DrawRect(dev, gx, gy, 84.0f * s, 2.0f * s, 0xFF33B8FF);

    char topRow[3] = { '1', (mg >= 3) ? '3' : 'X', (mg >= 5) ? '5' : 'X' };
    char botRow[3] = { (mg >= 2) ? '2' : 'X', (mg >= 4) ? '4' : 'X', (mg >= 6) ? '6' : 'X' };

    auto drawGateSlot = [&](float sx, float sy, char ch) {
        char buf[2] = { ch, 0 };
        bool locked = (ch == 'X');
        bool active = (!locked && g_telemetry.gear >= 1 && ch == static_cast<char>('0' + g_telemetry.gear));
        DWORD col = locked ? 0xFF703333 : (active ? 0xFF3BE374 : 0xFFC0CAD8);
        DrawSmoothText(dev, sx, sy, 0.56f * s, col, buf);
    };
    for (int i = 0; i < 3; ++i) {
        drawGateSlot(gx + (10.0f + i * 26.0f) * s, gy + 4.0f * s,  topRow[i]);
        drawGateSlot(gx + (10.0f + i * 26.0f) * s, gy + 32.0f * s, botRow[i]);
    }
    DWORD nrCol = (g_telemetry.gear == -1) ? 0xFFFF4D4D : (g_telemetry.gear == 0 ? 0xFF33B8FF : 0xFF778090);
    DrawSmoothText(dev, gx + 28.0f * s, gy + 18.0f * s, 0.50f * s, nrCol, (g_telemetry.gear == -1) ? "R" : "N/R");

    // 9. Round Boost Gauge (sits left of the RPM circle)
    if (g_cfg.turboEnabled) {
        const float bR   = 34.0f * s;
        const float bIn  = 26.5f * s;
        const float bcx  = cx - rOuter - bR - 18.0f * s;
        const float bcy  = cy + 28.0f * s;
        DrawFilledCircle(dev, bcx, bcy, bR + 4.0f * s, 32, 0xCC0D1017);
        DrawArcRing(dev, bcx, bcy, bIn, bR, 135.0f, 405.0f, 32, 0xAA232936);
        float bn = std::clamp(g_telemetry.boostNorm, 0.0f, 1.0f);
        DWORD bCol = (bn >= 0.78f) ? 0xFFFF3030 : (bn >= 0.45f ? 0xFFFFAA22 : 0xFF33B8FF);
        if (g_telemetry.engineOn && bn > 0.01f) {
            DrawArcRing(dev, bcx, bcy, bIn, bR, 135.0f, 135.0f + 270.0f * bn, 32, bCol);
        }
        char bBuf[16];
        sprintf_s(bBuf, "%+.1f", g_telemetry.boostBar);
        DrawSmoothText(dev, bcx - 16.0f * s, bcy - 10.0f * s, 0.54f * s, 0xFFFFFFFF, bBuf);
        DrawSmoothText(dev, bcx - 14.0f * s, bcy + 8.0f * s,  0.40f * s, 0xFF9AA4B2, "BAR");
    }

    // 10. G-Force Pool-Ball Meter (weight transfer G-dot above the Boost dial)
    {
        const float gR  = 34.0f * s;
        const float gcx = cx - rOuter - gR - 18.0f * s;
        const float gcy = cy - 48.0f * s;
        if (g_poolBallTex) {
            DrawTexturedQuad(dev, g_poolBallTex, gcx - gR, gcy - gR, gR * 2.0f, gR * 2.0f, 0xFFFFFFFF);
        } else {
            DrawFilledCircle(dev, gcx, gcy, gR, 32, 0xCC0D1017);
        }
        // G-dot shifts opposite to acceleration (shows weight transfer)
        float maxG = 1.4f;
        float gxNorm = std::clamp(-g_telemetry.gLat / maxG, -1.0f, 1.0f);
        float gyNorm = std::clamp( g_telemetry.gLon / maxG, -1.0f, 1.0f);
        float gLen = sqrtf(gxNorm * gxNorm + gyNorm * gyNorm);
        if (gLen > 0.90f) { gxNorm = gxNorm / gLen * 0.90f; gyNorm = gyNorm / gLen * 0.90f; }
        float dotX = gcx + gxNorm * (gR - 6.0f * s);
        float dotY = gcy + gyNorm * (gR - 6.0f * s);
        DrawFilledCircle(dev, dotX, dotY, 6.0f * s, 16, 0xEEFF3B30);
        DrawFilledCircle(dev, dotX - 1.5f * s, dotY - 1.5f * s, 2.2f * s, 12, 0xFFFFFFFF);
        DrawSmoothText(dev, gcx - 8.0f * s, gcy + gR + 1.0f * s, 0.40f * s, 0xFF9AA4B2, "G");
    }

    sb->Apply();
    sb->Release();
}

static HRESULT WINAPI Hook_EndScene(IDirect3DDevice9* dev) {
    RenderHUD(dev);
    return orig_EndScene(dev);
}

static void TryHookD3D9() {
    if (g_d3dHooked || !g_cfg.hudEnabled) return;
    IDirect3DDevice9* dev = GTASA::GetD3DDevice();
    if (!dev) return;
    void** vtable = *reinterpret_cast<void***>(dev);
    if (!vtable || !vtable[42]) return;

    if (MH_CreateHook(vtable[42], reinterpret_cast<LPVOID>(&Hook_EndScene), reinterpret_cast<LPVOID*>(&orig_EndScene)) == MH_OK) {
        MH_EnableHook(vtable[42]);
        g_d3dHooked = true;
        LogMsg("Hooked IDirect3DDevice9::EndScene @ %p (HUD active).", vtable[42]);
    }
}

// ============================================================================
// Wheel Polling & Camera Lock Toggle
// ============================================================================
static void PollWheel() {
    if (!g_cfg.enabled) return;
    TryHookD3D9();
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

    g_telemetry.steer = NormalizeSteering();

    if (g_cfg.combinedPedals) {
        float raw = std::clamp(static_cast<float>(GetRawAxis(g_cfg.throttleAxis)) / 32767.0f, -1.0f, 1.0f);
        if (g_cfg.invertThrottle) raw = -raw;
        g_telemetry.throttle = (raw > g_cfg.pedalDeadzone) ? (raw - g_cfg.pedalDeadzone) / (1.0f - g_cfg.pedalDeadzone) : 0.0f;
        g_telemetry.brake    = (raw < -g_cfg.pedalDeadzone) ? (-raw - g_cfg.pedalDeadzone) / (1.0f - g_cfg.pedalDeadzone) : 0.0f;
    } else {
        g_telemetry.throttle = NormalizePedal(g_cfg.throttleAxis, g_cfg.invertThrottle, g_cfg.pedalDeadzone, g_cfg.throttleGamma);
        g_telemetry.brake    = NormalizePedal(g_cfg.brakeAxis,    g_cfg.invertBrake,    g_cfg.pedalDeadzone, g_cfg.brakeGamma);
    }

    g_telemetry.clutch = g_cfg.clutchEnabled
        ? NormalizePedal(g_cfg.clutchAxis, g_cfg.invertClutch, g_cfg.clutchDeadzone, 1.0f)
        : 0.0f;

    // Camera lock toggle (default F9)
    if (g_cfg.cameraLockToggleVK > 0) {
        bool camKeyDown = (GetAsyncKeyState(g_cfg.cameraLockToggleVK) & 0x8000) != 0;
        if (camKeyDown && !g_prevCamLockKey) {
            g_camLockActive = !g_camLockActive;
            LogMsg("Camera lock toggled -> %s", g_camLockActive ? "ON" : "OFF");
        }
        g_prevCamLockKey = camKeyDown;
    }
    g_telemetry.camLockActive = g_camLockActive;

    // Cars-only filter: exclude helicopters, planes, boats, bikes, motorcycles, BMX, quads, trains
    void* veh = GTASA::FindPlayerVehicle();
    bool isCar = GTASA::IsSupportedCar(veh);
    if (veh != g_lastAnyVehPtr) {
        g_lastAnyVehPtr = veh;
        if (veh) {
            uint32_t sub = *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(veh) + GTASA::VEH_SUBCLASS);
            LogMsg("Vehicle entered: subClass=%u (%s)", sub, isCar ? "CAR - mod active" : "EXCLUDED - vanilla controls");
        }
    }

    g_telemetry.inVehicle = (veh != nullptr) && isCar && !GTASA::IsPausedOrInMenu();

    UpdateGearboxAndVehicle(isCar ? veh : nullptr);
    UpdateFFB(g_telemetry.inVehicle, g_telemetry.speedKmh);

    if (g_telemetry.inVehicle && g_cfg.btnCamera >= 0 && IsButtonJustPressed(g_cfg.btnCamera)) {
        keybd_event('V', 0, 0, 0);
        keybd_event('V', 0, KEYEVENTF_KEYUP, 0);
        LogMsg("Camera button (%d) pressed -> sent 'V'", g_cfg.btnCamera);
    }

    if (g_cfg.logButtonEvents) {
        for (int i = 0; i < 32; ++i) {
            if (IsButtonJustPressed(i)) LogMsg("BTN DOWN: %d", i);
        }
    }

    DWORD now = GetTickCount();
    if (g_cfg.logAxes && (now - g_lastAxisLog >= static_cast<DWORD>(g_cfg.logAxesIntervalMs))) {
        g_lastAxisLog = now;
        std::string pressed;
        for (int i = 0; i < 32; ++i) {
            if (IsButtonDown(i)) pressed += std::to_string(i) + " ";
        }
        LogMsg("X=%6ld Y=%6ld RZ=%6ld S1=%6ld | btns: %s| steer=%.2f thr=%.2f gas=%.2f brk=%.2f clu=%.2f gear=%d eng=%d spd=%.1f/%.0f",
               g_state.lX, g_state.lY, g_state.lRz, g_state.rglSlider[1],
               pressed.c_str(),
               g_telemetry.steer, g_telemetry.throttle, g_telemetry.appliedGas,
               g_telemetry.brake, g_telemetry.clutch, g_telemetry.gear,
               g_telemetry.engineOn ? 1 : 0,
               g_telemetry.speedKmh, g_telemetry.gearMaxKmh);
    }
}

// ============================================================================
// MinHook CPad Detours
// ============================================================================
using UpdatePads_t = void    (__cdecl*)();
using PadAxisFn_t  = int16_t (__thiscall*)(void* thisPtr);
using PadBoolFn_t  = bool    (__thiscall*)(void* thisPtr);

static UpdatePads_t orig_UpdatePads          = nullptr;
static PadAxisFn_t  orig_GetSteeringLR       = nullptr;
static PadAxisFn_t  orig_GetAccelerate       = nullptr;
static PadAxisFn_t  orig_GetBrake            = nullptr;
static PadAxisFn_t  orig_GetHandBrake        = nullptr;
static PadAxisFn_t  orig_GetHorn             = nullptr;
static PadBoolFn_t  orig_HornJustDown        = nullptr;
static PadBoolFn_t  orig_GetExitVehicle      = nullptr;
static PadBoolFn_t  orig_ExitVehicleJustDown = nullptr;

static void __cdecl Hook_UpdatePads() {
    orig_UpdatePads();
    PollWheel();

    void* pad0 = GTASA::GetPad0();
    if (pad0 && g_telemetry.deviceReady) {
        auto* sticks = reinterpret_cast<int16_t*>(pad0);
        void* rawVeh = GTASA::FindPlayerVehicle();
        // On foot (not in any vehicle): block resting G27 pedals from walking CJ backward
        if (g_cfg.blockNativeJoystickAxes && !rawVeh && !GTASA::IsPausedOrInMenu()) {
            int16_t lx = 0, ly = 0;
            if ((GetAsyncKeyState('A') & 0x8000) || (GetAsyncKeyState(VK_LEFT) & 0x8000))  lx -= 128;
            if ((GetAsyncKeyState('D') & 0x8000) || (GetAsyncKeyState(VK_RIGHT) & 0x8000)) lx += 128;
            if ((GetAsyncKeyState('W') & 0x8000) || (GetAsyncKeyState(VK_UP) & 0x8000))    ly -= 128;
            if ((GetAsyncKeyState('S') & 0x8000) || (GetAsyncKeyState(VK_DOWN) & 0x8000))  ly += 128;
            sticks[0] = lx;
            sticks[1] = ly;
        }
        // Built-in Vice City camera lock for cars only
        if (g_camLockActive && g_telemetry.inVehicle) {
            sticks[2] = 0; // RightStickX
            sticks[3] = 0; // RightStickY
            sticks[4] = 0;
            GTASA::RestoreCameraBehindVehicle();
        }
    }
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
        float fwdGas = (g_telemetry.appliedGas > 0.0f) ? g_telemetry.appliedGas : 0.0f;
        if (g_cfg.gearboxEnabled) return static_cast<int16_t>(fwdGas * 255.0f);
        int16_t wheelVal = static_cast<int16_t>(fwdGas * 255.0f);
        if (wheelVal >= gameVal) return wheelVal;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetBrake(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetBrake(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0()) {
        float brk = g_telemetry.appliedBrake;
        if (g_telemetry.appliedGas < 0.0f) {
            brk = std::max(brk, -g_telemetry.appliedGas);
        }
        if (g_cfg.gearboxEnabled) {
            return static_cast<int16_t>(std::clamp(brk, 0.0f, 1.0f) * 255.0f);
        }
        int16_t wheelVal = static_cast<int16_t>(std::clamp(brk, 0.0f, 1.0f) * 255.0f);
        if (wheelVal >= gameVal) return wheelVal;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetHandBrake(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetHandBrake(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0() && IsButtonDown(g_cfg.btnHandbrake)) return 255;
    return gameVal;
}
static int16_t __fastcall Hook_GetHorn(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetHorn(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0() && IsButtonDown(g_cfg.btnHorn)) return 255;
    return gameVal;
}
static bool __fastcall Hook_HornJustDown(void* thisPtr, void* /*edx*/) {
    bool gameVal = orig_HornJustDown(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0() && IsButtonJustPressed(g_cfg.btnHorn)) return true;
    return gameVal;
}
static bool __fastcall Hook_GetExitVehicle(void* thisPtr, void* /*edx*/) {
    bool gameVal = orig_GetExitVehicle(thisPtr);
    if (thisPtr == GTASA::GetPad0() && IsButtonDown(g_cfg.btnEnterExit)) return true;
    return gameVal;
}
static bool __fastcall Hook_ExitVehicleJustDown(void* thisPtr, void* /*edx*/) {
    bool gameVal = orig_ExitVehicleJustDown(thisPtr);
    if (thisPtr == GTASA::GetPad0() && IsButtonJustPressed(g_cfg.btnEnterExit)) return true;
    return gameVal;
}

// ============================================================================
// Version Check & Initialization
// ============================================================================
static bool CheckGameVersion() {
    uint32_t v1 = *reinterpret_cast<uint32_t*>(GTASA::ADDR_EXE_CHECK_1);
    uint16_t v2 = *reinterpret_cast<uint16_t*>(GTASA::ADDR_EXE_CHECK_2);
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
        if (st != MH_OK) LogMsg("MH_CreateHook(%s @ 0x%08X) failed: %d", name, addr, st);
        else             LogMsg("Hooked %s @ 0x%08X", name, addr);
    };

    addHook(GTASA::ADDR_UPDATE_PADS,       reinterpret_cast<LPVOID>(&Hook_UpdatePads),          reinterpret_cast<LPVOID*>(&orig_UpdatePads),         "CPad::UpdatePads");
    addHook(GTASA::ADDR_STEER_LR,          reinterpret_cast<LPVOID>(&Hook_GetSteeringLR),       reinterpret_cast<LPVOID*>(&orig_GetSteeringLR),      "CPad::GetSteeringLeftRight");
    addHook(GTASA::ADDR_ACCEL,             reinterpret_cast<LPVOID>(&Hook_GetAccelerate),       reinterpret_cast<LPVOID*>(&orig_GetAccelerate),      "CPad::GetAccelerate");
    addHook(GTASA::ADDR_BRAKE,             reinterpret_cast<LPVOID>(&Hook_GetBrake),            reinterpret_cast<LPVOID*>(&orig_GetBrake),           "CPad::GetBrake");
    addHook(GTASA::ADDR_HANDBRAKE,         reinterpret_cast<LPVOID>(&Hook_GetHandBrake),        reinterpret_cast<LPVOID*>(&orig_GetHandBrake),       "CPad::GetHandBrake");
    addHook(GTASA::ADDR_HORN,              reinterpret_cast<LPVOID>(&Hook_GetHorn),             reinterpret_cast<LPVOID*>(&orig_GetHorn),            "CPad::GetHorn");
    addHook(GTASA::ADDR_HORN_JUST_DOWN,    reinterpret_cast<LPVOID>(&Hook_HornJustDown),        reinterpret_cast<LPVOID*>(&orig_HornJustDown),       "CPad::HornJustDown");
    addHook(GTASA::ADDR_EXIT_VEH,          reinterpret_cast<LPVOID>(&Hook_GetExitVehicle),      reinterpret_cast<LPVOID*>(&orig_GetExitVehicle),     "CPad::GetExitVehicle");
    addHook(GTASA::ADDR_EXIT_VEH_JUSTDOWN, reinterpret_cast<LPVOID>(&Hook_ExitVehicleJustDown), reinterpret_cast<LPVOID*>(&orig_ExitVehicleJustDown),"CPad::ExitVehicleJustDown");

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
    LogMsg("=== LogiWheelSA (Cars-Only + CamLock + Ignition/Stall + ClutchKick) starting ===");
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
        if (g_fontTex) { g_fontTex->Release(); g_fontTex = nullptr; }
        if (g_poolBallTex) { g_poolBallTex->Release(); g_poolBallTex = nullptr; }
        ReleaseFFB();
        if (g_wheel) { g_wheel->Unacquire(); g_wheel->Release(); g_wheel = nullptr; }
        if (g_di)    { g_di->Release(); g_di = nullptr; }
        DeleteCriticalSection(&g_logCs);
    }
    return TRUE;
}
