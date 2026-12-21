#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

// ---- CONFIG (loaded from G27Gearbox.ini) ----
static char  g_DeviceName[64]  = "G27";
static char  g_ClutchAxis[16]  = "SLIDER0"; // X, Y, Z, RX, RY, RZ, SLIDER0, SLIDER1
static bool  g_InvertClutch    = true;
static float g_ClutchBitePoint = 0.60f;
static int   g_BtnGearMin      = 8;
static int   g_BtnGearMax      = 14;
static int   g_BtnReverse      = 15;
static bool  g_EnableLog       = true;

// ---- STATE ----
static LPDIRECTINPUT8       g_pDI    = nullptr;
static LPDIRECTINPUTDEVICE8 g_pWheel = nullptr;
static bool                 g_Running = true;
static HMODULE              g_hModule = nullptr;

static char  g_IniPath[MAX_PATH] = {0};
static char  g_LogPath[MAX_PATH] = {0};

static int   g_CurrentGear = 0;    // 0 = Neutral, 1..7 = Forward, -1 = Reverse
static float g_Clutch      = 0.0f; // 0.0 = released, 1.0 = fully pressed

static void WriteLog(const char* fmt, ...) {
    if (!g_EnableLog) return;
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
    DWORD attr = GetFileAttributesA(g_IniPath);
    if (attr != INVALID_FILE_ATTRIBUTES) return;

    FILE* f = fopen(g_IniPath, "w");
    if (!f) return;
    fprintf(f,
        "[General]\n"
        "DeviceName=G27\n"
        "Log=1\n\n"
        "[Clutch]\n"
        "; Axis options: X, Y, Z, RX, RY, RZ, SLIDER0, SLIDER1\n"
        "Axis=SLIDER0\n"
        "Invert=1\n"
        "; How far down (0.0 - 1.0) the clutch must be pressed to shift into gear\n"
        "BitePoint=0.60\n\n"
        "[Shifter]\n"
        "; 0-based DirectInput button numbers\n"
        "GearMin=8\n"
        "GearMax=14\n"
        "Reverse=15\n"
    );
    fclose(f);
}

static void LoadIni() {
    BuildPaths();
    CreateDefaultIniIfMissing();

    GetPrivateProfileStringA("General", "DeviceName", "G27", g_DeviceName, sizeof(g_DeviceName), g_IniPath);
    g_EnableLog = GetPrivateProfileIntA("General", "Log", 1, g_IniPath) != 0;

    GetPrivateProfileStringA("Clutch", "Axis", "SLIDER0", g_ClutchAxis, sizeof(g_ClutchAxis), g_IniPath);
    g_InvertClutch = GetPrivateProfileIntA("Clutch", "Invert", 1, g_IniPath) != 0;

    char biteBuf[32] = {0};
    GetPrivateProfileStringA("Clutch", "BitePoint", "0.60", biteBuf, sizeof(biteBuf), g_IniPath);
    g_ClutchBitePoint = static_cast<float>(atof(biteBuf));

    g_BtnGearMin = GetPrivateProfileIntA("Shifter", "GearMin", 8, g_IniPath);
    g_BtnGearMax = GetPrivateProfileIntA("Shifter", "GearMax", 14, g_IniPath);
    g_BtnReverse = GetPrivateProfileIntA("Shifter", "Reverse", 15, g_IniPath);

    WriteLog("Loaded INI: Device=%s ClutchAxis=%s Invert=%d Bite=%.2f Gears=%d..%d Rev=%d",
             g_DeviceName, g_ClutchAxis, g_InvertClutch ? 1 : 0, g_ClutchBitePoint,
             g_BtnGearMin, g_BtnGearMax, g_BtnReverse);
}

static LONG ReadClutchAxis(const DIJOYSTATE2& js) {
    if (_stricmp(g_ClutchAxis, "X") == 0)       return js.lX;
    if (_stricmp(g_ClutchAxis, "Y") == 0)       return js.lY;
    if (_stricmp(g_ClutchAxis, "Z") == 0)       return js.lZ;
    if (_stricmp(g_ClutchAxis, "RX") == 0)      return js.lRx;
    if (_stricmp(g_ClutchAxis, "RY") == 0)      return js.lRy;
    if (_stricmp(g_ClutchAxis, "RZ") == 0)      return js.lRz;
    if (_stricmp(g_ClutchAxis, "SLIDER1") == 0) return js.rglSlider[1];
    return js.rglSlider[0]; // default SLIDER0
}

