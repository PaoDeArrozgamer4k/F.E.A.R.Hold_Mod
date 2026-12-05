// FearHold.cpp - proxy dinput8 (dinput8_hook.dll): toggle -> hold
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma comment(linker, "/EXPORT:DirectInput8Create=_DirectInput8Create@20")

struct EvData { DWORD ofs, data, time, seq; UINT_PTR app; }; // = DIDEVICEOBJECTDATA

typedef HRESULT (WINAPI *PFN_Create)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
typedef HRESULT (WINAPI *PFN_CreateDevice)(void*, REFGUID, void**, LPUNKNOWN);
typedef HRESULT (WINAPI *PFN_GetState)(void*, DWORD, LPVOID);
typedef HRESULT (WINAPI *PFN_GetData)(void*, DWORD, EvData*, DWORD*, DWORD);

struct Hook { void** vt; PFN_GetState st; PFN_GetData dt; };
static Hook g_hooks[16];
static int  g_n = 0;
static PFN_CreateDevice g_origCreateDevice = nullptr;

// ---------- log ----------
static FILE* g_log = nullptr;
static int   g_lines = 0;
static bool g_logOn = false;
static void Log(const char* fmt, ...) {
    if (!g_logOn || g_lines > 3000) return;
    if (!g_log) {
        char p[MAX_PATH];
        GetModuleFileNameA(nullptr, p, MAX_PATH);
        char* s = strrchr(p, '\\'); if (s) *s = 0;
        strcat_s(p, "\\FearHold.log");
        fopen_s(&g_log, p, "w");
        if (!g_log) return;
    }
    va_list a; va_start(a, fmt);
    fprintf(g_log, "%lu ", GetTickCount());
    vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
    g_lines++;
}

// ---------- dispositivos ----------
struct Dev { void* p; DWORD guid1; };
static Dev g_devs[16];
static int g_nDevs = 0;
static DWORD GuidOf(void* self) {
    for (int i = 0; i < g_nDevs; i++) if (g_devs[i].p == self) return g_devs[i].guid1;
    return 0;
}
static const char* NameOf(DWORD g) {
    if (g == 0x6F1D2B61) return "TECLADO";
    if (g == 0x6F1D2B60) return "MOUSE";
    return "OUTRO";
}

// ---------- vtable ----------
static void PatchSlot(void** vt, int i, void* fn) {
    DWORD old;
    VirtualProtect(&vt[i], sizeof(void*), PAGE_READWRITE, &old);
    vt[i] = fn;
    VirtualProtect(&vt[i], sizeof(void*), old, &old);
}
static Hook* Find(void* self) {
    void** vt = *(void***)self;
    for (int i = 0; i < g_n; i++) if (g_hooks[i].vt == vt) return &g_hooks[i];
    return nullptr;
}

// IDirectInputDevice8: GetDeviceState = 9, GetDeviceData = 10
static HRESULT WINAPI MyGetState(void* self, DWORD cb, LPVOID data) {
    Hook* h = Find(self);
    return h->st(self, cb, data);   // o jogo usa GetDeviceData; aqui nao mexemos
}

// ---------- configuracao e toques temporizados ----------
struct Tracked {
    DWORD dev, ofs;
    int   pending;   // quantos toques faltam enviar
    int   phase;     // 0 = livre, 1 = DOWN enviado
    DWORD tStamp;    // hora do ultimo DOWN/UP enviado
};
static Tracked g_tr[16];
static int   g_nTr = 0;
static bool  g_cfgLoaded = false;
static bool  g_holdEnabled = true;
static DWORD g_pulseMs = 60;  // tempo com a tecla "apertada"
static DWORD g_gapMs   = 60;  // pausa entre dois toques

static void AddCodes(const char* list, DWORD dev) {
    char buf[256];
    strcpy_s(buf, list);
    char* ctx = nullptr;
    for (char* t = strtok_s(buf, ", ", &ctx); t && g_nTr < 16; t = strtok_s(nullptr, ", ", &ctx)) {
        Tracked& r = g_tr[g_nTr++];
        r.dev = dev; r.ofs = strtoul(t, nullptr, 0);
        r.pending = 0; r.phase = 0; r.tStamp = 0;
    }
}
static void LoadConfig() {
    char path[MAX_PATH], kb[256], ms[256];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    char* s = strrchr(path, '\\'); if (s) *s = 0;
    strcat_s(path, "\\FearHold.ini");
    g_logOn = GetPrivateProfileIntA("Geral", "Log", 0, path) != 0;
    g_holdEnabled = GetPrivateProfileIntA("Geral", "Ativo", 1, path) != 0;
    g_pulseMs = GetPrivateProfileIntA("Geral", "PulsoMs", 60, path);
    g_gapMs   = GetPrivateProfileIntA("Geral", "PausaMs", 60, path);
    GetPrivateProfileStringA("Teclado", "Codigos", "0x70", kb, sizeof(kb), path);
    GetPrivateProfileStringA("Mouse", "Codigos", "", ms, sizeof(ms), path);
    AddCodes(kb, 0x6F1D2B61);
    AddCodes(ms, 0x6F1D2B60);
    Log("config: ativo=%d pulso=%lu pausa=%lu teclado=%s mouse=%s",
        (int)g_holdEnabled, g_pulseMs, g_gapMs, kb, ms);
}
static Tracked* FindTr(DWORD dev, DWORD ofs) {
    for (int i = 0; i < g_nTr; i++)
        if (g_tr[i].dev == dev && g_tr[i].ofs == ofs) return &g_tr[i];
    return nullptr;
}

