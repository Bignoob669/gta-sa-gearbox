#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cstdint>
#include <cstdio>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

// ---- CONFIG ----
// Set to your G27 clutch axis from LogiWheelSA.log (DIJOYSTATE2 field)
// Common on G27: lY, lRz, rglSlider[0]
#define CLUTCH_AXIS(s) ((s).rglSlider[0])

// If clutch reads 65535 when released and 0 when pressed, keep true
static const bool INVERT_CLUTCH = true;

// How far down (0.0 - 1.0) the clutch must be pressed to shift into gear
static const float CLUTCH_BITE_POINT = 0.60f;

// G27 H-Shifter buttons (0-based DirectInput button indices)
static const int BTN_GEAR_MIN = 8;   // 1st gear
static const int BTN_GEAR_MAX = 14;  // highest forward gear
static const int BTN_REVERSE  = 15;  // Reverse gear

// ---- STATE ----
static LPDIRECTINPUT8       g_pDI    = nullptr;
static LPDIRECTINPUTDEVICE8 g_pWheel = nullptr;
static bool                 g_Running = true;

static int   g_CurrentGear = 0;      // 0 = Neutral, 1..7 = Forward, -1 = Reverse
static float g_Clutch      = 0.0f;   // 0.0 = released, 1.0 = fully pressed

// Enumerate and grab the first Logitech G27
static BOOL CALLBACK EnumDevicesCallback(const DIDEVICEINSTANCE* pdidInstance, VOID* pContext) {
    if (wcsstr(pdidInstance->tszProductName, L"G27") != nullptr ||
        strstr((const char*)pdidInstance->tszProductName, "G27") != nullptr) {
        if (SUCCEEDED(g_pDI->CreateDevice(pdidInstance->guidInstance, &g_pWheel, nullptr))) {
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
    if (!g_pWheel) return false;

    if (FAILED(g_pWheel->SetDataFormat(&c_dfDIJoystick2))) return false;
    if (FAILED(g_pWheel->SetCooperativeLevel(hWnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE))) return false;

    // Set axis range to 0..65535 (matches LogiWheelSA's DirectInput range)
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

// Reads G27 shifter & clutch and updates g_CurrentGear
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
    float raw = static_cast<float>(CLUTCH_AXIS(js)) / 65535.0f;
    g_Clutch = INVERT_CLUTCH ? (1.0f - raw) : raw;
    if (g_Clutch < 0.0f) g_Clutch = 0.0f;
    if (g_Clutch > 1.0f) g_Clutch = 1.0f;

    // 2. Read requested H-shifter gate
    int requestedGear = 0; // Neutral if no shifter button is held
    if (js.rgbButtons[BTN_REVERSE] & 0x80) {
        requestedGear = -1;
    } else {
        for (int b = BTN_GEAR_MIN; b <= BTN_GEAR_MAX; ++b) {
            if (js.rgbButtons[b] & 0x80) {
                requestedGear = (b - BTN_GEAR_MIN) + 1; // 1..7
                break;
            }
        }
    }

    // 3. Apply shift logic:
    //    - Pulling out to Neutral works anytime
    //    - Engaging a gear requires the clutch to be pressed past the bite point
    if (requestedGear == 0) {
        g_CurrentGear = 0;
    } else if (requestedGear != g_CurrentGear) {
        if (g_Clutch >= CLUTCH_BITE_POINT) {
            g_CurrentGear = requestedGear;
        }
    }
}

// ---- GTA: SA 1.0 US HOOK POINT ----
// Write current gear directly to the player's current vehicle struct (+0x4B4 = m_nCurrentGear in CVehicle 1.0 US)
static void ApplyGearToGTASA() {
    if (g_CurrentGear == 0) return; // Neutral: don't force a gear, or cut throttle

    // CPlayerPed* FindPlayerPed() address in GTA: SA 1.0 US is 0x56E210
    using FindPlayerPed_t = uint8_t*(__cdecl*)();
    auto FindPlayerPed = reinterpret_cast<FindPlayerPed_t>(0x56E210);

    uint8_t* ped = FindPlayerPed();
    if (!ped) return;

    // CPed->m_pVehicle at +0x58C
    uint8_t* vehicle = *reinterpret_cast<uint8_t**>(ped + 0x58C);
    if (!vehicle) return;

    // CVehicle->m_nCurrentGear at +0x4B4 (0 = reverse, 1..5 = forward in stock SA)
    uint8_t saGear = (g_CurrentGear == -1) ? 0 : static_cast<uint8_t>(g_CurrentGear);
    *reinterpret_cast<uint8_t*>(vehicle + 0x4B4) = saGear;
}

static DWORD WINAPI MainThread(LPVOID) {
    // Wait for GTA: SA window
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
        Sleep(10); // ~100 Hz polling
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
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        g_Running = false;
    }
    return TRUE;
}