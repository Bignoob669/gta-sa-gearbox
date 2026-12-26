// ============================================================================
// LogiWheelSA - GTA SA 1.0 US Steering Wheel ASI Mod (Logitech G27 / DirectInput)
// ============================================================================
// Build: GitHub Actions (Bignoob669/gta-sa-gearbox), Release Win32
// Features:
//   - Cars-only filter (CVehicle::m_nVehicleSubClass 0x594: Auto & Monster Truck)
//   - Hard Vice City camera lock (blocks LX/LY/RX/RY in cars; Q/E drive-by exception)
//   - Engine ignition (G27 Button 4 -> rgbButtons[3], or optional 'G' VK=71) & stalling
//   - Real RPM simulation (wheel-coupled in gear, flywheel inertia free-rev, slip zone,
//     RPM torque curve, rev-limiter fuel-cut bounce, engine braking; clutch-kick removed)
//   - Handling-driven gear counts, gear speeds, drivetrain type & mass (0x384)
//   - Split HUD:
//       * Bottom-right: Big analog RPM needle dial + smaller analog KM/H needle dial
//                       + round Boost gauge + Pool-ball G-force meter (optional gforce.bmp)
//       * Bottom-left (next to minimap): Original H-shifter gate + C/B/T vertical bars
//   - Handbrake on Spacebar only (Handbrake=NONE on wheel)
//   - Mass-scaled bump momentum loss + G27-safe mild Surface/Terrain FFB rattle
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
// GTA SA 1.0 US Verified Addresses & Offsets (plugin-sdk / gta-reversed)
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

    // Camera (plugin-sdk / gta-reversed verified for 1.0 US)
    static constexpr uintptr_t ADDR_THE_CAMERA        = 0xB6F028; // CCamera TheCamera
    static constexpr uintptr_t ADDR_CAM_RESTORE       = 0x50B930; // CCamera::Restore() __thiscall
    static constexpr uintptr_t ADDR_CAM_PROCESS       = 0x52B730; // CCamera::Process() __thiscall

    static constexpr uintptr_t ADDR_HWND_PS           = 0xC17054;
    static constexpr uintptr_t ADDR_D3D_HWND          = 0xC97C1C; // DirectX HWND copy
    static constexpr uintptr_t ADDR_D3D_DEVICE        = 0xC97C28; // IDirect3DDevice9**
    static constexpr uintptr_t ADDR_GAME_PAUSED       = 0xB7CB48;
    static constexpr uintptr_t ADDR_USER_PAUSED       = 0xB7CB49;
    static constexpr uintptr_t ADDR_MENU_ACTIVE       = 0xBA67A4;

    // CVehicle / CPhysical offsets (plugin-sdk verified for 1.0 US)
    static constexpr uintptr_t VEH_MATRIX_PTR         = 0x14;     // CMatrixLink* (right=+0x00, fwd=+0x10, pos=+0x30)
    static constexpr uintptr_t VEH_MOVE_SPEED         = 0x44;
    static constexpr uintptr_t VEH_TURN_SPEED         = 0x50;     // CVector angular velocity     // CVector (float x, y, z)
    static constexpr uintptr_t VEH_STEER_ANGLE        = 0x494;    // float (radians; + = left, - = right)
    static constexpr uintptr_t VEH_GAS_PEDAL          = 0x49C;    // float (-1.0 reverse .. +1.0 forward)
    static constexpr uintptr_t VEH_BRAKE_PEDAL        = 0x4A0;    // float (0.0 .. 1.0)
    static constexpr uintptr_t VEH_UPGRADES           = 0x43A;    // int16_t m_anUpgrades[15] (plugin-sdk verified)
    static constexpr uintptr_t VEH_HANDLING_PTR       = 0x384;    // tHandlingData*
    static constexpr uintptr_t VEH_SUBCLASS           = 0x594;    // uint32_t m_nVehicleSubClass (0=Auto, 1=MonsterTruck)
    static constexpr uintptr_t HANDLING_MASS          = 0x04;     // float m_fMass inside tHandlingData
    static constexpr uintptr_t HANDLING_TRACT_MULT    = 0x28;     // float fTractionMultiplier
    static constexpr uintptr_t HANDLING_TRACT_LOSS    = 0xA4;     // float fTractionLoss
    static constexpr uintptr_t HANDLING_TRACT_BIAS    = 0xA8;     // float fTractionBias (higher = more front grip)
    static constexpr uintptr_t HANDLING_BRAKE_BIAS    = 0x98;     // float fBrakeBias (0=rear .. 1=front)
    static constexpr uintptr_t HANDLING_SUSP_FORCE    = 0xAC;     // float fSuspensionForceLevel
    static constexpr uintptr_t HANDLING_SUSP_DAMP     = 0xB0;     // float fSuspensionDampingLevel
    static constexpr uintptr_t HANDLING_MONETARY_VAL  = 0xD8;     // uint32_t nMonetaryValue (handling.cfg)
    static constexpr uintptr_t HANDLING_TRANS_BASE    = 0x2C;     // cTransmission inside tHandlingData (0x2C+0x48=0x74)
    static constexpr uintptr_t TRANS_DRIVE_TYPE       = 0x48;     // char 'F', 'R', '4'
    static constexpr uintptr_t TRANS_ENGINE_TYPE      = 0x49;     // char 'P', 'D', 'E'
    static constexpr uintptr_t TRANS_NUM_GEARS        = 0x4A;     // uint8_t (1..6)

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
    static inline bool IsDriveByLookHeld() {
        return ((GetAsyncKeyState('Q') & 0x8000) != 0) ||
               ((GetAsyncKeyState('E') & 0x8000) != 0);
    }
}

// ============================================================================
// Telemetry Snapshot
// ============================================================================
struct WheelTelemetry {
    bool  deviceReady;
    bool  inVehicle;    // True ONLY inside a supported car
    bool  engineOn;
    bool  engineStalled;
    bool  camLockActive;
    char  driveType;    // 'R', '4', 'F'
    float carMassKg;
    float steer;        // -1.0 (left) .. +1.0 (right)
    float throttle;     //  0.0 ..  1.0 (raw pedal)
    float appliedGas;   // -1.0 ..  1.0 (after gearbox / RPM curve / ignition)
    float brake;        //  0.0 ..  1.0 (raw pedal)
    float appliedBrake; //  0.0 ..  1.0 (softened + engine brake + anti-reverse)
    float clutch;       //  0.0 ..  1.0
    int   gear;         // -1 = R, 0 = N, 1..6 = forward gears
    int   maxGears;     // 1..6 from vehicle handling data
    float speedKmh;
    float gearMaxKmh;
    float rpmNorm;      // 0.0 .. 1.0 real simulated RPM
    float rpmValue;     // 0 .. 8000 RPM
    bool  hitLimiter;
    bool  ffbTestActive;
    float gLat;         // Lateral G
    float gLon;         // Longitudinal G
    float boostBar;     // Live turbo pressure (-0.4 vac .. +MaxBoostBar)
    float boostNorm;    // 0.0 .. 1.0 gauge sweep
    float brakeTempC;       // Average/peak rotor temperature (35 .. 900 C)
    float brakeHeatNorm;    // 0.0 .. 1.0 peak heat bar
    float wheelTempNorm[4]; // Per-wheel heat (0=FL, 1=FR, 2=RL, 3=RR)
    bool  brakesMelting;    // True when >= melt temp
    float aeroDownforce;// Installed aero downforce coeff (0.0 .. ~1.5)
    float aeroDrag;     // Installed aero drag multiplier (1.0 = stock)
    int   aeroParts;    // Number of detected aero tuning parts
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

    // Handbrake on Spacebar only by default (-1 = NONE on wheel)
    int btnHandbrake                  = -1;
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

    // Engine ignition, stalling & real RPM simulation
    bool  requireIgnition             = true;
    int   btnIgnition                 = 3;    // Button 4 in Logitech G27 Profiler (0-based = 3)
    int   ignitionKeyVK               = 0;    // Optional keyboard VK (71 = 'G')
    bool  requireNeutralOrClutchStart = true;
    bool  enableStalling              = true;
    float stallSpeedKmh               = 4.0f;
    float idleRpm                     = 880.0f;
    float redlineRpm                  = 8000.0f;
    float engineBraking               = 0.14f;
    float pedImpactDrag               = 1.0f; // Mass-scaled bump drag multiplier

    // Turbo Boost Gauge
    bool  turboEnabled                = true;
    float turboMaxBar                 = 1.2f;
    float turboSpoolRpm               = 0.36f;
    float turboBoostPower             = 0.20f;

    // Brake Heat, Fade & Melting
    bool  brakeHeatEnabled            = true;
    float brakeHeatRate               = 1.35f;
    float brakeCoolRate               = 1.00f;
    float brakeFadeTempC              = 420.0f;
    float brakeMeltTempC              = 700.0f;

    // Component-Based Aerodynamics (reads CVehicle::m_anUpgrades[15])
    bool  aeroEnabled                 = true;
    float aeroDragScale               = 1.00f;
    float aeroDownforceScale          = 1.00f;

    // Force Feedback
    bool  ffbEnabled                  = true;
    bool  exclusiveMode               = true;
    int   ffbStrength                 = 100;
    int   ffbCentering                = 35;
    int   ffbCenteringSpeedGain       = 45;
    int   ffbDamper                   = 15;
    int   ffbOnFootCentering          = 20;
    int   ffbSurface                  = 28;   // Mild G27-safe terrain/bump rattle (0..60 capped)

    // HUD layout (split: dials bottom-right, minimap shifter+bars bottom-left)
    bool  hudEnabled                  = true;
    int   hudOffsetRight              = 24;
    int   hudOffsetBottom             = 24;
    float hudScale                    = 1.0f;
    float hudRpmRadius                = 84.0f;
    float hudSpeedoRadius             = 56.0f;
    float hudSpeedoMaxKmh             = 240.0f;
    int   hudLeftOffsetX              = 315;  // Right of GTA SA minimap
    int   hudLeftOffsetBottom         = 24;

    int ffbTestHotkeyVK               = VK_F10;
};

static Config g_cfg;