static HRESULT WINAPI MyGetData(void* self, DWORD cbObj, EvData* data, DWORD* n, DWORD flags) {
    Hook* h = Find(self);
    if (!g_cfgLoaded) { g_cfgLoaded = true; LoadConfig(); }
    DWORD cap = n ? *n : 0;
    HRESULT hr = h->dt(self, cbObj, data, n, flags);
    if (FAILED(hr) || !data || !n || (flags & 1) || cbObj != sizeof(EvData)) return hr;

    DWORD dev = GuidOf(self);
    DWORD cnt = *n, out = 0, now = GetTickCount();

    // 1) eventos fisicos das teclas configuradas viram "toques pendentes"
    for (DWORD i = 0; i < cnt; i++) {
        EvData e = data[i];
        Tracked* t = g_holdEnabled ? FindTr(dev, e.ofs) : nullptr;
        if (t) {
            if (e.data & 0x80) {             // apertou: passa direto (o jogo liga)
                Log("[hold] %s ofs=0x%02X DOWN passa direto", NameOf(dev), e.ofs);
            } else {                         // soltou: passa o UP e agenda um toque extra (desliga)
                t->pending++;
                t->tStamp = now;             // espera a pausa antes de injetar
                Log("[hold] %s ofs=0x%02X UP + toque extra (%d)", NameOf(dev), e.ofs, t->pending);
            }
            data[out++] = e;
            continue;
        }
        if (!(dev == 0x6F1D2B60 && e.ofs < 12))
            Log("[data] %s ofs=0x%02X valor=0x%X", NameOf(dev), e.ofs, e.data);
        data[out++] = e;
    }

    // 2) envia DOWN, espera o pulso, envia UP
    for (int k = 0; k < g_nTr; k++) {
        Tracked* t = &g_tr[k];
        if (t->dev != dev || out >= cap) continue;
        DWORD val = 0xFFFFFFFF;
        if (t->phase == 0 && t->pending > 0 && now - t->tStamp >= g_gapMs) {
            val = 0x80; t->phase = 1; t->tStamp = now;
        } else if (t->phase == 1 && now - t->tStamp >= g_pulseMs) {
            val = 0x00; t->phase = 0; t->pending--; t->tStamp = now;
        }
        if (val != 0xFFFFFFFF) {
            EvData e = {};
            e.ofs = t->ofs; e.data = val; e.time = now;
            data[out++] = e;
            Log("[inj] %s ofs=0x%02X %s", NameOf(dev), t->ofs, val ? "DOWN" : "UP");
        }
    }
    *n = out;
    return hr;
}

static void HookDevice(void* dev) {
    void** vt = *(void***)dev;
    if (Find(dev) || g_n >= 16) return;
    g_hooks[g_n].vt = vt;
    g_hooks[g_n].st = (PFN_GetState)vt[9];
    g_hooks[g_n].dt = (PFN_GetData)vt[10];
    g_n++;
    PatchSlot(vt, 9,  (void*)MyGetState);
    PatchSlot(vt, 10, (void*)MyGetData);
    Log("vtable hookada");
}

// IDirectInput8: CreateDevice = 3
static HRESULT WINAPI MyCreateDevice(void* self, REFGUID g, void** dev, LPUNKNOWN u) {
    if (!g_cfgLoaded) { g_cfgLoaded = true; LoadConfig(); }
    HRESULT hr = g_origCreateDevice(self, g, dev, u);
    if (SUCCEEDED(hr) && dev && *dev) {
        if (g_nDevs < 16) { g_devs[g_nDevs].p = *dev; g_devs[g_nDevs].guid1 = g.Data1; g_nDevs++; }
        Log("CreateDevice guid=%08X (%s) dev=%p", g.Data1, NameOf(g.Data1), *dev);
        HookDevice(*dev);
    }
    return hr;
}

// ---------- ponto de entrada ----------
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID riid, LPVOID* out, LPUNKNOWN u) {
    static PFN_Create real = nullptr;
    if (!real) {
        char p[MAX_PATH];
        GetSystemDirectoryA(p, MAX_PATH);          // SysWOW64 em processo 32 bits
        strcat_s(p, "\\dinput8.dll");
        HMODULE m = LoadLibraryA(p);
        if (!m) return E_FAIL;
        real = (PFN_Create)GetProcAddress(m, "DirectInput8Create");
        if (!real) return E_FAIL;
    }
    HRESULT hr = real(h, v, riid, out, u);
    if (SUCCEEDED(hr) && out && *out) {
        void** vt = *(void***)(*out);
        if (vt[3] != (void*)MyCreateDevice) {
            g_origCreateDevice = (PFN_CreateDevice)vt[3];
            PatchSlot(vt, 3, (void*)MyCreateDevice);
        }
    }
    return hr;
}

BOOL APIENTRY DllMain(HMODULE m, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(m);
    return TRUE;
}