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
    static constexpr uintptr_t HANDLING_BRAKE_BIAS    = 0x98;     // float fBrakeBias (0=rear .. 1=front)
    static constexpr uintptr_t HANDLING_SUSP_FORCE    = 0xAC;     // float fSuspensionForceLevel
    static constexpr uintptr_t HANDLING_SUSP_DAMP     = 0xB0;     // float fSuspensionDampingLevel
    static constexpr uintptr_t HANDLING_MONETARY_VAL  = 0xD8;     // uint32_t nMonetaryValue (handling.cfg)
    static constexpr uintptr_t HANDLING_TRANS_BASE    = 0x30;     // cTransmission inside tHandlingData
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

static const float kGearTorque[7] = { 0.0f, 1.00f, 0.72f, 0.48f, 0.30f, 0.20f, 0.14f };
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
static float g_aeroFrontDF     = 0.0f;
static float g_aeroRearDF      = 0.0f;
static float g_aeroDragMult    = 1.0f;
static float g_aeroCoolBonus   = 1.0f;
static int   g_aeroPartCount   = 0;
static DWORD g_lastAeroScanMs  = 0;
static uint32_t g_lastAeroSig  = 0;

static void RefreshVehicleHandling(void* veh) {
    if (!veh) {
        g_lastVehPtr = nullptr;
        g_carMaxGears = 6;
        g_carDriveType = 'R';
        g_carMassKg = 1500.0f;
        g_engineOn = !g_cfg.requireIgnition;
        g_engineStalled = false;
        return;
    }
    if (veh == g_lastVehPtr) return;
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

    // Mass-scaled momentum drop on sharp bumps (prevents feeling like hitting paper)
    static float s_prevSpdDropCheck = 0.0f;
    static bool  s_hasPrevSpdCheck  = false;
    if (s_hasPrevSpdCheck && g_cfg.pedImpactDrag > 0.01f && speedKmh > 12.0f) {
        float dSpd = s_prevSpdDropCheck - speedKmh;
        if (dSpd > 2.2f && dSpd < 18.0f) {
            float massFactor = std::clamp(1500.0f / g_carMassKg, 0.35f, 1.8f);
            float damp = std::clamp(1.0f - 0.035f * massFactor * g_cfg.pedImpactDrag, 0.85f, 0.995f);
            velPtr[0] *= damp;
            velPtr[1] *= damp;
            vx = velPtr[0]; vy = velPtr[1];
            speedKmh = sqrtf(vx * vx + vy * vy + vz * vz) * 180.0f;
        }
    }
    s_prevSpdDropCheck = speedKmh;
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
    if (!g_engineOn || clutchPressed || limiterCut) {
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
                    float drag = 1.0f - (0.85f - targetAccelScale) * 0.0085f * (dt * 60.0f);
                    drag = std::clamp(drag, 0.97f, 1.0f);
                    velPtr[0] *= drag;
                    velPtr[1] *= drag;
                    vx = velPtr[0]; vy = velPtr[1];
                }
            }
        }
    }

    // High-RPM / redzone rear slide (e.g. downshifting 4 -> 3 into red zone).
    // No scripted clutch-kick timer; slides naturally whenever engaged RPM is too high.
    if (g_engineOn && g_currentGear >= 1 && g_currentGear <= 6 && !clutchPressed && gearMax > 1.0f && speedKmh > 18.0f) {
        float rawWheelRatio = speedKmh / gearMax; // > 1.0 when downshifted past gear limit
        float effRpm = std::max(s_rpmNorm, std::clamp(rawWheelRatio, 0.0f, 1.25f));
        float yawBias = (g_carDriveType == 'R') ? 1.00f : (g_carDriveType == '4' ? 0.45f : 0.0f);

        if (yawBias > 0.0f && effRpm > 0.80f) {
            float slideIntensity = std::clamp((effRpm - 0.80f) / 0.25f, 0.0f, 1.25f);
            float spdScale = std::clamp((speedKmh - 18.0f) / 42.0f, 0.30f, 1.0f);
            float steerDir = -g_telemetry.steer; // GTA SA turnZ: + = left, - = right

            // Follow steering input; if nearly straight on an over-rev downshift, break loose gently
            float dirFactor = steerDir;
            if (fabsf(steerDir) <= 0.10f && rawWheelRatio > 0.98f) {
                float* turnZCur = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 8);
                dirFactor = (*turnZCur >= 0.0f) ? 0.22f : -0.22f;
            }

            if (fabsf(dirFactor) > 0.05f) {
                float* turnZ = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 8);
                float yawAdd = dirFactor * yawBias * 0.012f * slideIntensity * spdScale * (dt * 60.0f);
                *turnZ = std::clamp(*turnZ + yawAdd, -0.35f, 0.35f);
            }

            // Downshift engine-lock drag when wheel speed exceeds current gear cap
            if (rawWheelRatio > 1.00f) {
                float overDrag = std::clamp(1.0f - 0.008f * (rawWheelRatio - 1.00f) * (dt * 60.0f), 0.96f, 1.0f);
                velPtr[0] *= overDrag;
                velPtr[1] *= overDrag;
                vx = velPtr[0]; vy = velPtr[1];
                if (g_cfg.ffbEnabled) TriggerRumble(4200, 90);
            }
        }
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

    // Weight transfer & suspension pitch/roll response (scaled by handling suspension stiffness/damping)
    if (speedKmh > 6.0f && fabsf(vz) < 0.12f) {
        float suspFlex = std::clamp(1.3f / std::max(0.5f, g_carSuspForce), 0.35f, 1.6f);
        float dampFactor = std::clamp(g_carSuspDamp * 2.5f, 0.15f, 0.90f);
        float* turnX = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 0); // pitch
        float* turnY = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 4); // roll
        float pitchPush = std::clamp(-s_gLonSm * 0.0022f * suspFlex, -0.006f, 0.006f);
        float rollPush  = std::clamp( s_gLatSm * 0.0028f * suspFlex, -0.008f, 0.008f);
        *turnX = std::clamp(*turnX + pitchPush * (dt * 60.0f), -0.30f, 0.30f);
        *turnY = std::clamp(*turnY + rollPush  * (dt * 60.0f), -0.30f, 0.30f);
        // Gentle spring-damper settle so body never oscillates wildly
        float settle = std::clamp(1.0f - 0.015f * dampFactor * (dt * 60.0f), 0.95f, 1.0f);
        *turnX *= settle;
        *turnY *= settle;
    }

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
    if (g_cfg.gearboxEnabled && g_currentGear != -1 && speedKmh < 3.0f) {
        brkOut = 0.0f;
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
        float dragForce = 0.0028f * v2 * g_aeroDragMult * g_cfg.aeroDragScale * (dt * 60.0f);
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
            // Rear wing plants the tail in fast corners (damps excessive yaw spin)
            float rearPlant = g_aeroRearDF * g_cfg.aeroDownforceScale;
            if (rearPlant > 0.01f && speedKmh > 65.0f) {
                float* turnZ = reinterpret_cast<float*>(v + GTASA::VEH_TURN_SPEED + 8);
                float stab = std::clamp(1.0f - 0.018f * v2 * rearPlant * (dt * 60.0f), 0.92f, 1.0f);
                *turnZ *= stab;
            }
        }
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

 