static BOOL CALLBACK EnumDevicesCallback(const DIDEVICEINSTANCE* pdidInstance, VOID* pContext) {
    if (g_DeviceName[0] == '\0' || strstr((const char*)pdidInstance->tszProductName, g_DeviceName) != nullptr) {
        if (SUCCEEDED(g_pDI->CreateDevice(pdidInstance->guidInstance, &g_pWheel, nullptr))) {
            WriteLog("Connected device: %s", (const char*)pdidInstance->tszProductName);
            return DIENUM_STOP;
        }
    }
    return DIENUM_CONTINUE;
}

static bool InitDirectInput(HWND hWnd) {
    if (FAILED(DirectInput8Create(GetModuleHandle(nullptr), DIRECTINPUT_VERSION,
                                  IID_IDirectInput8, (void**)&g_pDI, nullptr))) {
        return false;
    }

    g_pDI->EnumDevices(DI8DEVCLASS_GAMECTRL, EnumDevicesCallback, nullptr, DIEDFL_ATTACHEDONLY);
    if (!g_pWheel) {
        WriteLog("ERROR: No matching device found for '%s'", g_DeviceName);
        return false;
    }

    if (FAILED(g_pWheel->SetDataFormat(&c_dfDIJoystick2))) return false;
    if (FAILED(g_pWheel->SetCooperativeLevel(hWnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE))) return false;

    DIPROPRANGE diprg{};
    diprg.diph.dwSize       = sizeof(DIPROPRANGE);
    diprg.diph.dwHeaderSize = sizeof(DIPHHEADER);
    diprg.diph.dwHow        = DIPH_DEVICE;
    diprg.diph.dwObj        = 0;
    diprg.lMin              = 0;
    diprg.lMax              = 65535;
    g_pWheel->SetProperty(DIPROP_RANGE, &diprg.diph);

    g_pWheel->Acquire();
    return true;
}

static void PollGearbox() {
    if (!g_pWheel) return;

    DIJOYSTATE2 js{};
    HRESULT hr = g_pWheel->Poll();
    if (FAILED(hr)) {
        hr = g_pWheel->Acquire();
        while (hr == DIERR_INPUTLOST) hr = g_pWheel->Acquire();
        return;
    }

    if (FAILED(g_pWheel->GetDeviceState(sizeof(DIJOYSTATE2), &js))) {
        return;
    }

    // 1. Read & normalize clutch (0.0 = released, 1.0 = pressed)
    float raw = static_cast<float>(ReadClutchAxis(js)) / 65535.0f;
    g_Clutch = g_InvertClutch ? (1.0f - raw) : raw;
    if (g_Clutch < 0.0f) g_Clutch = 0.0f;
    if (g_Clutch > 1.0f) g_Clutch = 1.0f;

    // 2. Read requested H-shifter gate
    int requestedGear = 0;
    if (g_BtnReverse >= 0 && g_BtnReverse < 128 && (js.rgbButtons[g_BtnReverse] & 0x80)) {
        requestedGear = -1;
    } else {
        for (int b = g_BtnGearMin; b <= g_BtnGearMax && b < 128; ++b) {
            if (b >= 0 && (js.rgbButtons[b] & 0x80)) {
                requestedGear = (b - g_BtnGearMin) + 1;
                break;
            }
        }
    }

    // 3. Shift logic
    if (requestedGear == 0) {
        g_CurrentGear = 0;
    } else if (requestedGear != g_CurrentGear) {
        if (g_Clutch >= g_ClutchBitePoint) {
            g_CurrentGear = requestedGear;
            WriteLog("Shifted to gear %d (clutch=%.2f)", g_CurrentGear, g_Clutch);
        }
    }
}

static void ApplyGearToGTASA() {
    if (g_CurrentGear == 0) return;

    using FindPlayerPed_t = uint8_t*(__cdecl*)();
    auto FindPlayerPed = reinterpret_cast<FindPlayerPed_t>(0x56E210);

    uint8_t* ped = FindPlayerPed();
    if (!ped) return;

    uint8_t* vehicle = *reinterpret_cast<uint8_t**>(ped + 0x58C);
    if (!vehicle) return;

    uint8_t saGear = (g_CurrentGear == -1) ? 0 : static_cast<uint8_t>(g_CurrentGear);
    *reinterpret_cast<uint8_t*>(vehicle + 0x4B4) = saGear;
}

static DWORD WINAPI MainThread(LPVOID) {
    LoadIni();

    HWND hWnd = nullptr;
    while (!hWnd && g_Running) {
        hWnd = FindWindowA(nullptr, "GTA: San Andreas");
        Sleep(200);
    }

    if (!InitDirectInput(hWnd)) {
        return 0;
    }

    while (g_Running) {
        PollGearbox();
        ApplyGearToGTASA();
        Sleep(10);
    }

    if (g_pWheel) {
        g_pWheel->Unacquire();
        g_pWheel->Release();
    }
    if (g_pDI) {
        g_pDI->Release();
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        g_Running = false;
    }
    return TRUE;
}