// ============================================================================
// Logging
// ============================================================================
static std::string g_baseDir;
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

    g_cfg.btnHandbrake          = ParseButtonToken(ReadIniStr("Buttons", "Handbrake", "NONE"), -1);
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
    g_cfg.idleRpm                     = ReadIniFloat("Engine", "IdleRpm", 880.0f);
    g_cfg.redlineRpm                  = ReadIniFloat("Engine", "RedlineRpm", 8000.0f);
    g_cfg.engineBraking               = ReadIniFloat("Engine", "EngineBraking", 0.14f);
    g_cfg.pedImpactDrag               = ReadIniFloat("Engine", "PedImpactDrag", 1.0f);

    g_cfg.turboEnabled          = ReadIniBool("Turbo", "Enabled", true);
    g_cfg.turboMaxBar           = ReadIniFloat("Turbo", "MaxBoostBar", 1.2f);
    g_cfg.turboSpoolRpm         = ReadIniFloat("Turbo", "SpoolRpm", 0.36f);
    g_cfg.turboBoostPower       = ReadIniFloat("Turbo", "BoostPower", 0.20f);

    g_cfg.brakeHeatEnabled      = ReadIniBool("Brakes", "HeatEnabled", true);
    g_cfg.brakeHeatRate         = ReadIniFloat("Brakes", "HeatRate", 1.35f);
    g_cfg.brakeCoolRate         = ReadIniFloat("Brakes", "CoolRate", 1.00f);
    g_cfg.brakeFadeTempC        = ReadIniFloat("Brakes", "FadeTempC", 420.0f);
    g_cfg.brakeMeltTempC        = ReadIniFloat("Brakes", "MeltTempC", 700.0f);

    g_cfg.aeroEnabled           = ReadIniBool("Aero", "Enabled", true);
    g_cfg.aeroDragScale         = ReadIniFloat("Aero", "DragScale", 1.00f);
    g_cfg.aeroDownforceScale    = ReadIniFloat("Aero", "DownforceScale", 1.00f);

    g_cfg.ffbEnabled            = ReadIniBool("ForceFeedback", "Enabled", true);
    g_cfg.exclusiveMode         = ReadIniBool("ForceFeedback", "ExclusiveMode", true);
    g_cfg.ffbStrength           = ReadIniInt("ForceFeedback", "Strength", 100);
    g_cfg.ffbCentering          = ReadIniInt("ForceFeedback", "Centering", 35);
    g_cfg.ffbCenteringSpeedGain = ReadIniInt("ForceFeedback", "CenteringSpeedGain", 45);
    g_cfg.ffbDamper             = ReadIniInt("ForceFeedback", "Damper", 15);
    g_cfg.ffbOnFootCentering    = ReadIniInt("ForceFeedback", "OnFootCentering", 20);
    g_cfg.ffbSurface            = ReadIniInt("ForceFeedback", "SurfaceFFB", 28);

    g_cfg.hudEnabled            = ReadIniBool("HUD", "Enabled", true);
    g_cfg.hudOffsetRight        = ReadIniInt("HUD", "OffsetRight", 24);
    g_cfg.hudOffsetBottom       = ReadIniInt("HUD", "OffsetBottom", 24);
    g_cfg.hudScale              = ReadIniFloat("HUD", "Scale", 1.0f);
    g_cfg.hudRpmRadius          = ReadIniFloat("HUD", "RpmRadius", 84.0f);
    g_cfg.hudSpeedoRadius       = ReadIniFloat("HUD", "SpeedoRadius", 56.0f);
    g_cfg.hudSpeedoMaxKmh       = ReadIniFloat("HUD", "SpeedoMaxKmh", 240.0f);
    g_cfg.hudLeftOffsetX        = ReadIniInt("HUD", "LeftOffsetX", 315);
    g_cfg.hudLeftOffsetBottom   = ReadIniInt("HUD", "LeftOffsetBottom", 24);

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
// FFB Update (Dynamic Impact + Cornering Pull + Safe Mild Surface Rattle)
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
    float surfCap = std::clamp(static_cast<float>(g_cfg.ffbSurface) / 100.0f, 0.0f, 0.60f);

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

                // Heavy impact / wall / lamp-smash jolt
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
                // Lighter bump (pedestrian hit / curb / dirt hop) -> mild thud
                else if (dSpeed > 2.2f && speedKmh > 6.0f && now - s_lastRumbleMs > 140) {
                    float thud = std::clamp(dSpeed / 8.0f, 0.25f, 0.85f);
                    TriggerRumble(static_cast<DWORD>(thud * 4200.0f * strengthScale), 110);
                    s_lastRumbleMs = now;
                }
                // G27-safe mild surface/terrain rattle driven by vertical suspension chatter
                else if (surfCap > 0.01f && speedKmh > 4.0f) {
                    float bumpZ = fabsf(dvz) * 180.0f;
                    if (bumpZ > 0.65f && now - s_lastRumbleMs > 90) {
                        float tex = std::clamp(bumpZ / 5.5f, 0.15f, 1.0f) * surfCap;
                        TriggerRumble(static_cast<DWORD>(std::clamp(tex * 4500.0f * strengthScale, 400.0f, 3200.0f)), 70);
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
// Safe Manual Gearbox, Ignition/Stalling & Real RPM Simulation
// (NO unsafe writes to m_nCurrentGear 0x4B4!)
// ============================================================================
static int   g_currentGear    = 0;
static int   g_carMaxGears    = 6;
static char  g_carDriveType   = 'R';
static float g_carMassKg      = 1500.0f;
static void* g_lastVehPtr     = nullptr;
static void* g_lastAnyVehPtr  = nullptr;
static bool  g_engineOn       = false;
static bool  g_engineStalled  = false;
static float g_carGearCaps[7] = { 0.0f, 45.0f, 85.0f, 125.0f, 165.0f, 205.0f, 250.0f };

static const float kGearTorque[7] = { 0.0f, 1.00f, 0.86f, 0.74f, 0.62f, 0.50f, 0.42f };
static constexpr float kReverseTorque = 0.75f;

// Realistic engine torque curve peaking across the midrange powerband
static float EngineTorqueCurve(float rpmNorm) {
    if (rpmNorm < 0.12f) return 0.45f;
    if (rpmNorm < 0.58f) return 0.55f + (rpmNorm - 0.12f) / 0.46f * 0.45f; // builds to 1.00
    if (rpmNorm < 0.82f) return 1.00f;                                      // peak powerband
    return std::max(0.60f, 1.00f - (rpmNorm - 0.82f) / 0.18f * 0.35f);     // tapers near redline
}

// Brake thermal state & component-based aero state (per current vehicle)
static float g_brakeTempC      = 35.0f;
static float g_wheelTempC[4]   = { 35.0f, 35.0f, 35.0f, 35.0f }; // FL, FR, RL, RR
static uint32_t g_carValue     = 20000;
static float g_carBrakeBias    = 0.55f;
static float g_carSuspForce    = 1.2f;
static float g_carSuspDamp     = 0.12f;
static uintptr_t g_lastHandlingPtr = 0;
static bool  g_hasOrigTract    = false;
static float g_origTractMult   = 0.70f;
static float g_origTractLoss   = 0.80f;
static float g_origTractBias   = 0.50f;

static void RestoreOriginalTraction() {
    if (g_hasOrigTract && g_lastHandlingPtr > 0x10000) {
        *reinterpret_cast<float*>(g_lastHandlingPtr + GTASA::HANDLING_TRACT_MULT) = g_origTractMult;
        *reinterpret_cast<float*>(g_lastHandlingPtr + GTASA::HANDLING_TRACT_LOSS) = g_origTractLoss;
        *reinterpret_cast<float*>(g_lastHandlingPtr + GTASA::HANDLING_TRACT_BIAS) = g_origTractBias;
    }
    g_hasOrigTract = false;
    g_lastHandlingPtr = 0;
}
static float g_aeroFrontDF     = 0.0f;
static float g_aeroRearDF      = 0.0f;
static float g_aeroDragMult    = 1.0f;
static float g_aeroCoolBonus   = 1.0f;
static int   g_aeroPartCount   = 0;
static DWORD g_lastAeroScanMs  = 0;
static uint32_t g_lastAeroSig  = 0;

static void RefreshVehicleHandling(void* veh) {
    if (!veh) {
        RestoreOriginalTraction();
        g_lastVehPtr = nullptr;
        g_carMaxGears = 6;
        g_carDriveType = 'R';
        g_carMassKg = 1500.0f;
        g_engineOn = !g_cfg.requireIgnition;
        g_engineStalled = false;
        return;
    }
    if (veh == g_lastVehPtr) return;
    RestoreOriginalTraction();
    g_lastVehPtr = veh;

    g_engineOn = !g_cfg.requireIgnition;
    g_engineStalled = false;
    g_carMaxGears = 6;
    g_carDriveType = 'R';
    g_carMassKg = 1500.0f;
    g_brakeTempC = 35.0f;
    for (int w = 0; w < 4; ++w) g_wheelTempC[w] = 35.0f;
    g_carValue = 20000;
    g_carBrakeBias = 0.55f;
    g_carSuspForce = 1.2f;
    g_carSuspDamp = 0.12f;
    g_lastAeroSig = 0;
    g_lastAeroScanMs = 0;
    for (int i = 1; i <= 6; ++i) g_carGearCaps[i] = g_cfg.gearMaxKmh[i];

    uintptr_t v = reinterpret_cast<uintptr_t>(veh);
    uintptr_t handling = *reinterpret_cast<uintptr_t*>(v + GTASA::VEH_HANDLING_PTR);
    if (!handling || handling < 0x10000) return;

    // Cache stock traction values before any live modulation
    float tm = *reinterpret_cast<float*>(handling + GTASA::HANDLING_TRACT_MULT);
    float tl = *reinterpret_cast<float*>(handling + GTASA::HANDLING_TRACT_LOSS);
    float tb = *reinterpret_cast<float*>(handling + GTASA::HANDLING_TRACT_BIAS);
    if (tm >= 0.2f && tm <= 3.0f && tl >= 0.2f && tl <= 3.0f && tb >= 0.1f && tb <= 0.9f) {
        g_lastHandlingPtr = handling;
        g_origTractMult   = tm;
        g_origTractLoss   = tl;
        g_origTractBias   = tb;
        g_hasOrigTract    = true;
    }
    float mass = *reinterpret_cast<float*>(handling + GTASA::HANDLING_MASS);
    if (mass >= 300.0f && mass <= 60000.0f) g_carMassKg = mass;
    float bBias = *reinterpret_cast<float*>(handling + GTASA::HANDLING_BRAKE_BIAS);
    if (bBias >= 0.1f && bBias <= 0.9f) g_carBrakeBias = bBias;
    float sForce = *reinterpret_cast<float*>(handling + GTASA::HANDLING_SUSP_FORCE);
    if (sForce >= 0.3f && sForce <= 5.0f) g_carSuspForce = sForce;
    float sDamp = *reinterpret_cast<float*>(handling + GTASA::HANDLING_SUSP_DAMP);
    if (sDamp >= 0.02f && sDamp <= 1.0f) g_carSuspDamp = sDamp;
    uint32_t mVal = *reinterpret_cast<uint32_t*>(handling + GTASA::HANDLING_MONETARY_VAL);
    if (mVal >= 1 && mVal <= 10000000) g_carValue = mVal;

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
        LogMsg("Handling loaded: mass=%.0fkg drive=%c eng=%c gears=%d | R=%.0f 1=%.0f 2=%.0f 3=%.0f 4=%.0f 5=%.0f 6=%.0f",
               g_carMassKg, driveType, engineType, g_carMaxGears,
               g_carGearCaps[0], g_carGearCaps[1], g_carGearCaps[2], g_carGearCaps[3],
               g_carGearCaps[4], g_carGearCaps[5], g_carGearCaps[6]);
    } else {
        LogMsg("Handling check skipped (drive=0x%02X eng=0x%02X nGears=%u); using INI defaults (6 gears).",
               static_cast<unsigned char>(driveType), static_cast<unsigned char>(engineType), nGears);
    }

    if (g_currentGear > g_carMaxGears) g_currentGear = 0;
}

static void RefreshVehicleAero(void* veh, bool forceScan) {
    if (!veh || !g_cfg.aeroEnabled) {
        g_aeroFrontDF = 0.0f;
        g_aeroRearDF = 0.0f;
        g_aeroDragMult = 1.0f;
        g_aeroCoolBonus = 1.0f;
        g_aeroPartCount = 0;
        return;
    }
    DWORD now = GetTickCount();
    if (!forceScan && g_lastAeroScanMs > 0 && (now - g_lastAeroScanMs) < 1000) return;
    g_lastAeroScanMs = now;

    uintptr_t v = reinterpret_cast<uintptr_t>(veh);
    const int16_t* upg = reinterpret_cast<const int16_t*>(v + GTASA::VEH_UPGRADES);

    float frontDF = 0.0f, rearDF = 0.0f, dragAdd = 0.0f, coolAdd = 0.0f;
    int spoilers = 0, frontBump = 0, rearDiff = 0, skirts = 0, vents = 0, softTop = 0;
    uint32_t sig = 2166136261u;

    for (int i = 0; i < 15; ++i) {
        int id = static_cast<int>(upg[i]);
        if (id < 1000 || id > 1193) continue;
        sig = (sig ^ static_cast<uint32_t>(id + i * 31)) * 16777619u;

        // Rear Spoilers / Wings (open.mp verified GTA SA component IDs)
        switch (id) {
            case 1015: case 1023: case 1049: case 1058:
            case 1138: case 1147: case 1162: case 1164:
                rearDF += 0.45f; dragAdd += 0.08f; ++spoilers;
                break;
            case 1000: case 1001: case 1002: case 1003:
            case 1014: case 1016: case 1050: case 1060:
            case 1139: case 1146: case 1158: case 1163:
                rearDF += 0.26f; dragAdd += 0.04f; ++spoilers;
                break;
            // Front Bumpers / Splitters (Wheel Arch Angels)
            case 1152: case 1153: case 1155: case 1157:
            case 1160: case 1165: case 1166: case 1169:
            case 1170: case 1171: case 1172: case 1173:
                frontDF += 0.22f; dragAdd += 0.03f; ++frontBump; coolAdd += 0.12f;
                break;
            // Rear Bumpers / Diffusers (Wheel Arch Angels)
            case 1140: case 1141: case 1148: case 1149:
            case 1150: case 1151: case 1154: case 1156:
            case 1159: case 1161: case 1167: case 1168:
                rearDF += 0.14f; dragAdd -= 0.02f; ++rearDiff;
                break;
            // Side Skirts (underbody seal / ground effect)
            case 1007: case 1017: case 1026: case 1027:
            case 1030: case 1031: case 1036: case 1039:
            case 1040: case 1041: case 1047: case 1048:
            case 1051: case 1052: case 1056: case 1057:
            case 1062: case 1063: case 1069: case 1070:
            case 1071: case 1072: case 1090: case 1093:
            case 1094: case 1095:
                frontDF += 0.03f; rearDF += 0.04f; dragAdd -= 0.008f; ++skirts;
                break;
            // Roof Scoops / Vents (cooling + slight aero drag)
            case 1006: case 1032: case 1033: case 1035:
            case 1038: case 1053: case 1054: case 1055:
            case 1061: case 1067: case 1068: case 1088:
            case 1091:
                dragAdd += 0.03f; coolAdd += 0.18f; ++vents;
                break;
            // Convertible / Soft-top roof (extra drag)
            case 1103: case 1131:
                dragAdd += 0.10f; ++softTop;
                break;
            default:
                break;
        }
    }

    g_aeroFrontDF   = std::clamp(frontDF, 0.0f, 0.8f);
    g_aeroRearDF    = std::clamp(rearDF,  0.0f, 1.0f);
    g_aeroDragMult  = std::clamp(1.0f + dragAdd, 0.88f, 1.45f);
    g_aeroCoolBonus = std::clamp(1.0f + coolAdd, 1.0f, 1.60f);
    g_aeroPartCount = spoilers + frontBump + rearDiff + skirts + vents + softTop;

    if (forceScan || sig != g_lastAeroSig) {
        g_lastAeroSig = sig;
        LogMsg("Aero updated: spoiler=%d front=%d diff=%d skirts=%d vents=%d top=%d | DF=%.2f (F=%.2f R=%.2f) drag=%.2f cool=%.2f",
               spoilers, frontBump, rearDiff, skirts, vents, softTop,
               g_aeroFrontDF + g_aeroRearDF, g_aeroFrontDF, g_aeroRearDF,
               g_aeroDragMult, g_aeroCoolBonus);
    }
}

static void UpdateGearboxAndVehicle(void* veh) {
    static DWORD s_lastTick = 0;
    DWORD now = GetTickCount();
    float dt = (s_lastTick > 0) ? std::clamp((now - s_lastTick) / 1000.0f, 0.004f, 0.1f) : 0.016f;
    s_lastTick = now;

    RefreshVehicleHandling(veh);
    RefreshVehicleAero(veh, g_lastAeroScanMs == 0);
    g_telemetry.maxGears  = g_carMaxGears;
    g_telemetry.driveType = g_carDriveType;
    g_telemetry.carMassKg = g_carMassKg;

    if (!veh || !g_telemetry.inVehicle) {
        g_telemetry.appliedGas = 0.0f;
        g_telemetry.appliedBrake = 0.0f;
        return;
    }

    // Read H-shifter gear
    if (g_cfg.gearboxEnabled) {
        int desiredGear = 0;
        if      (IsButtonDown(g_cfg.btnGear1))       desiredGear = 1;
        else if (IsButtonDown(g_cfg.btnGear2))       desiredGear = 2;
        else if (IsButtonDown(g_cfg.btnGear3))       desiredGear = 3;
        else if (IsButtonDown(g_cfg.btnGear4))       desiredGear = 4;
        else if (IsButtonDown(g_cfg.btnGear5))       desiredGear = 5;
        else if (IsButtonDown(g_cfg.btnGear6))       desiredGear = 6;
        else if (IsButtonDown(g_cfg.btnGearReverse)) desiredGear = -1;

        if (desiredGear > g_carMaxGears) {
            if (g_engineOn) {
                g_engineOn = false;
                g_engineStalled = true;
                if (g_cfg.ffbEnabled) TriggerRumble(7500, 260);
                LogMsg("Engine STALLED: shifted into gear %d (car only has %d gears).", desiredGear, g_carMaxGears);
            }
            desiredGear = 0;
        }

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

    uintptr_t v = reinterpret_cast<uintptr_t>(veh);
    float* velPtr = reinterpret_cast<float*>(v + GTASA::VEH_MOVE_SPEED);
    float vx = velPtr[0], vy = velPtr[1], vz = velPtr[2];
    float speedKmh = sqrtf(vx * vx + vy * vy + vz * vz) * 180.0f;

    // Mass-scaled momentum drop on sharp bumps (cooldown prevents runaway braking loop)
    static float s_prevSpdDropCheck = 0.0f;
    static bool  s_hasPrevSpdCheck  = false;
    static DWORD s_lastImpactDragMs = 0;
    float rawSpeedKmh = speedKmh;
    if (s_hasPrevSpdCheck && g_cfg.pedImpactDrag > 0.01f && speedKmh > 12.0f &&
        g_telemetry.brake < 0.05f && (now - s_lastImpactDragMs > 150)) {
        float dSpd = s_prevSpdDropCheck - speedKmh;
        if (dSpd > 3.5f && dSpd < 18.0f && dt < 0.05f) {
            float massFactor = std::clamp(1500.0f / g_carMassKg, 0.35f, 1.8f);
            float damp = std::clamp(1.0f - 0.035f * massFactor * g_cfg.pedImpactDrag, 0.85f, 0.995f);
            velPtr[0] *= damp;
            velPtr[1] *= damp;
            vx = velPtr[0]; vy = velPtr[1];
            speedKmh = sqrtf(vx * vx + vy * vy + vz * vz) * 180.0f;
            s_lastImpactDragMs = now;
        }
    }
    s_prevSpdDropCheck = rawSpeedKmh;
    s_hasPrevSpdCheck = true;
    g_telemetry.speedKmh = speedKmh;

    bool clutchPressed = g_cfg.clutchEnabled && (g_telemetry.clutch > g_cfg.clutchBitePoint);

    // Engine ignition (G27 Profiler Button 4 = 3, or optional keyboard VK)
    static bool s_prevIgnKey = false;
    bool ignKeyPressed = false;
    if (g_cfg.ignitionKeyVK > 0) {
        bool down = (GetAsyncKeyState(g_cfg.ignitionKeyVK) & 0x8000) != 0;
        ignKeyPressed = down && !s_prevIgnKey;
        s_prevIgnKey = down;
    }
    if ((g_cfg.btnIgnition >= 0 && IsButtonJustPressed(g_cfg.btnIgnition)) || ignKeyPressed) {
        if (!g_engineOn) {
            bool canStart = !g_cfg.requireNeutralOrClutchStart || (g_currentGear == 0) || clutchPressed;
            if (canStart) {
                g_engineOn = true;
                g_engineStalled = false;
                if (g_cfg.ffbEnabled) TriggerRumble(3500, 180);
                LogMsg("Engine STARTED (gear=%d clu=%.2f)", g_currentGear, g_telemetry.clutch);
            } else {
                LogMsg("Ignition blocked: shift to Neutral or press clutch.");
            }
        } else {
            g_engineOn = false;
            g_engineStalled = false;
            LogMsg("Engine STOPPED.");
        }
    }

    // Current gear speed cap
    float gearMax = 0.0f;
    if (g_currentGear == -1) {
        gearMax = (g_carGearCaps[0] > 5.0f) ? g_carGearCaps[0] : g_cfg.reverseMaxKmh;
    } else if (g_currentGear >= 1 && g_currentGear <= 6) {
        gearMax = g_carGearCaps[g_currentGear];
    }

    // ------------------------------------------------------------------------
    // REAL RPM SIMULATION (wheel-coupled + flywheel inertia + slip zone)
    // ------------------------------------------------------------------------
    static float s_rpmNorm = 0.11f;
    static float s_limiterTimer = 0.0f;
    const float idleNorm = std::clamp(g_cfg.idleRpm / std::max(3000.0f, g_cfg.redlineRpm), 0.08f, 0.20f);
    float clutchCoupling = 1.0f;

    if (!g_engineOn) {
        s_rpmNorm = std::max(0.0f, s_rpmNorm - 1.8f * dt);
    } else {
        // Free-rev target (driven purely by throttle)
        float freeTarget = idleNorm + g_telemetry.throttle * (1.0f - idleNorm);
        // Wheel-coupled target (locked to vehicle speed / gear ratio)
        float wheelTarget = (gearMax > 1.0f)
            ? (idleNorm + std::clamp(speedKmh / gearMax, 0.0f, 1.04f) * (1.0f - idleNorm))
            : idleNorm;

        // Compute coupling factor: 0.0 = decoupled (Neutral / full clutch), 1.0 = locked
        float coupling = 1.0f;
        if (g_currentGear == 0) {
            coupling = 0.0f;
        } else if (g_cfg.clutchEnabled) {
            if (g_telemetry.clutch >= g_cfg.clutchBitePoint) {
                coupling = 0.0f;
            } else if (g_telemetry.clutch > g_cfg.clutchDeadzone) {
                // Smooth slip zone between deadzone and bite point
                coupling = 1.0f - (g_telemetry.clutch - g_cfg.clutchDeadzone) /
                                  std::max(0.05f, g_cfg.clutchBitePoint - g_cfg.clutchDeadzone);
            }
        }

        clutchCoupling = coupling;
        // Blend decoupled engine speed (flywheel inertia) with wheel-coupled speed
        float targetRpm = freeTarget * (1.0f - coupling) + wheelTarget * coupling;
        float upRate   = (coupling < 0.5f) ? 4.2f : 7.5f;   // Free-rev climbs with flywheel inertia
        float downRate = (coupling < 0.5f) ? 2.6f : 6.0f;   // Natural flywheel fall-off on lift
        float rate = (targetRpm > s_rpmNorm) ? upRate : downRate;
        s_rpmNorm += (targetRpm - s_rpmNorm) * std::clamp(rate * dt, 0.0f, 1.0f);
    }
    s_rpmNorm = std::clamp(s_rpmNorm, 0.0f, 1.0f);

    // Rev limiter fuel-cut bounce above 97% RPM
    bool hitLimit = false;
    bool limiterCut = false;
    if (g_engineOn && s_rpmNorm >= 0.97f && g_telemetry.throttle > 0.1f) {
        hitLimit = true;
        s_limiterTimer += dt;
        if (fmodf(s_limiterTimer, 0.09f) < 0.045f) {
            limiterCut = true;
            s_rpmNorm = 0.95f;
        }
    } else {
        s_limiterTimer = 0.0f;
    }

    g_telemetry.rpmNorm  = s_rpmNorm;
    g_telemetry.rpmValue = s_rpmNorm * g_cfg.redlineRpm;

    // Stall check
    static float s_stallAccum = 0.0f;
    if (g_engineOn && g_cfg.enableStalling && g_cfg.gearboxEnabled && g_currentGear != 0 && !clutchPressed) {
        bool launchStall = (speedKmh < g_cfg.stallSpeedKmh && g_telemetry.throttle < 0.22f && s_rpmNorm < (idleNorm + 0.06f));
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

    // Keep m_fGasPedal strong in higher gears so GTA SA's engine audio stays loud & alive!
    // Apply gentler high-gear acceleration via subtle drag scaling instead of starving gas.
    float gas = g_telemetry.throttle;
    static const float kAudioGasFloor[7] = { 0.0f, 1.00f, 0.96f, 0.90f, 0.85f, 0.80f, 0.76f };
    if (!g_engineOn || clutchPressed) {
        gas = 0.0f;
    } else if (g_cfg.gearboxEnabled) {
        float rpmTq = EngineTorqueCurve(s_rpmNorm);
        if (g_currentGear == 0) {
            if (g_cfg.neutralBlocksThrottle) gas = 0.0f;
        } else if (g_currentGear == -1) {
            if (speedKmh >= gearMax) { gas = 0.0f; hitLimit = true; }
            else gas = -g_telemetry.throttle * std::max(0.65f, kReverseTorque * rpmTq);
        } else if (g_currentGear >= 1 && g_currentGear <= 6) {
            if (speedKmh >= gearMax) { gas = 0.0f; hitLimit = true; }
            else {
                float audioGas = g_telemetry.throttle * kAudioGasFloor[g_currentGear] * std::max(0.75f, rpmTq);
                gas = std::clamp(audioGas, 0.0f, 1.0f);
                // Smoothly scale real acceleration rate by gear ratio (without killing engine sound!)
                float targetAccelScale = kGearTorque[g_currentGear] * rpmTq;
                if (g_currentGear >= 3 && gearMax > 1.0f && speedKmh < gearMax * 0.35f) targetAccelScale *= 0.50f;
                if (g_telemetry.throttle > 0.1f && speedKmh > 6.0f && targetAccelScale < 0.85f) {
                    float drag = 1.0f - (0.85f - targetAccelScale) * 0.0014f * (dt * 60.0f);
                    drag = std::clamp(drag, 0.97f, 1.0f);
                    velPtr[0] *= drag;
                    velPtr[1] *= drag;
                    vx = velPtr[0]; vy = velPtr[1];
                }
            }
        }
    }
    // Gentler rev-limiter fuel cut (avoids violent 11 Hz 0->1 suspension flop)
    if (limiterCut && gas > 0.25f) {
        gas *= 0.25f;
    }

    // Over-rev downshift engine-lock drag (e.g. dropping 4 -> 3 past gear cap).
    // NO scripted yaw nudge! Slides now come purely from native tire-traction modulation below.
    float rawWheelRatio = (gearMax > 1.0f) ? (speedKmh / gearMax) : 0.0f;
    if (g_engineOn && g_currentGear >= 1 && g_currentGear <= 6 && !clutchPressed && gearMax > 1.0f && rawWheelRatio > 1.00f) {
        float overDrag = std::clamp(1.0f - 0.008f * (rawWheelRatio - 1.00f) * (dt * 60.0f), 0.96f, 1.0f);
        velPtr[0] *= overDrag;
        velPtr[1] *= overDrag;
        vx = velPtr[0]; vy = velPtr[1];
        if (g_cfg.ffbEnabled) TriggerRumble(4200, 90);
    }

    // Live G-Force (projected onto car CMatrix forward/right axes)
    static bool  s_hasPrevG = false;
    static float s_prevGVx  = 0.0f, s_prevGVy = 0.0f, s_prevGVz = 0.0f;
    static float s_gLatSm   = 0.0f, s_gLonSm  = 0.0f;
    if (s_hasPrevG && dt > 0.002f) {
        float ax = (vx - s_prevGVx) * 50.0f / dt;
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
        s_gLatSm += (std::clamp(rawLat, -1.8f, 1.8f) - s_gLatSm) * 0.22f;
        s_gLonSm += (std::clamp(rawLon, -1.8f, 1.8f) - s_gLonSm) * 0.22f;
    }
    s_prevGVx = vx; s_prevGVy = vy; s_prevGVz = vz; s_hasPrevG = true;
    g_telemetry.gLat = s_gLatSm;
    g_telemetry.gLon = s_gLonSm;

    // Idle engine shake on high-value cars (nMonetaryValue from handling.cfg)
    if (g_engineOn && speedKmh < 3.0f && s_rpmNorm < 0.28f && g_carValue >= 35000) {
        float valNorm = std::clamp((static_cast<float>(g_carValue) - 35000.0f) / 115000.0f, 0.2f, 1.0f);
        float tSec = static_cast<float>(GetTickCount() % 100000) * 0.001f;
        float lope = sinf(tSec * 22.0f) * 0.65f + sinf(tSec * 47.0f) * 0.35f;
        float* turnX = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 0);
        float* turnY = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 4);
        *turnX = std::clamp(*turnX + lope * 0.0012f * valNorm * (dt * 60.0f), -0.35f, 0.35f);
        *turnY = std::clamp(*turnY + cosf(tSec * 19.0f) * 0.0016f * valNorm * (dt * 60.0f), -0.35f, 0.35f);
    }

    // Native GTA SA suspension handles body pitch & roll directly (no artificial turnX/turnY push that can flip cars).

    // Turbo boost simulation (works on every car)
    static float s_boostNorm = 0.0f;
    float maxBar = std::max(0.2f, g_cfg.turboMaxBar);
    float targetBoost = 0.0f;
    if (g_cfg.turboEnabled && g_engineOn) {
        if (g_telemetry.throttle > 0.08f && g_telemetry.rpmNorm > g_cfg.turboSpoolRpm && g_currentGear != 0 && clutchCoupling > 0.25f) {
            float rpmBand = std::clamp((g_telemetry.rpmNorm - g_cfg.turboSpoolRpm) / std::max(0.1f, 1.0f - g_cfg.turboSpoolRpm), 0.0f, 1.0f);
            targetBoost = rpmBand * g_telemetry.throttle * std::clamp(clutchCoupling * 1.15f, 0.4f, 1.0f);
        }
        float spoolRate = (targetBoost > s_boostNorm) ? (4.2f * dt) : (5.5f * dt);
        s_boostNorm += (targetBoost - s_boostNorm) * std::clamp(spoolRate, 0.0f, 1.0f);
        if (gas > 0.0f && g_cfg.turboBoostPower > 0.0f) {
            gas = std::min(1.0f, gas * (1.0f + s_boostNorm * g_cfg.turboBoostPower));
        }
    } else {
        s_boostNorm *= std::max(0.0f, 1.0f - 6.0f * dt);
    }
    static float s_gasSm = 0.0f;
    if (!g_engineOn || clutchPressed || g_currentGear == 0) {
        s_gasSm = 0.0f;
    } else if (gas > s_gasSm) {
        s_gasSm += (gas - s_gasSm) * std::clamp(dt * 12.0f, 0.0f, 1.0f);
    } else {
        s_gasSm += (gas - s_gasSm) * std::clamp(dt * 18.0f, 0.0f, 1.0f);
    }
    gas = s_gasSm;
    g_telemetry.boostNorm = std::clamp(s_boostNorm, 0.0f, 1.0f);
    g_telemetry.boostBar = g_engineOn
        ? (-0.4f * (1.0f - g_telemetry.boostNorm) + maxBar * g_telemetry.boostNorm)
        : 0.0f;

    // Realistic softer brake + engine braking + anti-reverse at stop
    float brkOut = std::clamp(g_telemetry.brake * g_cfg.brakeStrength, 0.0f, 1.0f);
    if (g_engineOn && !clutchPressed && g_currentGear >= 1 && g_telemetry.throttle < 0.05f &&
        speedKmh > 10.0f && s_rpmNorm > 0.35f) {
        float eb = (s_rpmNorm - 0.35f) / 0.65f * g_cfg.engineBraking;
        brkOut = std::clamp(brkOut + eb, 0.0f, 1.0f);
    }
    // Signed forward speed check so holding brake in Neutral/1st-6th NEVER engages GTA SA's reverse!
    float fwdSpeedKmh = speedKmh;
    {
        uintptr_t matPtrB = *reinterpret_cast<uintptr_t*>(v + GTASA::VEH_MATRIX_PTR);
        if (matPtrB && matPtrB > 0x10000) {
            float fx = *reinterpret_cast<float*>(matPtrB + 0x10);
            float fy = *reinterpret_cast<float*>(matPtrB + 0x14);
            fwdSpeedKmh = (vx * fx + vy * fy) * 180.0f;
        }
    }
    if (g_cfg.gearboxEnabled && g_currentGear != -1) {
        if (fwdSpeedKmh <= 1.0f) {
            // Stopped or rolling backward: block GTA SA reverse & hold car smoothly with real brake damping
            brkOut = 0.0f;
            if (g_telemetry.brake > 0.05f) {
                float holdDamp = std::clamp(1.0f - 0.28f * g_telemetry.brake * (dt * 60.0f), 0.65f, 1.0f);
                velPtr[0] *= holdDamp;
                velPtr[1] *= holdDamp;
                vx = velPtr[0]; vy = velPtr[1];
            }
        }
    }

    // --- Brake Heat, Thermal Fade & Melting ---
    bool brakesMelting = false;
    if (g_cfg.brakeHeatEnabled) {
        const float ambientC = 35.0f;
        float massScale = std::clamp(g_carMassKg / 1500.0f, 0.6f, 2.4f);
        // Friction energy scales with braking pressure * speed * mass
        float heatIn = g_telemetry.brake * (speedKmh / 100.0f) * massScale * 185.0f * g_cfg.brakeHeatRate * dt;
        // Airflow cooling scales with speed + aero cooling ducts/vents
        float coolCoeff = (0.045f + (speedKmh / 180.0f) * 0.12f) * g_aeroCoolBonus * g_cfg.brakeCoolRate;
        float coolOut = (g_brakeTempC - ambientC) * coolCoeff * dt;
        g_brakeTempC = std::clamp(g_brakeTempC + heatIn - coolOut, ambientC, 900.0f);
        // Per-wheel rotor heat split (front bias + slight lateral load transfer)
        float fShare = std::clamp(g_carBrakeBias * 1.45f, 0.65f, 1.25f);
        float rShare = std::clamp((1.0f - g_carBrakeBias) * 1.45f, 0.45f, 1.15f);
        float latL   = std::clamp(1.0f + g_telemetry.gLat * 0.25f, 0.75f, 1.30f);
        float latR   = std::clamp(1.0f - g_telemetry.gLat * 0.25f, 0.75f, 1.30f);
        float shares[4] = { fShare * latL, fShare * latR, rShare * latL, rShare * latR };
        float peakT = ambientC;
        for (int w = 0; w < 4; ++w) {
            float wCool = (g_wheelTempC[w] - ambientC) * coolCoeff * dt;
            g_wheelTempC[w] = std::clamp(g_wheelTempC[w] + heatIn * shares[w] - wCool, ambientC, 900.0f);
            if (g_wheelTempC[w] > peakT) peakT = g_wheelTempC[w];
        }
        g_brakeTempC = peakT;

        float fadeStart = std::max(200.0f, g_cfg.brakeFadeTempC);
        float meltTemp  = std::max(fadeStart + 100.0f, g_cfg.brakeMeltTempC);
        float biteMult  = 1.0f;
        if (g_brakeTempC >= meltTemp) {
            brakesMelting = true;
            float over = std::clamp((g_brakeTempC - meltTemp) / 200.0f, 0.0f, 1.0f);
            biteMult = 0.42f - 0.17f * over; // Severely glazed/boiled brakes (42% -> 25%)
            if (g_telemetry.brake > 0.2f && speedKmh > 25.0f && g_cfg.ffbEnabled) {
                TriggerRumble(4200, 90);
            }
        } else if (g_brakeTempC > fadeStart) {
            float t = (g_brakeTempC - fadeStart) / (meltTemp - fadeStart);
            biteMult = 1.0f - 0.58f * t; // Progressive fade (100% -> 42%)
        }
        if (g_telemetry.brake > 0.01f) {
            brkOut *= biteMult;
        }
    } else {
        g_brakeTempC = 35.0f;
        for (int w = 0; w < 4; ++w) g_wheelTempC[w] = 35.0f;
    }

    // --- Component-Based Aerodynamics (quadratic v^2 drag, downforce & yaw stability) ---
    if (g_cfg.aeroEnabled && speedKmh > 30.0f) {
        float vRatio = speedKmh / 200.0f;
        float v2 = vRatio * vRatio;
        // Quadratic aero drag gently resists high-speed travel & coast-down
        float dragForce = 0.0011f * v2 * g_aeroDragMult * g_cfg.aeroDragScale * (dt * 60.0f);
        float dragMult = std::clamp(1.0f - dragForce, 0.985f, 1.0f);
        velPtr[0] *= dragMult;
        velPtr[1] *= dragMult;
        // Downforce from installed wings/splitters/diffusers/skirts
        float totalDF = (g_aeroFrontDF + g_aeroRearDF) * g_cfg.aeroDownforceScale;
        if (totalDF > 0.01f) {
            // Only press down gently when mostly level/grounded so jumps never glitch
            if (fabsf(vz) < 0.12f) {
                velPtr[2] -= 0.0045f * v2 * totalDF * (dt * 60.0f);
            }
            // Rear wing stability is now applied natively via fTractionBias/fTractionMultiplier below.
        }
    }

    // --- Native Tire-Traction Modulation (NO scripted yaw pushes) ---
    if (g_hasOrigTract && g_lastHandlingPtr > 0x10000) {
        float tm = g_origTractMult;
        float tl = g_origTractLoss;
        float tb = g_origTractBias; // higher = more front grip, less rear grip

        // 1) Progressive high-RPM / downshift over-rev rear load (calm enough for clean 1->2 pulls)
        if (g_engineOn && g_currentGear >= 1 && g_currentGear <= 6 && !clutchPressed && speedKmh > 14.0f) {
            float effRpm = std::max(s_rpmNorm, std::clamp(rawWheelRatio, 0.0f, 1.25f));
            if (effRpm > 0.86f) {
                float over = std::clamp((effRpm - 0.86f) / 0.24f, 0.0f, 1.0f);
                if (g_carDriveType == 'R') {
                    tl -= 0.09f * over;
                    tb += 0.035f * over; // progressive rear lightness without snapping out in 2nd
                } else if (g_carDriveType == '4') {
                    tl -= 0.04f * over;
                    tb += 0.015f * over;
                } else if (g_carDriveType == 'F') {
                    tl -= 0.05f * over;
                    tb -= 0.02f * over;
                }
            }
        }

        // 2) Longitudinal weight transfer (subtle so lifting for 1->2 shifts doesn't unload rear)
        if (speedKmh > 15.0f) {
            tb += std::clamp(-s_gLonSm * 0.020f, -0.015f, 0.025f);
        }

        // 3) Aero downforce increases real tire grip proportionally to v^2
        if (g_cfg.aeroEnabled && speedKmh > 40.0f) {
            float vR = speedKmh / 200.0f;
            float v2 = vR * vR;
            float fDF = g_aeroFrontDF * g_cfg.aeroDownforceScale * v2;
            float rDF = g_aeroRearDF  * g_cfg.aeroDownforceScale * v2;
            tm += std::clamp((fDF + rDF) * 0.14f, 0.0f, 0.22f);
            // More rear wing plants rear axle natively (shifts balance rearward)
            tb += std::clamp((fDF - rDF) * 0.05f, -0.06f, 0.04f);
        }

        // Smooth handling transitions so grip never snaps abruptly across shifts or RPM thresholds
        static uintptr_t s_smoothHandlingPtr = 0;
        static float s_tmSm = 1.0f, s_tlSm = 0.8f, s_tbSm = 0.5f;
        if (s_smoothHandlingPtr != g_lastHandlingPtr) {
            s_smoothHandlingPtr = g_lastHandlingPtr;
            s_tmSm = g_origTractMult;
            s_tlSm = g_origTractLoss;
            s_tbSm = g_origTractBias;
        }
        float alpha = std::clamp(dt * 8.0f, 0.0f, 1.0f);
        s_tmSm += (std::clamp(tm, 0.45f, 3.0f) - s_tmSm) * alpha;
        s_tlSm += (std::clamp(tl, 0.35f, 1.5f) - s_tlSm) * alpha;
        s_tbSm += (std::clamp(tb, 0.30f, 0.70f) - s_tbSm) * alpha;

        *reinterpret_cast<float*>(g_lastHandlingPtr + GTASA::HANDLING_TRACT_MULT) = s_tmSm;
        *reinterpret_cast<float*>(g_lastHandlingPtr + GTASA::HANDLING_TRACT_LOSS) = s_tlSm;
        *reinterpret_cast<float*>(g_lastHandlingPtr + GTASA::HANDLING_TRACT_BIAS) = s_tbSm;
    }

    g_telemetry.engineOn      = g_engineOn;
    g_telemetry.engineStalled = g_engineStalled;
    g_telemetry.gearMaxKmh    = gearMax;
    g_telemetry.appliedGas    = gas;
    g_telemetry.appliedBrake  = brkOut;
    g_telemetry.hitLimiter    = hitLimit;
    g_telemetry.brakeTempC    = g_brakeTempC;
    g_telemetry.brakeHeatNorm = std::clamp((g_brakeTempC - 35.0f) / 765.0f, 0.0f, 1.0f);
    for (int w = 0; w < 4; ++w) {
        g_telemetry.wheelTempNorm[w] = std::clamp((g_wheelTempC[w] - 35.0f) / 765.0f, 0.0f, 1.0f);
    }
    g_telemetry.brakesMelting = brakesMelting;
    g_telemetry.aeroDownforce = (g_aeroFrontDF + g_aeroRearDF) * g_cfg.aeroDownforceScale;
    g_telemetry.aeroDrag      = g_aeroDragMult * g_cfg.aeroDragScale;
    g_telemetry.aeroParts     = g_aeroPartCount;

    if (g_cfg.directVehicleWrite) {
        // Speed-sensitive steering lock + smooth rate limit so rapid G27 snaps at speed
        // don't throw the suspension violently from side to side like hydraulics 4+6.
        float speedLock = 1.0f / (1.0f + powf(std::max(0.0f, speedKmh) / 95.0f, 1.35f));
        speedLock = std::clamp(speedLock, 0.30f, 1.0f);
        float targetSteerRad = -g_telemetry.steer * g_cfg.maxSteerAngleRad * speedLock;
        static float s_steerRadSm = 0.0f;
        float steerRate = (speedKmh > 30.0f) ? 9.5f : 14.0f;
        s_steerRadSm += (targetSteerRad - s_steerRadSm) * std::clamp(dt * steerRate, 0.0f, 1.0f);
        float steerRad = s_steerRadSm;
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
// Direct3D 9 Split HUD (Analog Needle Dials Bottom-Right + Minimap Panel Left)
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
    if (!bmp || !bits) { if (bmp) DeleteObject(bmp); DeleteDC(hdc); return; }

    HGDIOBJ oldBmp = SelectObject(hdc, bmp);
    memset(bits, 0, FONT_ATLAS_SZ * FONT_ATLAS_SZ * 4);
    HFONT font = CreateFontA(26, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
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
                    uint8_t lum = static_cast<uint8_t>(src[y * FONT_ATLAS_SZ + x] & 0xFF);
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

// Optional uncompressed 24/32-bit BMP loader (e.g. LogiWheelSA\gforce.bmp exported from GTA SA)
static IDirect3DTexture9* TryLoadBmpTexture(IDirect3DDevice9* dev, const std::string& path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return nullptr;
    uint8_t hdr[54] = {};
    if (fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') { fclose(f); return nullptr; }
    uint32_t dataOff = *reinterpret_cast<uint32_t*>(hdr + 10);
    int32_t  w       = *reinterpret_cast<int32_t*>(hdr + 18);
    int32_t  h       = *reinterpret_cast<int32_t*>(hdr + 22);
    uint16_t bpp     = *reinterpret_cast<uint16_t*>(hdr + 28);
    if (w <= 0 || w > 512 || abs(h) <= 0 || abs(h) > 512 || (bpp != 24 && bpp != 32)) { fclose(f); return nullptr; }

    int absH = abs(h);
    bool topDown = (h < 0);
    int bytesPerPx = bpp / 8;
    int rowStride = (w * bytesPerPx + 3) & ~3;
    fseek(f, dataOff, SEEK_SET);

    IDirect3DTexture9* tex = nullptr;
    if (FAILED(dev->CreateTexture(w, absH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex) {
        fclose(f); return nullptr;
    }
    D3DLOCKED_RECT lr = {};
    if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
        std::string rowBuf(rowStride, 0);
        for (int y = 0; y < absH; ++y) {
            if (fread(rowBuf.data(), 1, rowStride, f) != static_cast<size_t>(rowStride)) break;
            int dstY = topDown ? y : (absH - 1 - y);
            auto* dst = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + dstY * lr.Pitch);
            for (int x = 0; x < w; ++x) {
                uint8_t b = static_cast<uint8_t>(rowBuf[x * bytesPerPx + 0]);
                uint8_t g = static_cast<uint8_t>(rowBuf[x * bytesPerPx + 1]);
                uint8_t r = static_cast<uint8_t>(rowBuf[x * bytesPerPx + 2]);
                uint8_t a = (bytesPerPx == 4) ? static_cast<uint8_t>(rowBuf[x * bytesPerPx + 3]) : 255;
                dst[x] = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
            }
        }
        tex->UnlockRect(0);
    } else {
        tex->Release();
        tex = nullptr;
    }
    fclose(f);
    if (tex) LogMsg("Loaded custom decal texture: %s (%dx%d)", path.c_str(), w, absH);
    return tex;
}

static void BuildPoolBallTexture(IDirect3DDevice9* dev) {
    if (g_poolBallTex) return;
    // Try user-supplied exported GTA SA pool-ball BMP first
    g_poolBallTex = TryLoadBmpTexture(dev, g_baseDir + "LogiWheelSA\\gforce.bmp");
    if (g_poolBallTex) return;

    // Procedural glossy 3D pool-ball fallback
    constexpr int SZ = 128;
    IDirect3DTexture9* tex = nullptr;
    if (FAILED(dev->CreateTexture(SZ, SZ, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex) return;

    D3DLOCKED_RECT lr = {};
    if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
        const float half = (SZ - 1) * 0.5f;
        for (int y = 0; y < SZ; ++y) {
            auto* dst = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
            for (int x = 0; x < SZ; ++x) {
                float nx = (x - half) / half;
                float ny = (y - half) / half;
                float r2 = nx * nx + ny * ny;
                if (r2 > 1.0f) { dst[x] = 0x00000000; continue; }
                float nz = sqrtf(std::max(0.0f, 1.0f - r2));
                float lx = -0.35f, ly = -0.45f, lz = 0.82f;
                float diff = std::max(0.0f, nx * lx + ny * ly + nz * lz);
                float hx = lx, hy = ly, hz = lz + 1.0f;
                float hLen = sqrtf(hx * hx + hy * hy + hz * hz);
                hx /= hLen; hy /= hLen; hz /= hLen;
                float spec = powf(std::max(0.0f, nx * hx + ny * hy + nz * hz), 28.0f);

                float rDist = sqrtf(r2);
                bool ring = (fabsf(rDist - 0.35f) < 0.018f) || (fabsf(rDist - 0.70f) < 0.018f);
                bool cross = (fabsf(nx) < 0.014f || fabsf(ny) < 0.014f) && rDist < 0.90f;

                float baseR = 26.0f + diff * 68.0f + spec * 210.0f;
                float baseG = 30.0f + diff * 74.0f + spec * 215.0f;
                float baseB = 38.0f + diff * 86.0f + spec * 225.0f;
                if (rDist > 0.92f) { baseR += 35.0f; baseG += 45.0f; baseB += 60.0f; }
                if (ring || cross) { baseR += 48.0f; baseG += 70.0f; baseB += 90.0f; }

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

static void DrawRect(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD col) {
    HudVertex v[4] = {
        { x,     y,     0.0f, 1.0f, col },
        { x + w, y,     0.0f, 1.0f, col },
        { x,     y + h, 0.0f, 1.0f, col },
        { x + w, y + h, 0.0f, 1.0f, col },
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudVertex));
}

static void DrawThickLine(IDirect3DDevice9* dev, float x0, float y0, float x1, float y1, float halfW, DWORD col) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * halfW;
    float ny =  dx / len * halfW;
    HudVertex v[4] = {
        { x0 + nx, y0 + ny, 0.0f, 1.0f, col },
        { x0 - nx, y0 - ny, 0.0f, 1.0f, col },
        { x1 + nx, y1 + ny, 0.0f, 1.0f, col },
        { x1 - nx, y1 - ny, 0.0f, 1.0f, col },
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudVertex));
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
    const float kDeg2Rad = 3.14159265f / 180.0f;
    const float startDeg = 135.0f;
    const float sweepDeg = 270.0f;

    // ------------------------------------------------------------------------
    // BOTTOM-RIGHT: Twin Analog Needle Dials (Big RPM + Smaller Speedometer)
    // ------------------------------------------------------------------------
    const float rSpd = std::clamp(g_cfg.hudSpeedoRadius, 36.0f, 110.0f) * s;
    const float rRpm = std::clamp(g_cfg.hudRpmRadius,    56.0f, 140.0f) * s;

    const float scx = static_cast<float>(vp.Width) - rSpd - g_cfg.hudOffsetRight;
    const float scy = static_cast<float>(vp.Height) - rSpd - g_cfg.hudOffsetBottom - 8.0f * s;
    const float rcx = scx - rSpd - rRpm - 14.0f * s;
    const float rcy = static_cast<float>(vp.Height) - rRpm - g_cfg.hudOffsetBottom - 8.0f * s;

    // --- 1. BIG ANALOG RPM TACHOMETER ---
    DrawFilledCircle(dev, rcx, rcy, rRpm + 5.0f * s, 48, 0xD80D1017);
    DrawArcRing(dev, rcx, rcy, rRpm - 4.0f * s, rRpm, startDeg, startDeg + sweepDeg, 48, 0xAA3A4456);
    // Redline arc (6.5k - 8k)
    DrawArcRing(dev, rcx, rcy, rRpm - 9.0f * s, rRpm - 1.0f * s,
                startDeg + sweepDeg * 0.80f, startDeg + sweepDeg, 16, 0xDDFF2B2B);

    // Tick marks (0..8 major + half ticks)
    for (int i = 0; i <= 16; ++i) {
        float t = static_cast<float>(i) / 16.0f;
        float ang = (startDeg + sweepDeg * t) * kDeg2Rad;
        bool major = (i % 2 == 0);
        bool red = (i >= 13);
        float r0 = rRpm - (major ? 14.0f : 9.0f) * s;
        float r1 = rRpm - 3.0f * s;
        DWORD tc = red ? 0xFFFF3838 : (major ? 0xFFFFFFFF : 0xFF9AA4B2);
        DrawThickLine(dev, rcx + cosf(ang) * r0, rcy + sinf(ang) * r0,
                      rcx + cosf(ang) * r1, rcy + sinf(ang) * r1, (major ? 1.6f : 0.9f) * s, tc);
        if (major) {
            char lbl[2] = { static_cast<char>('0' + (i / 2)), 0 };
            float rl = rRpm - 26.0f * s;
            DrawSmoothText(dev, rcx + cosf(ang) * rl - 5.0f * s, rcy + sinf(ang) * rl - 8.0f * s,
                           0.48f * s, tc, lbl);
        }
    }

    // RPM digital gear + drivetrain inside dial
    char gearStr[2] = { 'N', 0 };
    if (g_telemetry.gear == -1) gearStr[0] = 'R';
    else if (g_telemetry.gear >= 1 && g_telemetry.gear <= 6) gearStr[0] = static_cast<char>('0' + g_telemetry.gear);
    DWORD gearCol = (g_telemetry.gear == -1) ? 0xFFFF4D4D : (g_telemetry.hitLimiter ? 0xFFFFCC33 : 0xFFFFFFFF);
    DrawSmoothText(dev, rcx - 9.0f * s, rcy + 14.0f * s, 1.10f * s, gearCol, gearStr);
    const char* dtLbl = (g_telemetry.driveType == '4') ? "AWD" :
                        (g_telemetry.driveType == 'F') ? "FWD" : "RWD";
    DrawSmoothText(dev, rcx - 14.0f * s, rcy + 46.0f * s, 0.44f * s, 0xFF33B8FF, dtLbl);

    // RPM needle/hand
    float rpmNorm = std::clamp(g_telemetry.rpmNorm, 0.0f, 1.0f);
    float rpmAng = (startDeg + sweepDeg * rpmNorm) * kDeg2Rad;
    DWORD needleCol = (rpmNorm >= 0.80f || g_telemetry.hitLimiter) ? 0xFFFF3030 : 0xFFFF6622;
    DrawThickLine(dev, rcx - cosf(rpmAng) * 12.0f * s, rcy - sinf(rpmAng) * 12.0f * s,
                  rcx + cosf(rpmAng) * (rRpm - 14.0f * s), rcy + sinf(rpmAng) * (rRpm - 14.0f * s),
                  2.2f * s, needleCol);
    DrawFilledCircle(dev, rcx, rcy, 7.0f * s, 16, 0xFF222936);
    DrawFilledCircle(dev, rcx, rcy, 3.8f * s, 12, needleCol);

    // Status badge above RPM dial
    if (!g_telemetry.engineOn) {
        DWORD badgeCol = g_telemetry.engineStalled ? 0xEEFF3030 : 0xEEFFAA22;
        const char* badgeTxt = g_telemetry.engineStalled ? "STALL" : "ENG OFF";
        DrawRect(dev, rcx - 42.0f * s, rcy - rRpm - 26.0f * s, 84.0f * s, 18.0f * s, badgeCol);
        DrawSmoothText(dev, rcx - (g_telemetry.engineStalled ? 22.0f : 30.0f) * s,
                       rcy - rRpm - 25.0f * s, 0.52f * s, 0xFF111111, badgeTxt);
    } else if (g_telemetry.ffbTestActive) {
        DrawRect(dev, rcx - 42.0f * s, rcy - rRpm - 26.0f * s, 84.0f * s, 18.0f * s, 0xEEFF9800);
        DrawSmoothText(dev, rcx - 34.0f * s, rcy - rRpm - 25.0f * s, 0.52f * s, 0xFF111111, "FFB TEST");
    }

    // --- 2. SMALLER ANALOG SPEEDOMETER (KM/H) ---
    DrawFilledCircle(dev, scx, scy, rSpd + 4.0f * s, 40, 0xD80D1017);
    DrawArcRing(dev, scx, scy, rSpd - 3.5f * s, rSpd, startDeg, startDeg + sweepDeg, 40, 0xAA3A4456);
    for (int i = 0; i <= 12; ++i) {
        float t = static_cast<float>(i) / 12.0f;
        float ang = (startDeg + sweepDeg * t) * kDeg2Rad;
        bool major = (i % 2 == 0);
        float r0 = rSpd - (major ? 10.0f : 6.5f) * s;
        float r1 = rSpd - 2.5f * s;
        DrawThickLine(dev, scx + cosf(ang) * r0, scy + sinf(ang) * r0,
                      scx + cosf(ang) * r1, scy + sinf(ang) * r1, (major ? 1.4f : 0.8f) * s,
                      major ? 0xFFFFFFFF : 0xFF8C96A4);
    }
    char spdBuf[16];
    sprintf_s(spdBuf, "%3.0f", g_telemetry.speedKmh);
    DrawSmoothText(dev, scx - 16.0f * s, scy + 12.0f * s, 0.72f * s, 0xFFFFFFFF, spdBuf);
    DrawSmoothText(dev, scx - 14.0f * s, scy + 32.0f * s, 0.36f * s, 0xFF9AA4B2, "KM/H");

    float spdNorm = std::clamp(g_telemetry.speedKmh / std::max(60.0f, g_cfg.hudSpeedoMaxKmh), 0.0f, 1.0f);
    float spdAng = (startDeg + sweepDeg * spdNorm) * kDeg2Rad;
    DrawThickLine(dev, scx - cosf(spdAng) * 8.0f * s, scy - sinf(spdAng) * 8.0f * s,
                  scx + cosf(spdAng) * (rSpd - 10.0f * s), scy + sinf(spdAng) * (rSpd - 10.0f * s),
                  1.8f * s, 0xFF33B8FF);
    DrawFilledCircle(dev, scx, scy, 5.0f * s, 12, 0xFF222936);
    DrawFilledCircle(dev, scx, scy, 2.8f * s, 10, 0xFF33B8FF);
    if (g_cfg.aeroEnabled && g_telemetry.aeroDownforce > 0.05f) {
        char dfBuf[24];
        sprintf_s(dfBuf, "DF %.2f", g_telemetry.aeroDownforce);
        DrawSmoothText(dev, scx - 20.0f * s, scy + rSpd - 16.0f * s, 0.30f * s, 0xFF7CD4FF, dfBuf);
    }

    // --- 3. Round Boost Gauge + G-Force Pool-Ball (left of RPM dial) ---
    if (g_cfg.turboEnabled) {
        const float bR  = 31.0f * s;
        const float bIn = 24.5f * s;
        const float bcx = rcx - rRpm - bR - 14.0f * s;
        const float bcy = rcy + 30.0f * s;
        DrawFilledCircle(dev, bcx, bcy, bR + 3.0f * s, 32, 0xCC0D1017);
        DrawArcRing(dev, bcx, bcy, bIn, bR, 135.0f, 405.0f, 32, 0xAA232936);
        float bn = std::clamp(g_telemetry.boostNorm, 0.0f, 1.0f);
        DWORD bCol = (bn >= 0.78f) ? 0xFFFF3030 : (bn >= 0.45f ? 0xFFFFAA22 : 0xFF33B8FF);
        if (g_telemetry.engineOn && bn > 0.01f) {
            DrawArcRing(dev, bcx, bcy, bIn, bR, 135.0f, 135.0f + 270.0f * bn, 32, bCol);
        }
        char bBuf[16];
        sprintf_s(bBuf, "%+.1f", g_telemetry.boostBar);
        DrawSmoothText(dev, bcx - 15.0f * s, bcy - 9.0f * s, 0.50f * s, 0xFFFFFFFF, bBuf);
        DrawSmoothText(dev, bcx - 12.0f * s, bcy + 8.0f * s, 0.36f * s, 0xFF9AA4B2, "BAR");
    }
    {
        const float gR  = 31.0f * s;
        const float gcx = rcx - rRpm - gR - 14.0f * s;
        const float gcy = rcy - 54.0f * s;
        if (g_poolBallTex) {
            DrawTexturedQuad(dev, g_poolBallTex, gcx - gR, gcy - gR, gR * 2.0f, gR * 2.0f, 0xFFFFFFFF);
        } else {
            DrawFilledCircle(dev, gcx, gcy, gR, 32, 0xCC0D1017);
        }
        float maxG = 1.4f;
        float gxNorm = std::clamp(-g_telemetry.gLat / maxG, -1.0f, 1.0f);
        float gyNorm = std::clamp( g_telemetry.gLon / maxG, -1.0f, 1.0f);
        float gLen = sqrtf(gxNorm * gxNorm + gyNorm * gyNorm);
        if (gLen > 0.90f) { gxNorm = gxNorm / gLen * 0.90f; gyNorm = gyNorm / gLen * 0.90f; }
        float dotX = gcx + gxNorm * (gR - 6.0f * s);
        float dotY = gcy + gyNorm * (gR - 6.0f * s);
        DrawFilledCircle(dev, dotX, dotY, 5.5f * s, 16, 0xEEFF3B30);
        DrawFilledCircle(dev, dotX - 1.2f * s, dotY - 1.2f * s, 2.0f * s, 12, 0xFFFFFFFF);
        DrawSmoothText(dev, gcx - 5.0f * s, gcy + gR + 1.0f * s, 0.36f * s, 0xFF9AA4B2, "G");
    }

    // ------------------------------------------------------------------------
    // BOTTOM-LEFT (next to minimap): Original H-Shifter Gate + 3 Pedal Bars
    // ------------------------------------------------------------------------
    const float lx = static_cast<float>(g_cfg.hudLeftOffsetX) * s;
    const float ly = static_cast<float>(vp.Height) - static_cast<float>(g_cfg.hudLeftOffsetBottom) * s - 92.0f * s;

    // 3 straight vertical pedal bars (C / B / T)
    DrawRect(dev, lx, ly, 58.0f * s, 92.0f * s, 0xCC0D1017);
    DrawRect(dev, lx, ly, 58.0f * s, 2.0f * s, 0xFF33B8FF);
    const float barBaseY = ly + 74.0f * s;
    const float barH     = 62.0f * s;
    const float barW     = 11.0f * s;
    auto drawBar = [&](float bx, float val, DWORD col, const char* lbl) {
        DrawRect(dev, bx, barBaseY - barH, barW, barH, 0xAA232936);
        float fh = std::clamp(val, 0.0f, 1.0f) * barH;
        DrawRect(dev, bx, barBaseY - fh, barW, fh, col);
        DrawSmoothText(dev, bx + 1.0f * s, barBaseY + 2.0f * s, 0.44f * s, 0xFF9AA4B2, lbl);
    };
    drawBar(lx +  8.0f * s, g_telemetry.clutch,   0xFF3DA5FF, "C");
    drawBar(lx + 24.0f * s, g_telemetry.brake,    0xFFFF4545, "B");
    drawBar(lx + 40.0f * s, g_telemetry.throttle, 0xFF3BE374, "T");
    // Slim brake rotor temperature bar right above the pedal panel
    if (g_cfg.brakeHeatEnabled && g_telemetry.brakeHeatNorm > 0.05f) {
        float ht = std::clamp(g_telemetry.brakeHeatNorm, 0.0f, 1.0f);
        DWORD hCol = g_telemetry.brakesMelting ? (((GetTickCount() / 160) & 1) ? 0xFFFF1A1A : 0xFFFF8800)
                   : (ht > 0.55f ? 0xFFFF7A18 : (ht > 0.30f ? 0xFFFFC833 : 0xFF55B8FF));
        DrawRect(dev, lx, ly - 8.0f * s, 58.0f * s, 5.0f * s, 0xCC0D1017);
        DrawRect(dev, lx, ly - 8.0f * s, 58.0f * s * ht, 5.0f * s, hCol);
        if (g_telemetry.brakesMelting) {
            DrawSmoothText(dev, lx + 2.0f * s, ly - 22.0f * s, 0.34f * s, 0xFFFF2B2B, "MELT!");
        }
    }

    // Circular arcade MT H-shifter gate (blank unavailable 4th/5th/6th legs dynamically!)
    const int mg = std::clamp(g_telemetry.maxGears, 1, 6);
    const float gRad = 46.0f * s;
    const float gcx  = lx + 64.0f * s + gRad + 4.0f * s;
    const float gcy  = ly + 46.0f * s;
    DrawFilledCircle(dev, gcx, gcy, gRad, 40, 0x992A2D34);
    DrawArcRing(dev, gcx, gcy, gRad - 2.2f * s, gRad, 0.0f, 360.0f, 40, 0xAA8E949E);

    const float colX[3] = { gcx - 18.0f * s, gcx, gcx + 18.0f * s };
    const float topY    = gcy - 18.0f * s;
    const float botY    = gcy + 18.0f * s;
    const float railW   = 2.6f * s;
    const DWORD railCol = 0xFFFFFFFF;

    // Crossbar connecting active columns
    float barLeft  = colX[0];
    float barRight = (mg >= 5) ? colX[2] : (mg >= 3 ? colX[1] : colX[0]);
    DrawThickLine(dev, barLeft, gcy, barRight, gcy, railW, railCol);

    // Draw vertical rail legs ONLY for gears that actually exist on this car!
    if (mg >= 1) DrawThickLine(dev, colX[0], topY, colX[0], gcy,  railW, railCol);
    if (mg >= 2) DrawThickLine(dev, colX[0], gcy,  colX[0], botY, railW, railCol);
    if (mg >= 3) DrawThickLine(dev, colX[1], topY, colX[1], gcy,  railW, railCol);
    if (mg >= 4) DrawThickLine(dev, colX[1], gcy,  colX[1], botY, railW, railCol);
    if (mg >= 5) DrawThickLine(dev, colX[2], topY, colX[2], gcy,  railW, railCol);
    if (mg >= 6) DrawThickLine(dev, colX[2], gcy,  colX[2], botY, railW, railCol);

    // Center MT badge
    DrawFilledCircle(dev, gcx, gcy, 9.0f * s, 20, 0xBB3A3E47);
    DrawSmoothText(dev, gcx - 7.5f * s, gcy - 6.0f * s, 0.34f * s, 0xFFE0E3E8, "MT");

    // Gear number labels (blank completely if car doesn't have that gear!)
    auto drawGearLbl = [&](float sx, float sy, int gNum, const char* txt) {
        bool active = (g_telemetry.gear == gNum);
        DWORD col = active ? 0xFFFFFFFF : 0xFFD0D4DC;
        DrawSmoothText(dev, sx - 5.0f * s, sy - 8.0f * s, 0.46f * s, col, txt);
    };
    if (mg >= 1) drawGearLbl(colX[0], topY - 12.0f * s, 1, "1");
    if (mg >= 2) drawGearLbl(colX[0], botY + 11.0f * s, 2, "2");
    if (mg >= 3) drawGearLbl(colX[1], topY - 12.0f * s, 3, "3");
    if (mg >= 4) drawGearLbl(colX[1], botY + 11.0f * s, 4, "4");
    if (mg >= 5) drawGearLbl(colX[2], topY - 12.0f * s, 5, "5");
    if (mg >= 6) drawGearLbl(colX[2], botY + 11.0f * s, 6, "6");

    // Glowing white/pink shift knob dot showing active gear position
    float knobX = gcx, knobY = gcy;
    if      (g_telemetry.gear == 1)  { knobX = colX[0]; knobY = topY; }
    else if (g_telemetry.gear == 2)  { knobX = colX[0]; knobY = botY; }
    else if (g_telemetry.gear == 3)  { knobX = colX[1]; knobY = topY; }
    else if (g_telemetry.gear == 4)  { knobX = colX[1]; knobY = botY; }
    else if (g_telemetry.gear == 5)  { knobX = colX[2]; knobY = topY; }
    else if (g_telemetry.gear == 6)  { knobX = colX[2]; knobY = botY; }
    else if (g_telemetry.gear == -1) { knobX = colX[2]; knobY = botY; }
    if (g_telemetry.gear != 0) {
        DWORD glowCol = (g_telemetry.gear == -1) ? 0x99FF3838 : 0x88B8BEC8;
        DrawFilledCircle(dev, knobX, knobY, 10.5f * s, 20, glowCol);
        DrawFilledCircle(dev, knobX, knobY, 7.2f * s,  18, 0xFFE6E9EE);
        if (g_telemetry.gear == -1) {
            DrawSmoothText(dev, knobX - 4.5f * s, knobY - 6.0f * s, 0.36f * s, 0xFFFF2B2B, "R");
        }
    }

    // Compact 4-wheel brake heat diagram (FL, FR, RL, RR) right of the H-shifter gate
    if (g_cfg.brakeHeatEnabled) {
        const float wx = gcx + gRad + 14.0f * s;
        const float wy = ly + 10.0f * s;
        const float panelW = 54.0f * s;
        const float panelH = 74.0f * s;
        DrawRect(dev, wx, wy, panelW, panelH, 0x9912151C);
        // Subtle axle lines
        DrawThickLine(dev, wx + 13.0f * s, wy + 20.0f * s, wx + 41.0f * s, wy + 20.0f * s, 1.8f * s, 0x668E949E);
        DrawThickLine(dev, wx + 13.0f * s, wy + 54.0f * s, wx + 41.0f * s, wy + 54.0f * s, 1.8f * s, 0x668E949E);
        DrawThickLine(dev, wx + 27.0f * s, wy + 20.0f * s, wx + 27.0f * s, wy + 54.0f * s, 1.5f * s, 0x448E949E);

        auto heatColor = [&](float ht) -> DWORD {
            if (ht >= 0.85f) return ((GetTickCount() / 160) & 1) ? 0xFFFF1A1A : 0xFFFF8800;
            if (ht >= 0.55f) return 0xFFFF6618;
            if (ht >= 0.30f) return 0xFFFFC833;
            return 0xFF6B778C;
        };

        const float steerVis = std::clamp(g_telemetry.steer, -1.0f, 1.0f) * 0.42f;
        auto drawWheel = [&](float cx, float cy, float ang, float ht) {
            float hw = 5.5f * s, hh = 11.5f * s;
            float ca = cosf(ang), sa = sinf(ang);
            float dx = -sa * hh, dy = ca * hh;
            DrawThickLine(dev, cx - dx, cy - dy, cx + dx, cy + dy, hw * 2.0f, heatColor(ht));
        };
        drawWheel(wx + 13.0f * s, wy + 20.0f * s, steerVis, g_telemetry.wheelTempNorm[0]); // FL
        drawWheel(wx + 41.0f * s, wy + 20.0f * s, steerVis, g_telemetry.wheelTempNorm[1]); // FR
        drawWheel(wx + 13.0f * s, wy + 54.0f * s, 0.0f,     g_telemetry.wheelTempNorm[2]); // RL
        drawWheel(wx + 41.0f * s, wy + 54.0f * s, 0.0f,     g_telemetry.wheelTempNorm[3]); // RR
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

    if (g_cfg.cameraLockToggleVK > 0) {
        bool camKeyDown = (GetAsyncKeyState(g_cfg.cameraLockToggleVK) & 0x8000) != 0;
        if (camKeyDown && !g_prevCamLockKey) {
            g_camLockActive = !g_camLockActive;
            LogMsg("Camera lock toggled -> %s", g_camLockActive ? "ON" : "OFF");
        }
        g_prevCamLockKey = camKeyDown;
    }
    g_telemetry.camLockActive = g_camLockActive;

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
        LogMsg("X=%6ld Y=%6ld RZ=%6ld S1=%6ld | btns: %s| steer=%.2f thr=%.2f gas=%.2f brk=%.2f clu=%.2f gear=%d rpm=%.0f eng=%d spd=%.1f/%.0f",
               g_state.lX, g_state.lY, g_state.lRz, g_state.rglSlider[1],
               pressed.c_str(),
               g_telemetry.steer, g_telemetry.throttle, g_telemetry.appliedGas,
               g_telemetry.brake, g_telemetry.clutch, g_telemetry.gear,
               g_telemetry.rpmValue, g_telemetry.engineOn ? 1 : 0,
               g_telemetry.speedKmh, g_telemetry.gearMaxKmh);
    }
}

// ============================================================================
// MinHook Detours (CPad + CCamera::Process post-lock)
// ============================================================================
using UpdatePads_t    = void    (__cdecl*)();
using PadAxisFn_t     = int16_t (__thiscall*)(void* thisPtr);
using PadBoolFn_t     = bool    (__thiscall*)(void* thisPtr);
using CameraProcess_t = void    (__thiscall*)(void* thisPtr);

static UpdatePads_t    orig_UpdatePads          = nullptr;
static PadAxisFn_t     orig_GetSteeringLR       = nullptr;
static PadAxisFn_t     orig_GetAccelerate       = nullptr;
static PadAxisFn_t     orig_GetBrake            = nullptr;
static PadAxisFn_t     orig_GetHandBrake        = nullptr;
static PadAxisFn_t     orig_GetHorn             = nullptr;
static PadBoolFn_t     orig_HornJustDown        = nullptr;
static PadBoolFn_t     orig_GetExitVehicle      = nullptr;
static PadBoolFn_t     orig_ExitVehicleJustDown = nullptr;
static CameraProcess_t orig_CameraProcess       = nullptr;

static void __cdecl Hook_UpdatePads() {
    orig_UpdatePads();
    PollWheel();

    void* pad0 = GTASA::GetPad0();
    if (pad0 && g_telemetry.deviceReady) {
        auto* sticks = reinterpret_cast<int16_t*>(pad0);
        void* rawVeh = GTASA::FindPlayerVehicle();
        // On foot: clean WASD movement (blocks resting +32767 G27 pedals)
        if (g_cfg.blockNativeJoystickAxes && !rawVeh && !GTASA::IsPausedOrInMenu()) {
            int16_t lx = 0, ly = 0;
            if ((GetAsyncKeyState('A') & 0x8000) || (GetAsyncKeyState(VK_LEFT) & 0x8000))  lx -= 128;
            if ((GetAsyncKeyState('D') & 0x8000) || (GetAsyncKeyState(VK_RIGHT) & 0x8000)) lx += 128;
            if ((GetAsyncKeyState('W') & 0x8000) || (GetAsyncKeyState(VK_UP) & 0x8000))    ly -= 128;
            if ((GetAsyncKeyState('S') & 0x8000) || (GetAsyncKeyState(VK_DOWN) & 0x8000))  ly += 128;
            sticks[0] = lx;
            sticks[1] = ly;
        }
        // In car: zero ALL 4 analog stick axes (LX, LY, RX, RY) so gas/brake pedals
        // NEVER feed into the camera! Only Q/E drive-by keys bypass camera lock.
        if (g_camLockActive && g_telemetry.inVehicle && !GTASA::IsDriveByLookHeld()) {
            sticks[0] = 0;
            sticks[1] = 0;
            sticks[2] = 0;
            sticks[3] = 0;
        }
    }
}

static void __fastcall Hook_CameraProcess(void* thisPtr, void* /*edx*/) {
    if (g_camLockActive && g_telemetry.inVehicle && !GTASA::IsDriveByLookHeld()) {
        // Restore camera behind vehicle BEFORE and AFTER processing so neither mouse
        // nor resting pedals nor movement keys can swing the camera angle.
        GTASA::RestoreCameraBehindVehicle();
    }
    orig_CameraProcess(thisPtr);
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
        if (g_telemetry.appliedGas < 0.0f) brk = std::max(brk, -g_telemetry.appliedGas);
        if (g_cfg.gearboxEnabled) return static_cast<int16_t>(std::clamp(brk, 0.0f, 1.0f) * 255.0f);
        int16_t wheelVal = static_cast<int16_t>(std::clamp(brk, 0.0f, 1.0f) * 255.0f);
        if (wheelVal >= gameVal) return wheelVal;
    }
    return gameVal;
}

static int16_t __fastcall Hook_GetHandBrake(void* thisPtr, void* /*edx*/) {
    int16_t gameVal = orig_GetHandBrake(thisPtr);
    if (g_telemetry.inVehicle && thisPtr == GTASA::GetPad0()) {
        if (g_cfg.btnHandbrake >= 0 && IsButtonDown(g_cfg.btnHandbrake)) return 255;
        return ((GetAsyncKeyState(VK_SPACE) & 0x8000) != 0) ? 255 : 0;
    }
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
    addHook(GTASA::ADDR_CAM_PROCESS,       reinterpret_cast<LPVOID>(&Hook_CameraProcess),       reinterpret_cast<LPVOID*>(&orig_CameraProcess),      "CCamera::Process");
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

    g_baseDir = dir;
    g_iniPath = dir + "LogiWheelSA.ini";
    g_logPath = dir + "LogiWheelSA.log";

    LoadConfig();
    LogMsg("=== LogiWheelSA (Twin Analog Dials + Real RPM + Hard CamLock + SurfaceFFB) starting ===");
    LogMsg("INI: %s", g_iniPath.c_str());

    if (!g_cfg.enabled) { LogMsg("Disabled via INI."); return 0; }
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
        RestoreOriginalTraction();
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        if (g_fontTex)     { g_fontTex->Release();     g_fontTex     = nullptr; }
        if (g_poolBallTex) { g_poolBallTex->Release(); g_poolBallTex = nullptr; }
        ReleaseFFB();
        if (g_wheel) { g_wheel->Unacquire(); g_wheel->Release(); g_wheel = nullptr; }
        if (g_di)    { g_di->Release(); g_di = nullptr; }
        DeleteCriticalSection(&g_logCs);
    }
    return TRUE;
}
