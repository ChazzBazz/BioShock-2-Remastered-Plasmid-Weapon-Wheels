// WheelMouseHD.asi for BioShock 2 Remastered / BioShock 2: Legacy Edition (Steam, 32-bit Bioshock2HD.exe):
// open the plasmid / weapon wheel with a held key and pick a slice with the MOUSE.
// No controller and no XInput emulation. Needs Ultimate ASI Loader (32-bit) next to Bioshock2HD.exe.
//
// How it works:
//   * The code is found by its bytes, not by fixed addresses. Everything else (objects, functions, variables) is found by name.
//   * One hook: UObject::ProcessEvent. The HUD's PostRender call drives our once-per-frame tick.
//   * Hold the wheel key  -> we run the game's own command OpenAbilityMenu / OpenWeaponMenu on the PlayerController.
//     While held, the mouse moves a pointer inside the wheel; its direction is written as a virtual right stick
//     (xRadialRight / yRadialRight), then the game's own UpdateRadialMenu_* functions are run.
//     Release the key       -> we run CloseAbilityMenu / CloseWeaponMenu (the highlighted slice is chosen).
//   * InjectBioAmmoKey: one press = one "InjectBioAmmo" command.
//   * The wheels only open where the game itself would let a controller open them (not in menus, at stations and so on).
//   * PC prompts: the lines next to an open wheel get the icon of the key that is really bound (read from the game's own active key
//     bindings). Only the text of three HUD text fields is changed, in memory. If this part does not fit, only the prompts are switched off.
//   * While the game's fade-in after a load is on top of the HUD, the game ignores its own open command. The mod then calls the HUD directly.
//   If anything does not match or throws, the mod switches itself off and the game runs as if it were not installed.
//
// Build: build_wheelmousehd.bat (32-bit, Visual Studio). Settings: WheelMouseHD.ini next to the .asi (re-read every time a wheel opens).

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stdarg.h>
#include <math.h>

#define WHEELMOUSE_VERSION "1.1.0"

typedef unsigned int u32;

// object layout, read from the exe's own code
#define O_OUTER    0x1C      // the object it belongs to
#define O_NAME     0x28      // name: index, number
#define O_CLASS    0x30
#define P_OFFSET   0x74      // a property's place inside its object
#define NAME_STR   0x10      // the text inside a name entry

static const float STICK_SLOPE = 1.2903f, STICK_ICPT = -0.2903f;      // what the game stores for a stick position (its dead zone is 0.225)

// ------------------------------------------------------------------ globals
static HMODULE g_self = 0;
static char    g_dir[MAX_PATH], g_ini[MAX_PATH], g_logPath[MAX_PATH];
static CRITICAL_SECTION g_cs;
static LARGE_INTEGER g_qf, g_q0;
static int     g_logOn = 0;
static volatile LONG g_dead = 0;         // set after an exception: the mod does nothing any more
static volatile int  g_injecting = 0;    // 1 while one of OUR calls is running (our hooks ignore it)

static DWORD g_trPE = 0;                 // trampoline = the original ProcessEvent
static DWORD g_cmdFn = 0;                // the game's own "run a command on this object" function
static u32   g_names = 0, g_objs = 0;    // the name array and the object array {data, count}

// learned from the game
static void* g_pc = 0; static u32 g_hudOff = 0;        // ShockPlayerController, and where it keeps its HUD
static void* g_hud = 0; static void* g_notHud = 0; static u32 g_notHudClass = 0;     // ShockHUD (its PostRender drives the tick)
static double g_learnAt = 0.0;
static u32   g_offX = 0, g_offY = 0;                   // xRadialRight / yRadialRight inside the PlayerController
static double g_lastStickCmd = -1e9;                   // when the game itself last sent a stick command (a real controller)
static u32   g_input = 0, g_offCtx = 0;                // the engine's Input object, and where it keeps the name of the active input context
static void* g_velFn = 0; static volatile LONG g_tickN = 0;          // a per-frame world function (tells us the world is running)
static double g_postAt = -1e9;                         // last PostRender
static int   g_nPost = 0, g_nBackup = 0, g_nDirect = 0, g_nPad = 0;  // per wheel, for the log
static float g_maxPtr = 0.0f;

// the stack of Flash movies that are playing: the game's own open / close commands only work while the HUD is the last one
static u32   g_gui = 0, g_offPlaying = 0;

// PC prompts
static int   g_prOn = 1, g_prX = 0, g_prY = 0;         // settings
static volatile LONG g_prDead = 1;                     // 1 = this part is off (not found, or it failed); the wheels do not depend on it
static DWORD g_trCall = 0;                             // trampoline = the original "run a queued HUD call" function
static DWORD g_queueCall = 0;                          // the game's own "queue a call to a movie" function
static u32   g_vtSprite = 0, g_vtText = 0;             // which Flash objects are sprites / text fields
static u32   g_padVar = 0;                             // where the game keeps the object that knows whether controller mode is on
static u32   g_offBinds = 0;                           // where the Input object keeps the active set of key binds
static CRITICAL_SECTION g_pcs;
enum { P_HEALTH = 0, P_EVE, P_ABILITY, P_WEAPON, P_COUNT };
static const char* P_VAR[P_COUNT] = { "RadialUseHealthText", "RadialUseEveText", "SelectAbilityText", "SelectWeaponText" };
static char  g_prIcon[P_COUNT][64];                    // what goes in front of the text
static int   g_prMode[P_COUNT];                        // 0 = leave the game's text alone, 1 = icon + text, 2 = hide the line
static char  g_prText[P_COUNT][200];                   // the game's own text (in the player's language), remembered the first time it is seen
static volatile LONG g_prHits = 0;                     // text fields handled for this wheel, for the log
static int    g_prBuilt = 0; static double g_prNext = 0.0;

// virtual stick
static volatile int   g_ovActive = 0; static volatile float g_ovX = 0.0f, g_ovY = 0.0f;
static int g_directSteer = 0;

// mouse
static volatile LONG g_mdx = 0, g_mdy = 0;
static volatile LONG g_cx = -100000, g_cy = -100000;

// settings (WheelMouseHD.ini)
static int   g_keyA = 0, g_keyW = 0, g_ibKey = 0;
static int   g_steerDelay = 0, g_holdDelay = 0, g_invertY = 0;
static float g_sens = 0.005f, g_mDead = 0.25f, g_ptrR = 1.25f, g_bkDeg = 4.0f;
static const float g_defl = 1.0f;          // stick strength once past the dead zone: the game picks the slice by direction, so always full

// state
static int    g_state = 0;               // 0 = idle, 1 = plasmid wheel open (by us), 2 = weapon wheel open (by us)
static double g_tOpen = 0.0, g_lastTick = 0.0;
static bool   g_wasA = false, g_wasW = false;
static int    g_pend = 0; static double g_pendAt = 0.0;     // wheel requested by a held key: waiting for HoldDelayMs, or until the game allows it
static char   g_waitWhy[128] = "";                          // why it is waiting (log only)
static int    g_seenOpen = 0, g_tries = 0; static double g_retryAt = 0.0;     // has the game really opened the wheel?
static float  g_mvx = 0.0f, g_mvy = 0.0f, g_bkAng = 0.0f; static int g_bkHave = 0;
static int    g_inTick = 0;
static bool   g_ibWas = false; static LONG g_ibLastN = 0; static double g_ibRunAt = 0.0;

static double NowMs() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (double)(t.QuadPart - g_q0.QuadPart) * 1000.0 / (double)g_qf.QuadPart; }

// ------------------------------------------------------------------ log (off by default; problems that stop the mod are always written)
static void LogV(const char* fmt, va_list ap)
{
    char line[400];
    int n = _vsnprintf(line, sizeof(line) - 40, fmt, ap);
    if (n < 0) n = (int)sizeof(line) - 40;
    char stamp[32]; int sn = _snprintf(stamp, sizeof(stamp), "[%9.1f] ", NowMs());
    if (sn < 0) sn = 0;
    line[n++] = '\r'; line[n++] = '\n'; line[n] = 0;
    EnterCriticalSection(&g_cs);
    FILE* f = fopen(g_logPath, "ab");
    if (f) { fwrite(stamp, 1, sn, f); fwrite(line, 1, n, f); fclose(f); }
    LeaveCriticalSection(&g_cs);
}
static void Log(const char* fmt, ...)
{
    static volatile LONG lines = 0;
    if (!g_logOn || InterlockedIncrement(&lines) > 2000) return;
    va_list ap; va_start(ap, fmt); LogV(fmt, ap); va_end(ap);
}
static void LogAlways(const char* fmt, ...)
{
    static volatile LONG lines = 0;
    if (InterlockedIncrement(&lines) > 50) return;
    va_list ap; va_start(ap, fmt); LogV(fmt, ap); va_end(ap);
}

// ------------------------------------------------------------------ guarded reads, names, objects
static u32 At(u32 obj, u32 off)
{
    if (!obj) return 0;
    __try { return *(const volatile u32*)(obj + off); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static int NameOf(u32 obj, char* out, int n)
{
    int ok = 0; out[0] = 0;
    __try {
        u32 idx = *(const u32*)(obj + O_NAME), num = *(const u32*)(obj + O_NAME + 4);
        u32* arr = *(u32**)g_names; u32 cnt = *(u32*)(g_names + 4);
        if (arr && idx < cnt && arr[idx]) {
            const WCHAR* w = (const WCHAR*)(arr[idx] + NAME_STR);
            int i = 0;
            for (; i < n - 14 && w[i]; i++) {
                if (w[i] < 32 || w[i] > 126) { i = -1; break; }
                out[i] = (char)w[i];
            }
            if (i > 0) {
                out[i] = 0;
                if (num > 0) _snprintf(out + i, 12, "_%u", num - 1);
                ok = 1;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = 0; }
    if (!ok) strcpy(out, "?");
    return ok;
}
static bool Named(u32 obj, const char* want) { char nm[96]; return obj && NameOf(obj, nm, sizeof(nm)) && !strcmp(nm, want); }
static u32 U(const void* p) { return (u32)(size_t)p; }

// ------------------------------------------------------------------ which script functions we care about
enum { K_NONE = 0, K_POST, K_LX, K_LY, K_RX, K_RY, K_PCTICK, K_VEL, K_CTX, K_COUNT };
static const char* K_NAME[K_COUNT] = { "", "PostRender", "UpdateRadialMenu_LX", "UpdateRadialMenu_LY",
                                       "UpdateRadialMenu_RX", "UpdateRadialMenu_RY", "PlayerTick", "ModifyVelocity", "OnInputContextChanged" };

#define HT_SIZE 16384
struct FnSlot { void* volatile fn; volatile int cls; };
static FnSlot g_ht[HT_SIZE];
static volatile LONG g_htUsed = 0;

static int ClassifyName(void* fn)
{
    char nm[128];
    NameOf(U(fn), nm, sizeof(nm));
    for (int k = 1; k < K_COUNT; k++) if (strcmp(nm, K_NAME[k]) == 0) return k;
    return 0;
}
static int Classify(void* fn)
{
    unsigned h = ((U(fn) >> 4) * 2654435761u) >> 18;     // 14 bits
    for (int n = 0; n < HT_SIZE; n++) {
        FnSlot* s = &g_ht[(h + n) & (HT_SIZE - 1)];
        void* f = s->fn;
        if (f == fn) return s->cls;
        if (!f) {
            if (g_htUsed > HT_SIZE - HT_SIZE / 4) return ClassifyName(fn);     // table nearly full: still correct, only slower
            int c = ClassifyName(fn);
            s->cls = c;
            s->fn = fn;
            InterlockedIncrement(&g_htUsed);
            return c;
        }
    }
    return 0;
}

// Where a controller cannot open the wheels: the input contexts in the game's own DefUser.ini that have no OpenAbilityMenu / OpenWeaponMenu.
// Anything not listed here is allowed. Hacking (HackPrototype) is allowed for both wheels on purpose, although a controller only gets the plasmid wheel.
// RadialActive (a wheel is open) is left out on purpose: pressing the key again can then free a stuck wheel.
static const char* NO_WHEELS[] = {
    "RescueVentChoice", "InventoryUIActive", "ContainerUIActive", "PlasmidEquipUIActive", "VendingMachineUIActive", "CraftingUIActive",
    "InGameManualUIActive", "InGameManualUIActive_TriggerSwap", "InGameManualUIActive_SouthpawTriggerSwap", "PauseUIActive", "DNAUIActive",
    "CalibrationUIActive", "HackingUIActive", "MapsUIActive", "ResearchUIActive", "CharacterUIActive", "ComboLockUIActive", "WeaponStationUIActive",
    "WarningUIActive", "NullAllInputExceptHarvestRelease", "NullInput", "MovementOnly", "OnlyMedHypo", "OnlyMedHypoAndMovement",
    "OnlyMedHypoAndMovement_Southpaw", "OnlyMedHypoAndMovement_SouthpawTriggerSwap", "EverythingExceptWeaponAndPlasmids", "ExcorcisingGatherer",
    "BathysphereUIActive", "PhotoGradingUIActive", "LittleSisterMode", "LittleSisterMode_Southpaw", "LittleSisterMode_SouthpawTriggerSwap",
    "ChoiceMovie", "PreludeUIActive", "DLCMinigame", "DLC4UIActive", 0 };
static const char* NO_WEAPON_WHEEL[] = { "SpecialCameraOnlyMode", 0 };      // the plasmid wheel is allowed here

static int NameText(u32 idx, u32 num, char* out, int n)
{
    u32 fake[(O_NAME + 8) / 4]; memset(fake, 0, sizeof(fake));
    fake[O_NAME / 4] = idx; fake[O_NAME / 4 + 1] = num;
    return NameOf(U(fake), out, n);
}
static int ActiveContext(char* out, int n)
{
    strcpy(out, "?");
    if (!g_input || !g_offCtx) return 0;
    return NameText(At(g_input, g_offCtx), At(g_input, g_offCtx + 4), out, n);
}
static bool WheelAllowed(int wheel, char* ctx, int n)
{
    if (!ActiveContext(ctx, n)) return true;                 // unknown: do not get in the way
    for (int i = 0; NO_WHEELS[i]; i++) if (!_stricmp(ctx, NO_WHEELS[i])) return false;
    if (wheel == 2) for (int i = 0; NO_WEAPON_WHEEL[i]; i++) if (!_stricmp(ctx, NO_WEAPON_WHEEL[i])) return false;
    return true;
}

// ------------------------------------------------------------------ the movies that are playing
static u32 MovieCount(u32* data)
{
    *data = 0;
    if (!g_gui || !g_offPlaying) return 0;
    u32 n = At(g_gui, g_offPlaying + 4);
    *data = At(g_gui, g_offPlaying);
    return (*data && n > 0 && n <= 64) ? n : 0;
}
static int TopMovie(char* out, int n)                     // 0 = unknown
{
    u32 d, c = MovieCount(&d);
    out[0] = 0;
    return c ? NameOf(At(d, (c - 1) * 4), out, n) : 0;
}
static u32 HudMovie()
{
    u32 d, c = MovieCount(&d);
    for (u32 i = 0; i < c; i++) { u32 m = At(d, i * 4); if (Named(m, "HUD")) return m; }
    return 0;
}
static void MovieStack(char* out, int n)
{
    u32 d, c = MovieCount(&d);
    out[0] = 0;
    if (!c) { _snprintf(out, n - 1, "(not readable)"); out[n - 1] = 0; return; }
    for (u32 i = 0; i < c; i++) {
        char nm[96]; NameOf(At(d, i * 4), nm, sizeof(nm));
        if (strlen(out) + strlen(nm) + 4 < (size_t)n) { if (i) strcat(out, " > "); strcat(out, nm); }
    }
}

// after a load: find the PlayerController that uses this HUD, the stick variables, and the input object
static bool Learn()
{
    u32 arr = At(g_objs, 0), num = At(g_objs, 4), hud = U(g_hud);
    if (!arr || !num || num > 4000000) return false;
    void* pc = 0; u32 hudOff = 0, ox = 0, oy = 0, inp = 0, gui = 0, op = 0;
    for (u32 i = 0; i < num; i++) {
        u32 o = At(arr, i * 4); if (!o) continue;
        char c[64]; if (!NameOf(At(o, O_CLASS), c, sizeof(c))) continue;
        if (!pc && !strncmp(c, "ShockPlayerController", 21)) {
            for (u32 off = 0x34; off < 0x1000; off += 4) if (At(o, off) == hud) { pc = (void*)(size_t)o; hudOff = off; break; }
        } else if (!strcmp(c, "FloatProperty")) {
            if ((!ox || !oy) && Named(At(o, O_OUTER), "PlayerController")) {
                if (Named(o, "xRadialRight")) ox = At(o, P_OFFSET); else if (Named(o, "yRadialRight")) oy = At(o, P_OFFSET);
            }
        } else if (!strcmp(c, "ArrayProperty")) {
            if (!op && Named(o, "PlayingMovies") && Named(At(o, O_OUTER), "FlashGUIController")) op = At(o, P_OFFSET);
        } else if (strstr(c, "FlashGUIController")) gui = o;
        else if (!strcmp(c, "Input")) inp = o;
    }
    if (!pc || !ox || !oy || ox > 0x4000 || oy > 0x4000) {
        Log("not ready: PlayerController %p, stick variables +0x%x / +0x%x", pc, ox, oy);
        return false;
    }
    g_offX = ox; g_offY = oy; g_hudOff = hudOff; g_pc = pc; g_input = inp;
    g_gui = gui; g_offPlaying = (op && op < 0x4000) ? op : 0;
    Log("learned: PlayerController %p (HUD at +0x%x), xRadialRight +0x%x, yRadialRight +0x%x", pc, hudOff, ox, oy);
    char ctx[96]; int known = ActiveContext(ctx, sizeof(ctx));
    Log("input object %08x, active input context: %s%s", inp, ctx, known ? "" : " (not readable: the wheels will not be blocked in menus)");
    char ms[256]; MovieStack(ms, sizeof(ms));
    Log("movie list: object %08x, +0x%x, playing now: %s", g_gui, g_offPlaying, ms);
    return true;
}
static bool PcValid() { return g_pc && g_hud && At(U(g_pc), g_hudOff) == U(g_hud); }

// ------------------------------------------------------------------ calling into the game
static int RawCmd(void* thisPtr, const WCHAR* cmdText)
{
    DWORD fnAddr = g_cmdFn; int r = 0;
    __asm {
        push 0                   // executor: only used by functions that take an object
        push 0                   // output device: only used to report bad parameters, and we only run functions without parameters
        push cmdText
        mov  ecx, thisPtr
        call fnAddr
        mov  r, eax
    }
    return r;
}

// run one command (a script function without parameters) on the PlayerController through the game's own command path
static bool RunCmd(const WCHAR* text, int* retv)
{
    if (retv) *retv = 0;
    if (g_dead || !g_cmdFn || !PcValid()) return false;
    bool okk = true; int r = 0;
    g_injecting = 1;
    __try { r = RawCmd(g_pc, text); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_dead = 1; okk = false; }
    g_injecting = 0;
    if (!okk) LogAlways("!! exception inside a command - the mod is now OFF for this session");
    if (retv) *retv = r;
    return okk;
}

// ------------------------------------------------------------------ the virtual right stick
static float MapStick(float v)
{
    float u = (v < 0.0f) ? -v : v, sg = (v < 0.0f) ? -1.0f : 1.0f;
    float root = -STICK_ICPT / STICK_SLOPE;
    if (u <= root) return 0.0f;
    return sg * (STICK_SLOPE * u + STICK_ICPT);
}
static void WriteStick(float vx, float vy)
{
    if (!PcValid() || !g_offX || !g_offY) return;
    __try {
        *(volatile float*)(U(g_pc) + g_offX) = MapStick(vx);
        *(volatile float*)(U(g_pc) + g_offY) = MapStick(vy);
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_dead = 1; LogAlways("!! exception while writing the stick values - the mod is now OFF for this session"); }
}
static void CentreSticks()
{
    g_ovActive = 0; g_ovX = 0.0f; g_ovY = 0.0f;
    if (g_directSteer) { WriteStick(0.0f, 0.0f); g_directSteer = 0; }
}
// what the game does every frame while a controller is used: the four stick functions, always in this order. The game's own HUD movie then
// calls RightStickChanging / LeftStickChanging back by itself.
static void RunFullStickFrame()
{
    int r[4] = { 0, 0, 0, 0 };
    RunCmd(L"UpdateRadialMenu_LX", &r[0]);
    RunCmd(L"UpdateRadialMenu_LY", &r[1]);
    RunCmd(L"UpdateRadialMenu_RX", &r[2]);
    RunCmd(L"UpdateRadialMenu_RY", &r[3]);
    if (g_nDirect++ == 0) Log("first stick frame: game answered %d %d %d %d (1 = function found)", r[0], r[1], r[2], r[3]);
}

// ------------------------------------------------------------------ settings
static int ParseKey(const char* s)
{
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return 0;
    if (!_strnicmp(s, "NUMPAD", 6) && s[6] >= '0' && s[6] <= '9' && !s[7]) return VK_NUMPAD0 + (s[6] - '0');
    if (!_strnicmp(s, "MOUSE", 5)) {
        switch (atoi(s + 5)) { case 1: return VK_LBUTTON; case 2: return VK_RBUTTON; case 3: return VK_MBUTTON; case 4: return VK_XBUTTON1; case 5: return VK_XBUTTON2; }
        return 0;
    }
    if (!_stricmp(s, "COMMA")) return VK_OEM_COMMA;
    if (!_stricmp(s, "PERIOD")) return VK_OEM_PERIOD;
    if (!_stricmp(s, "TAB")) return VK_TAB;
    if (!_stricmp(s, "SPACE")) return VK_SPACE;
    if (!_stricmp(s, "SHIFT")) return VK_SHIFT;
    if (!_stricmp(s, "CTRL")) return VK_CONTROL;
    if (!_stricmp(s, "ALT")) return VK_MENU;
    if (!_stricmp(s, "CAPSLOCK")) return VK_CAPITAL;
    if (!_stricmp(s, "LSHIFT")) return VK_LSHIFT;
    if (!_stricmp(s, "LCTRL")) return VK_LCONTROL;
    if (!_stricmp(s, "LALT")) return VK_LMENU;
    if (!_stricmp(s, "GRAVE")) return VK_OEM_3;
    if ((s[0] == 'F' || s[0] == 'f') && s[1] >= '0' && s[1] <= '9') { int n = atoi(s + 1); if (n >= 1 && n <= 12) return VK_F1 + n - 1; }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return (int)strtol(s, NULL, 16);
    if (s[1] == 0) { char c = s[0]; if (c >= 'a' && c <= 'z') c -= 32; return (unsigned char)c; }
    return 0;
}

// a key setting: empty or unrecognised -> the default, NONE -> 0 (off)
static int IniKey(const char* section, const char* name, const char* defText)
{
    char b[64];
    GetPrivateProfileStringA(section, name, defText, b, sizeof(b), g_ini);
    char* sc = strchr(b, ';'); if (sc) *sc = 0;                       // allow a trailing comment
    int L = (int)strlen(b); while (L > 0 && (b[L - 1] == ' ' || b[L - 1] == '\t' || b[L - 1] == '\r')) b[--L] = 0;
    const char* s = b; while (*s == ' ' || *s == '\t') s++;
    if (!*s) return ParseKey(defText);
    if (!_stricmp(s, "NONE")) return 0;
    int k = ParseKey(s);
    return k ? k : ParseKey(defText);
}
static float IniFloat(const char* section, const char* name, const char* def)
{
    char b[48];
    GetPrivateProfileStringA(section, name, def, b, sizeof(b), g_ini);
    char* sc = strchr(b, ';'); if (sc) *sc = 0;
    return (float)atof(b);
}

static void LoadConfig(bool first)
{
    if (first) g_logOn = GetPrivateProfileIntA("Debug", "Log", 0, g_ini) != 0;
    g_keyA = IniKey("Wheel", "PlasmidWheelKey", "TAB");
    g_keyW = IniKey("Wheel", "WeaponWheelKey", "E");
    g_steerDelay = GetPrivateProfileIntA("Wheel", "SteerDelayMs", 0, g_ini);
    g_holdDelay  = GetPrivateProfileIntA("Wheel", "HoldDelayMs", 0, g_ini);
    g_invertY    = GetPrivateProfileIntA("Wheel", "InvertY", 0, g_ini);
    g_sens  = IniFloat("Wheel", "Sensitivity", "0.005");
    g_mDead = IniFloat("Wheel", "Deadzone", "0.25");
    g_ptrR  = IniFloat("Advanced", "PointerRadius", "1.25");
    g_bkDeg = IniFloat("Advanced", "Backlash", "4");
    g_ibKey = IniKey("Keys", "InjectBioAmmoKey", "NONE");
    g_prOn = GetPrivateProfileIntA("Prompts", "KeyPrompts", 1, g_ini);
    g_prX = (int)GetPrivateProfileIntA("Advanced", "IconX", 0, g_ini);
    g_prY = (int)GetPrivateProfileIntA("Advanced", "IconY", 0, g_ini);
    if (g_prX < -99) g_prX = -99; if (g_prX > 99) g_prX = 99;
    if (g_prY < -99) g_prY = -99; if (g_prY > 99) g_prY = 99;
    if (g_sens < 0.0001f) g_sens = 0.0001f; if (g_sens > 0.1f) g_sens = 0.1f;
    if (g_mDead < 0.0f) g_mDead = 0.0f; if (g_mDead > 0.95f) g_mDead = 0.95f;
    if (g_ptrR < 0.5f) g_ptrR = 0.5f; if (g_ptrR > 4.0f) g_ptrR = 4.0f;
    if (g_bkDeg < 0.0f) g_bkDeg = 0.0f; if (g_bkDeg > 30.0f) g_bkDeg = 30.0f;
    if (g_steerDelay < 0) g_steerDelay = 0; if (g_steerDelay > 5000) g_steerDelay = 5000;
    if (g_holdDelay < 0) g_holdDelay = 0; if (g_holdDelay > 1000) g_holdDelay = 1000;
    if (first) Log("settings: plasmid key 0x%02x, weapon key 0x%02x, inject key 0x%02x, steerDelay %d ms, holdDelay %d ms, sensitivity %.4f, deadzone %.2f",
                   g_keyA, g_keyW, g_ibKey, g_steerDelay, g_holdDelay, g_sens, g_mDead);
}

// ------------------------------------------------------------------ PC prompts, part 1 (game thread): which key does what
static bool IsPadIndex(int k) { return (k >= 0x98 && k <= 0x9F) || (k >= 0xA4 && k <= 0xB7); }     // the game's own controller entries

// the key bound to a command in the set of binds that is active right now (a wheel is open, so: what really works in the wheel). 0 = none
static int KeyFor(const char* cmd)
{
    if (!g_input || !g_offBinds) return 0;
    u32 ctx = At(g_input, g_offBinds); if (!ctx) return 0;
    int found = 0;
    __try {
        for (int k = 1; k < 255 && !found; k++) {
            if (IsPadIndex(k)) continue;
            const u32* s = (const u32*)(ctx + 0x40 + (u32)k * 12);
            const WCHAR* w = (const WCHAR*)(size_t)s[0];
            if (!w || s[1] < 2 || s[1] > 2048) continue;
            // a bind can hold several commands: "A | B | onRelease C"
            while (*w && !found) {
                while (*w == ' ' || *w == '|') w++;
                int i = 0;
                while (cmd[i] && ((w[i] | 32) == (WCHAR)(cmd[i] | 32))) i++;
                if (!cmd[i] && (w[i] == 0 || w[i] == ' ' || w[i] == '|')) found = k;
                while (*w && *w != '|') w++;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { found = 0; }
    return found;
}

// key code -> the game's own key picture. Codes are normal Windows key codes; the mouse wheel is 0xEC / 0xED and mouse 4-8 are 0xC1-0xC5 in this engine.
static void IconFor(int vk, char* out, int n)
{
    static const struct { int vk; const char* icon; } T[] = {
        { 0x01, "LeftMouse" }, { 0x02, "RightMouse" }, { 0x04, "MiddleMouse" }, { 0x05, "Mouse4" }, { 0x06, "Mouse5" }, { 0xC1, "Mouse4" }, { 0xC2, "Mouse5" },
        { 0xEC, "MouseWheelUp" }, { 0xED, "MouseWheelDown" },
        { 0x08, "Backspace" }, { 0x09, "Tab" }, { 0x0D, "Enter" }, { 0x10, "SHIFT" }, { 0xA0, "SHIFT" }, { 0xA1, "SHIFT" },
        { 0x11, "CTRL" }, { 0xA2, "CTRL" }, { 0xA3, "CTRL" }, { 0x12, "ALT" }, { 0xA4, "ALT" }, { 0xA5, "ALT" },
        { 0x14, "CapsLock" }, { 0x1B, "Escape" }, { 0x20, "SPACE" }, { 0x21, "PageUp" }, { 0x22, "PageDown" }, { 0x23, "End" }, { 0x24, "Home" },
        { 0x25, "Left" }, { 0x26, "Up" }, { 0x27, "Right" }, { 0x28, "Down" }, { 0x2D, "Insert" }, { 0x2E, "Delete" },
        { 0x6A, "NumPad_Star" }, { 0x6B, "NumPad_Plus" }, { 0x6D, "NumPad_Minus" }, { 0x6E, "NumPad_Period" }, { 0x6F, "NumPad_Slash" },
        { 0x90, "NUMLOCK" }, { 0xBA, "Semicolon" }, { 0xBB, "Equals" }, { 0xBC, "Comma" }, { 0xBD, "Minus" }, { 0xBE, "Period" }, { 0xBF, "Slash" },
        { 0xC0, "Tilde" }, { 0xDB, "LeftBracket" }, { 0xDC, "Backslash" }, { 0xDD, "RightBracket" }, { 0xDE, "SingleQuote" }, { 0, 0 } };
    char nm[32]; nm[0] = 0;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { nm[0] = (char)vk; nm[1] = 0; }
    else if (vk >= 0x60 && vk <= 0x69) _snprintf(nm, sizeof(nm), "NUMPAD%d", vk - 0x60);
    else if (vk >= 0x70 && vk <= 0x7B) _snprintf(nm, sizeof(nm), "F%d", vk - 0x6F);
    else for (int i = 0; T[i].icon; i++) if (T[i].vk == vk) { strcpy(nm, T[i].icon); break; }
    if (!nm[0]) { _snprintf(out, n - 1, vk >= 0xC3 && vk <= 0xC5 ? "[MOUSE %d]" : "[0x%02X]", vk >= 0xC3 && vk <= 0xC5 ? vk - 0xBD : vk); out[n - 1] = 0; return; }     // no picture for this key in the game
    char pos[32]; pos[0] = 0;
    if (g_prX) _snprintf(pos, sizeof(pos), " x=%d", g_prX);
    if (g_prY) _snprintf(pos + strlen(pos), sizeof(pos) - strlen(pos), " y=%d", g_prY);
    pos[sizeof(pos) - 1] = 0;
    _snprintf(out, n - 1, "<img src=Key_%s%s>", nm, pos); out[n - 1] = 0;
}

static bool PadMode()                  // the game's own check for its controller setting
{
    if (!g_padVar) return false;
    int r = 0;
    __try {
        u32 o = *(u32*)(*(u32*)g_padVar + 0x4C);
        typedef int (__thiscall *Fn)(void*);
        r = ((Fn)(*(u32**)o)[0x120 / 4])((void*)o);
    } __except (EXCEPTION_EXECUTE_HANDLER) { r = 0; }
    return r != 0;
}

static void BuildPrompts()
{
    char ic[P_COUNT][64]; int mode[P_COUNT]; memset(ic, 0, sizeof(ic)); memset(mode, 0, sizeof(mode));
    bool pad = PadMode(); int kh = 0, ke = 0;
    if (g_prOn && !pad) {
        kh = KeyFor("ConsumeMedHypo");
        ke = g_ibKey ? g_ibKey : KeyFor("InjectBioAmmo");
        if (kh) IconFor(kh, ic[P_HEALTH], 64);
        if (ke) IconFor(ke, ic[P_EVE], 64);
        mode[P_HEALTH] = kh ? 1 : 2;                       // no key does this: the line would only confuse
        mode[P_EVE]    = ke ? 1 : 2;
        char pos[32]; pos[0] = 0;
        if (g_prX) _snprintf(pos, sizeof(pos), " x=%d", g_prX);
        if (g_prY) _snprintf(pos + strlen(pos), sizeof(pos) - strlen(pos), " y=%d", g_prY);
        pos[sizeof(pos) - 1] = 0;
        _snprintf(ic[P_ABILITY], 63, "<img src=Key_MouseBase%s>", pos);
        strcpy(ic[P_WEAPON], ic[P_ABILITY]);
        mode[P_ABILITY] = mode[P_WEAPON] = 1;
    }
    EnterCriticalSection(&g_pcs);
    memcpy(g_prIcon, ic, sizeof(ic)); memcpy(g_prMode, mode, sizeof(mode));
    LeaveCriticalSection(&g_pcs);
    InterlockedExchange(&g_prHits, 0);
    Log("prompts: on %d, controller mode %d, first aid key 0x%02x %s, EVE key 0x%02x %s", g_prOn, pad ? 1 : 0, kh, ic[P_HEALTH], ke, ic[P_EVE]);
}

// Ask the game to run a HUD call named "WheelMousePrompts" the way it runs all its HUD calls. Our hook catches it when its turn comes, so the
// text is only touched where and when the game itself works on the HUD.
static const char PROMPT_CALL[] = "WheelMousePrompts";
static void QueuePrompts()
{
    if (g_prDead) return;
    u32 hud = HudMovie(); if (!hud) return;
    typedef void (__cdecl *Fn)(u32 movie, const char* method, const char* format, ...);
    __try { ((Fn)(size_t)g_queueCall)(hud, PROMPT_CALL, ""); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_prDead = 1; }
    if (g_prDead) LogAlways("!! exception while queueing the prompts - the PC prompts are now off, the wheels still work");
}

// ------------------------------------------------------------------ PC prompts, part 2 (inside the HUD call): change the text fields
// text in a Flash string object: short text is stored inside it, long text behind a pointer
static const char* FlashStr(u32 s) { return (*(const BYTE*)s == 0xFF) ? *(const char**)(s + 12) : (const char*)(s + 1); }

static bool IsPrompt(u32 field)
{
    const char* var = FlashStr(*(u32*)(field + 0x84) + 0x20);
    for (int p = 0; p < P_COUNT; p++) if (!strcmp(var, P_VAR[p])) return true;
    return false;
}
static void PromptText(u32 field)
{
    const char* var = FlashStr(*(u32*)(field + 0x84) + 0x20);
    int p = 0;
    while (p < P_COUNT && strcmp(var, P_VAR[p])) p++;
    if (p == P_COUNT) return;
    const char* cur = FlashStr(field + 0xBC);
    if (cur[0] && cur[0] != '<' && cur[0] != '[' && strlen(cur) < sizeof(g_prText[0]) && strcmp(cur, g_prText[p])) strcpy(g_prText[p], cur);
    if (!g_prText[p][0]) return;                            // never seen the game's own text: leave it alone
    char want[300]; want[0] = 0;
    if (g_prMode[p] == 0) strcpy(want, g_prText[p]);
    else if (g_prMode[p] == 1) { _snprintf(want, sizeof(want) - 1, "%s %s", g_prIcon[p], g_prText[p]); want[sizeof(want) - 1] = 0; }
    InterlockedIncrement(&g_prHits);
    if (!strcmp(cur, want)) return;
    typedef void (__thiscall *Fn)(void*, const char*);
    ((Fn)(*(u32**)field)[0x124 / 4])((void*)field, want);   // the text field's own "set text"
}
static void WalkSprite(u32 sprite, int depth, int* budget)
{
    u32 field[8]; int nf = 0;                               // setting a text with a key icon adds the icon to this same list: read it fresh, change texts last
    for (int i = 0; *budget > 0; i++) {
        u32 list = *(u32*)(sprite + 0x8C); if (!list) return;
        int n = *(int*)(list + 4); if (n > 4096 || i >= n) break;
        u32 c = *(u32*)(*(u32*)list + (u32)i * 8 + 4); if (!c) continue;
        (*budget)--;
        u32 vt = *(u32*)c;
        if (vt == g_vtText) { if (nf < 8 && IsPrompt(c)) field[nf++] = c; }
        else if (vt == g_vtSprite && depth < 12) WalkSprite(c, depth + 1, budget);
    }
    for (int i = 0; i < nf; i++) PromptText(field[i]);
}
static void ApplyPrompts(u32 movie)
{
    EnterCriticalSection(&g_pcs);
    __try {
        u32 root = *(u32*)(movie + 0x128);
        u32 sprite = root ? *(u32*)(root + 0x0C) : 0;
        int budget = 20000;
        if (sprite && *(u32*)sprite == g_vtSprite) WalkSprite(sprite, 0, &budget);
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_prDead = 1; }
    LeaveCriticalSection(&g_pcs);
    if (g_prDead) LogAlways("!! exception while changing the prompts - the PC prompts are now off, the wheels still work");
}

// every call the game makes to one of its movies comes through here. 1 = it was ours, do not pass it on
static int __cdecl C_Call(void* movie, const u32* name)
{
    int ours = 0; char nm[48]; nm[0] = 0;
    __try {
        const WCHAR* w = (const WCHAR*)(size_t)name[0];
        if (w && name[1] > 1) {
            int i = 0;
            while (i < 47 && w[i]) { nm[i] = (char)w[i]; i++; }
            nm[i] = 0;
            ours = !strcmp(nm, PROMPT_CALL);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { ours = 0; }
    if (ours) { if (!g_prDead) ApplyPrompts(U(movie)); return 1; }
    if (g_logOn) {
        static volatile LONG nLog = 0;
        if ((strstr(nm, "Quest") || strstr(nm, "RadialMenu") || !strcmp(nm, "OpenAbilityMenu") || !strcmp(nm, "OpenWeaponMenu"))
            && InterlockedIncrement(&nLog) <= 400) Log("  HUD call: %s", nm);
    }
    return 0;
}
// After pushad(32)+pushfd(4) the first argument is at [esp+40].
static __declspec(naked) void Hook_Call()
{
    __asm {
        pushad
        pushfd
        mov  eax, [esp + 40]     // name of the method
        push eax
        push ecx                 // the movie
        call C_Call
        add  esp, 8
        test eax, eax
        jnz  ours
        popfd
        popad
        jmp  dword ptr [g_trCall]
    ours:
        popfd
        popad
        ret  8
    }
}

// ------------------------------------------------------------------ mouse (a low-level hook on its own thread; the game re-centring the cursor is ignored)
static LRESULT CALLBACK MouseLL(int code, WPARAM w, LPARAM l)
{
    if (code == HC_ACTION && w == WM_MOUSEMOVE) {
        const MSLLHOOKSTRUCT* ms = (const MSLLHOOKSTRUCT*)l;
        POINT cur = ms->pt;
        GetCursorPos(&cur);                                 // inside the hook the cursor is still at its OLD position
        LONG ddx = ms->pt.x - cur.x, ddy = ms->pt.y - cur.y;
        bool injected = (ms->flags & LLMHF_INJECTED) != 0;
        bool toCentre = labs(ms->pt.x - g_cx) <= 2 && labs(ms->pt.y - g_cy) <= 2 && (labs(ddx) > 2 || labs(ddy) > 2);
        if (!injected && !toCentre) { InterlockedExchangeAdd(&g_mdx, ddx); InterlockedExchangeAdd(&g_mdy, ddy); }
    }
    return CallNextHookEx(NULL, code, w, l);
}
static DWORD WINAPI MouseThread(LPVOID)
{
    HHOOK hk = SetWindowsHookExA(WH_MOUSE_LL, MouseLL, g_self, 0);
    Log("mouse: low-level hook %s", hk ? "installed" : "FAILED");
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}

static bool Down(int vk) { return vk && (GetAsyncKeyState(vk) & 0x8000) != 0; }
static bool GameIsForeground()
{
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// mouse movement -> pointer inside the wheel -> virtual right stick
static void Steer(LONG mdx, LONG mdy)
{
    g_mvx += (float)mdx * g_sens;
    g_mvy += (float)(g_invertY ? mdy : -mdy) * g_sens;
    float m = sqrtf(g_mvx * g_mvx + g_mvy * g_mvy);
    if (m > g_ptrR) { g_mvx *= g_ptrR / m; g_mvy *= g_ptrR / m; m = g_ptrR; }
    float vx = 0.0f, vy = 0.0f;
    if (m >= g_mDead && m > 0.0f) {
        float ang = atan2f(g_mvy, g_mvx);
        if (g_bkDeg > 0.0f) {              // backlash: the chosen direction only follows the pointer once it is more than g_bkDeg away from it
            const float PI_ = 3.14159265f, h = g_bkDeg * PI_ / 180.0f;
            if (!g_bkHave) { g_bkAng = ang; g_bkHave = 1; }
            else {
                float d = ang - g_bkAng;
                while (d > PI_) d -= 2.0f * PI_;
                while (d < -PI_) d += 2.0f * PI_;
                if (d > h) g_bkAng = ang - h; else if (d < -h) g_bkAng = ang + h;
            }
            ang = g_bkAng;
        }
        vx = cosf(ang) * g_defl; vy = sinf(ang) * g_defl;
    } else g_bkHave = 0;
    if (m > g_maxPtr) g_maxPtr = m;
    if (NowMs() - g_lastStickCmd < 300.0) {                  // a real controller is in use: the game runs the stick functions itself, we only fill in our value (see the hook)
        g_ovX = vx; g_ovY = vy; g_ovActive = 1; g_directSteer = 0;
    } else {                                                 // no controller: write the stick values, then run the game's stick functions
        g_ovActive = 0; g_directSteer = 1;
        WriteStick(vx, vy);
        RunFullStickFrame();
    }
}

// ------------------------------------------------------------------ opening and closing
// The game's own commands do nothing unless the HUD is the last movie in the list. After a load, "LevelFadeIn" (the fade from black, about
// 2.5 seconds) lies on top of it, at the same time as the objective reminder. It takes no input, so then the HUD is called directly.
static bool HudCovered(char* top, int n) { return TopMovie(top, n) && _stricmp(top, "HUD") != 0; }
static bool OpenWheel(int wheel, int* found)
{
    char top[96]; bool direct = HudCovered(top, sizeof(top));
    if (direct) Log("  \"%s\" is on top of the HUD: calling the HUD directly", top);
    if (direct) return RunCmd(wheel == 1 ? L"CallHUDFunction OpenAbilityMenu" : L"CallHUDFunction OpenWeaponMenu", found);
    return RunCmd(wheel == 1 ? L"OpenAbilityMenu" : L"OpenWeaponMenu", found);
}
static void CloseWheel(int wheel)
{
    char top[96]; bool direct = HudCovered(top, sizeof(top));
    if (direct) Log("  \"%s\" is on top of the HUD: closing through the HUD directly", top);
    if (direct) RunCmd(wheel == 1 ? L"CallHUDFunction LBReleased" : L"CallHUDFunction RBReleased", 0);
    else RunCmd(wheel == 1 ? L"CloseAbilityMenu" : L"CloseWeaponMenu", 0);
}
static void Waiting(const char* why)          // log a reason once
{
    if (!strcmp(why, g_waitWhy)) return;
    strncpy(g_waitWhy, why, sizeof(g_waitWhy) - 1); g_waitWhy[sizeof(g_waitWhy) - 1] = 0;
    char ms[256]; MovieStack(ms, sizeof(ms));
    Log("wheel key held, waiting: %s [movies: %s]", why, ms);
}

// ------------------------------------------------------------------ the tick (game thread, once per frame)
static void Tick()
{
    double now = NowMs();
    if (now - g_lastTick < 2.0) return;          // at most once per ~2 ms
    g_lastTick = now;
    if (g_dead) return;

    bool fg = GameIsForeground();

    // InjectBioAmmo: one press = one command. Only while the world is running (not paused, no menu) or while one of our wheels is open.
    {
        LONG tn = g_tickN; if (tn != g_ibLastN) { g_ibLastN = tn; g_ibRunAt = now; }
        bool kd = g_ibKey && fg && Down(g_ibKey);
        if (kd && !g_ibWas && g_pc) {
            bool running = (g_velFn && (now - g_ibRunAt < 300.0)) || g_state != 0;
            if (running) { int r = 0; RunCmd(L"InjectBioAmmo", &r); Log("inject: key pressed, ran InjectBioAmmo -> %d", r); }
            else Log("inject: key pressed but the world is not running, ignored");
        }
        g_ibWas = kd;
    }

    LONG mdx = InterlockedExchange(&g_mdx, 0), mdy = InterlockedExchange(&g_mdy, 0);     // always drain the mouse

    bool ka = fg && Down(g_keyA), kw = fg && Down(g_keyW);
    bool edgeA = ka && !g_wasA, edgeW = kw && !g_wasW;
    g_wasA = ka; g_wasW = kw;
    if (fg) {
        HWND fw = GetForegroundWindow(); RECT rc;
        if (fw && GetWindowRect(fw, &rc)) { g_cx = (rc.left + rc.right) / 2; g_cy = (rc.top + rc.bottom) / 2; }
    }

    if (g_logOn) {                                       // log every change of the movie list and the input context
        static char last[400] = ""; char ms[256], cx[96], both[400];
        MovieStack(ms, sizeof(ms)); ActiveContext(cx, sizeof(cx));
        _snprintf(both, sizeof(both) - 1, "movies: %s, input context: %s", ms, cx); both[sizeof(both) - 1] = 0;
        if (strcmp(both, last)) { strcpy(last, both); Log("%s", both); }
    }

    if (g_state == 0) {
        if (!g_pend) {
            int want = edgeW ? 2 : (edgeA ? 1 : 0);
            if (!want) return;
            LoadConfig(false);                           // the ini is re-read every time a wheel opens
            g_pend = want; g_pendAt = now + (double)g_holdDelay; g_waitWhy[0] = 0;
        }
        // from here on the key counts as "wants the wheel" for as long as it is held
        if (!((g_pend == 1) ? ka : kw)) { g_pend = 0; return; }
        if (now < g_pendAt) return;                      // HoldDelayMs
        int want = g_pend;
        char ctx[96], why[128];
        if (!WheelAllowed(want, ctx, sizeof(ctx))) {
            _snprintf(why, sizeof(why) - 1, "the game does not allow it here (%s)", ctx); why[sizeof(why) - 1] = 0;
            Waiting(why);
            // in a menu: give up, the key has to be pressed again. Short moments without control: open as soon as they are over.
            if (_stricmp(ctx, "NullInput") && _stricmp(ctx, "MovementOnly") && _strnicmp(ctx, "OnlyMedHypo", 11) &&
                _stricmp(ctx, "EverythingExceptWeaponAndPlasmids")) g_pend = 0;
            return;
        }
        char top[96];
        if (HudCovered(top, sizeof(top)) && _stricmp(top, "LevelFadeIn")) {
            _snprintf(why, sizeof(why) - 1, "\"%s\" is on top of the HUD", top); why[sizeof(why) - 1] = 0;
            Waiting(why);
            return;
        }
        g_pend = 0;
        g_mvx = 0.0f; g_mvy = 0.0f; g_bkHave = 0; g_ovActive = 0;
        int found = 0;
        g_nPost = g_nBackup = g_nDirect = g_nPad = 0; g_maxPtr = 0.0f;
        bool opened = OpenWheel(want, &found);
        if (opened && !found) { Log("the game does not know the open command"); return; }
        if (opened) {
            g_state = want; g_tOpen = now;
            g_seenOpen = 0; g_tries = 1; g_retryAt = now + 250.0; g_prBuilt = 0; g_prNext = 0.0;
            Log("opened the %s wheel", want == 1 ? "plasmid" : "weapon");
        }
        return;
    }

    // a wheel is open because of us
    bool still = (g_state == 1) ? ka : kw;
    double t = now - g_tOpen;

    if (still) {
        char ctx[96]; int known = ActiveContext(ctx, sizeof(ctx));
        if (!g_seenOpen && known) {
            if (!_strnicmp(ctx, "RadialActive", 12)) { g_seenOpen = 1; Log("  the game opened it after %.0f ms (try %d)", t, g_tries); }
            else if (now >= g_retryAt && g_tries < 40) {       // the open command was ignored: ask again while the key is held (an open wheel ignores it)
                char c2[96];
                if (WheelAllowed(g_state, c2, sizeof(c2))) {
                    char ms[256]; MovieStack(ms, sizeof(ms));
                    g_tries++; g_retryAt = now + 250.0;
                    Log("  not open yet, asking again [input context: %s, movies: %s]", ctx, ms);
                    OpenWheel(g_state, 0);
                }
            }
        }
        if ((g_seenOpen || !known) && !g_prDead && now >= g_prNext) {   // the text fields only exist once the wheel is drawn, so repeat for a while
            if (!g_prBuilt) { g_prBuilt = 1; BuildPrompts(); }
            QueuePrompts();
            g_prNext = now + (t < 1500.0 ? 30.0 : 500.0);
        }
        if (t > g_steerDelay) Steer(mdx, mdy);
        return;
    }

    // key released: close (closing selects the highlighted slice), then centre the stick
    CloseWheel(g_state);
    CentreSticks();
    Log("closed the %s wheel after %.0f ms (frames %d, backup frames %d, our stick frames %d, controller stick calls %d, pointer reached %.2f, prompt fields %ld)",
        g_state == 1 ? "plasmid" : "weapon", t, g_nPost, g_nBackup, g_nDirect, g_nPad, (double)g_maxPtr, g_prHits);
    g_state = 0;
}

static void RunTick()
{
    if (g_inTick) return;
    g_inTick = 1;
    Tick();
    g_inTick = 0;
}

static void OnFrame(void* self)
{
    double now = NowMs();
    if (self != g_hud) {
        u32 cls = At(U(self), O_CLASS);                      // the address alone is not enough: after a load the new HUD can get the address of an old object
        if (self == g_notHud && cls == g_notHudClass) return;
        char nm[96]; NameOf(At(U(self), O_CLASS), nm, sizeof(nm));
        if (strncmp(nm, "ShockHUD", 8) != 0) { g_notHud = self; g_notHudClass = cls; return; }
        g_hud = self; g_pc = 0; g_learnAt = 0.0;
        Log("learned the HUD object %p", self);
    }
    g_postAt = now;
    if (!PcValid()) {                                        // a save or level was loaded: learn everything again, at most twice a second
        g_pc = 0; g_state = 0; g_pend = 0; g_ovActive = 0; g_directSteer = 0;
        InterlockedExchange(&g_mdx, 0); InterlockedExchange(&g_mdy, 0);
        if (now < g_learnAt) return;
        g_learnAt = now + 500.0;
        if (!Learn()) return;
    }
    g_nPost++;
    RunTick();
}

// ------------------------------------------------------------------ hooks
static void __cdecl C_PE(void* self, void* fn, void* parms)
{
    if (g_dead || !fn || (g_injecting && !g_logOn)) return;
    int c = Classify(fn);
    if (!c || (g_injecting && c != K_CTX)) return;                   // our own calls are ignored, only the resulting input context is logged
    switch (c) {
    case K_POST: OnFrame(self); break;
    case K_VEL: if (!g_velFn) Log("learned the world update function (%p): the inject key can be used", fn); g_velFn = fn; InterlockedIncrement(&g_tickN); break;
    case K_LX: case K_LY: case K_RX: case K_RY:                      // the game runs a stick function itself: put our value in just before it
        if (self != g_pc) break;
        g_lastStickCmd = NowMs();
        if (g_state != 0) g_nPad++;
        if (g_ovActive && g_state != 0) WriteStick(g_ovX, g_ovY);
        break;
    case K_PCTICK:                                                   // backup: if the HUD stops being drawn while a wheel is open, the key release must still be seen
        if (self == g_pc && g_state != 0 && NowMs() - g_postAt > 100.0 && PcValid()) { g_nBackup++; RunTick(); }
        break;
    case K_CTX:                                                      // which set of key binds is active (log only)
        if (g_logOn && self == g_pc && parms) {
            char nm[96]; NameText(At(U(parms), 0), At(U(parms), 4), nm, sizeof(nm));
            Log("input context: %s", nm);
        }
        break;
    }
}

// After pushad(32)+pushfd(4) the first argument is at [esp+40].
static __declspec(naked) void Hook_PE()
{
    __asm {
        pushad
        pushfd
        mov  eax, [esp + 40]     // UFunction*
        mov  edx, [esp + 44]     // parameter block
        push edx
        push eax
        push ecx                 // this
        call C_PE
        add  esp, 12
        popfd
        popad
        jmp  dword ptr [g_trPE]
    }
}

static bool InstallAt(DWORD addr, int len, DWORD hookFn, DWORD* trOut)
{
    BYTE* tr = (BYTE*)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return false;
    memcpy(tr, (const void*)addr, len);
    tr[len] = 0xE9;
    *(DWORD*)(tr + len + 1) = (addr + len) - (DWORD)(size_t)(tr + len + 5);
    *trOut = (DWORD)(size_t)tr;                  // set before patching so the hook can never see 0

    DWORD old = 0;
    if (!VirtualProtect((void*)addr, 16, PAGE_EXECUTE_READWRITE, &old)) return false;
    BYTE j[8]; memcpy(j, (const void*)addr, 8);  // written in one 8-byte step, so the game never runs a half-written jump
    j[0] = 0xE9; *(DWORD*)(j + 1) = hookFn - (addr + 5);
    for (int i = 5; i < len && i < 8; i++) j[i] = 0x90;
    LONGLONG nv; memcpy(&nv, j, 8);
    LONGLONG cur = *(volatile LONGLONG*)addr;
    InterlockedCompareExchange64((volatile LONGLONG*)addr, nv, cur);
    VirtualProtect((void*)addr, 16, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, 16);
    return true;
}

// find code by its bytes ("??" = any byte); it has to match in exactly one place
static u32 FindPattern(const char* what, u32 start, u32 size, const char* pat, bool report)
{
    BYTE v[160]; bool any[160]; int n = 0;
    for (const char* p = pat; *p && n < 160; ) {
        if (*p == ' ') { p++; continue; }
        any[n] = (*p == '?'); v[n] = any[n] ? 0 : (BYTE)strtoul(p, 0, 16); n++; p += 2;
    }
    u32 hit = 0; int hits = 0;
    __try {
        const BYTE* t = (const BYTE*)(size_t)start;
        for (u32 i = 0; i + n <= size; i++) {
            if (t[i] != v[0]) continue;
            int k = 1; while (k < n && (any[k] || t[i + k] == v[k])) k++;
            if (k == n) { if (!hits) hit = start + i; hits++; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { hits = -1; }
    if (hits != 1 && report) LogAlways("WheelMouseHD %s: %s was not recognised (%d matches). This game version is not supported, or another mod changed the same code.", WHEELMOUSE_VERSION, what, hits);
    return hits == 1 ? hit : 0;
}

// find a Flash class by the type name the compiler left in the exe; returns the start of its function table
static u32 FindClass(u32 base, IMAGE_NT_HEADERS* nt, const char* typeName)
{
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    int len = (int)strlen(typeName) + 1;
    u32 td = 0, col = 0, vt = 0;
    __try {
        for (int pass = 0; pass < 3; pass++)
            for (int i = 1; i < nt->FileHeader.NumberOfSections; i++) {          // section 0 is code
                if (memcmp(s[i].Name, ".rdata", 6) && memcmp(s[i].Name, ".data", 5)) continue;
                u32 a = base + s[i].VirtualAddress, e = a + s[i].Misc.VirtualSize;
                if (pass == 0) { for (; a + len <= e && !td; a += 4) if (*(const BYTE*)a == '.' && !memcmp((const void*)a, typeName, len)) td = a - 8; }
                else if (pass == 1 && td) { for (a += 12; a + 4 <= e && !col; a += 4) if (*(u32*)a == td && !*(u32*)(a - 12) && !*(u32*)(a - 8)) col = a - 12; }
                else if (pass == 2 && col) { for (; a + 8 <= e && !vt; a += 4) if (*(u32*)a == col) vt = a + 4; }
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) { vt = 0; }
    return vt;
}
static bool CodeIs(u32 fn, const BYTE* want, int n)          // follows jump stubs
{
    __try {
        for (int i = 0; i < 8 && *(const BYTE*)fn == 0xE9; i++) fn = fn + 5 + *(int*)(fn + 1);
        return memcmp((const void*)fn, want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void SetupPrompts(u32 base, IMAGE_NT_HEADERS* nt, u32 start, u32 size)
{
    u32 q  = FindPattern("the HUD call queue", start, size, "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 64 89 25 00 00 00 00 81 EC 30 01 00 00 53 56 57 8B 7D 08 83 BF 28 01 00 00 00 0F 84", false);
    u32 ex = FindPattern("the HUD call", start, size, "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 64 89 25 00 00 00 00 81 EC 10 01 00 00 53 56 8B 75 08 8B D9 83 7E 04 00 74 04 8B 06 EB 05", false);
    u32 bi = FindPattern("the key binds", start, size, "8B 45 E4 8B 97 ?? ?? 00 00 8D 0C 40 8B 44 8A 44 85 C0", false);
    u32 pa = FindPattern("the controller setting", start, size, "A1 ?? ?? ?? ?? C6 45 FC 01 8B 48 4C 8B 01 FF 90 20 01 00 00 85 C0 75", false);
    g_vtSprite = FindClass(base, nt, ".?AUsprite_instance@gameswf@@");
    g_vtText   = FindClass(base, nt, ".?AUedit_text_character@gameswf@@");
    static const BYTE GETNAME[] = { 0x8B, 0x81, 0x84, 0x00, 0x00, 0x00, 0x80, 0x78, 0x20, 0xFF };
    static const BYTE SETTEXT[] = { 0x55, 0x8B, 0xEC, 0x53, 0x8B, 0xD9, 0x80, 0xBB, 0xBC, 0x00, 0x00, 0x00, 0xFF };
    bool code = g_vtText && CodeIs(At(g_vtText, 0x120), GETNAME, sizeof(GETNAME)) && CodeIs(At(g_vtText, 0x124), SETTEXT, sizeof(SETTEXT));
    Log("prompts: queue %08x, call %08x, binds %08x, controller check %08x, sprite class %08x, text class %08x, text code %s", q, ex, bi, pa, g_vtSprite, g_vtText, code ? "ok" : "NOT as expected");
    if (!q || !ex || !bi || !pa || !g_vtSprite || !code) {
        LogAlways("WheelMouseHD %s: the PC prompts are off, this part of the game was not recognised. The wheels still work.", WHEELMOUSE_VERSION);
        return;
    }
    g_queueCall = q; g_padVar = At(pa, 1); g_offBinds = At(bi, 5) + 0x40;
    if (InstallAt(ex, 9, (DWORD)(size_t)Hook_Call, &g_trCall)) InterlockedExchange(&g_prDead, 0);
    Log("prompts: binds at Input +0x%x, hook: %s", g_offBinds, g_prDead ? "FAILED" : "ok");
}

static DWORD WINAPI Worker(LPVOID)
{
    LoadConfig(true);
    Log("==== WheelMouseHD %s started (pid %lu)", WHEELMOUSE_VERSION, GetCurrentProcessId());

    u32 base = U(GetModuleHandleA(NULL));
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(size_t)(base + ((IMAGE_DOS_HEADER*)(size_t)base)->e_lfanew);
    u32 start = base + nt->OptionalHeader.BaseOfCode, size = nt->OptionalHeader.SizeOfCode & ~0xFFFu;
    Log("game exe at %08x, build stamp %08x", base, (u32)nt->FileHeader.TimeDateStamp);

    u32 pe = 0, cmd = 0, nm = 0, ob = 0;
    for (int i = 0; i < 30; i++) {                       // normally found at once; keep trying for a while in case a store wrapper unpacks the code late
        bool last = (i == 29);
        Sleep(1000);
        pe  = FindPattern("ProcessEvent", start, size, "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 64 89 25 00 00 00 00 83 EC 24 83 3D ?? ?? ?? ?? 00 53 56 57 8B F1 75 0D 83 3D ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? 8B 7D 08 83 EC 08 8B CC 8B 47 28", last);
        cmd = FindPattern("the command function", start, size, "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC FC 00 00 00 83 3D ?? ?? ?? ?? 00 53 56 8B D9 57 89 5D E4 75 0D", last);
        nm  = FindPattern("the name table", start, size, "8B 16 A1 ?? ?? ?? ?? 8B 76 04 8B 3C 90 A1 ?? ?? ?? ?? 83 C0 04 50 FF 15", last);
        ob  = FindPattern("the object list", start, size, "8B F0 8B 0D ?? ?? ?? ?? 8B C6 99 89 3C B1 89 47 04 8B 47 20 25 00 00 00 08 89 57 08", last);
        if (pe && cmd && nm && ob) break;
    }
    if (!(pe && cmd && nm && ob)) { LogAlways("The mod does nothing."); return 0; }
    g_names = At(nm, 3); g_objs = At(ob, 4); g_cmdFn = cmd;
    u32 cx = FindPattern("the input context", start, size, "39 BE ?? ?? 00 00 75 0C 39 96 ?? ?? 00 00 0F 84 ?? ?? ?? ?? 83 EC 08 89 BE", false);
    if (cx) g_offCtx = At(cx, 2);                        // optional: without it the mod still works, it just cannot tell when a menu is open
    bool ok = InstallAt(pe, 9, (DWORD)(size_t)Hook_PE, &g_trPE);
    Log("hook: %s", ok ? "ok" : "FAILED");
    if (!ok) { LogAlways("WheelMouseHD %s: the hook could not be installed. The mod does nothing.", WHEELMOUSE_VERSION); return 0; }
    SetupPrompts(base, nt, start, size);
    CreateThread(NULL, 0, MouseThread, NULL, 0, NULL);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
        InitializeCriticalSection(&g_cs); InitializeCriticalSection(&g_pcs);
        QueryPerformanceFrequency(&g_qf); QueryPerformanceCounter(&g_q0);
        char path[MAX_PATH]; GetModuleFileNameA(mod, path, MAX_PATH); path[MAX_PATH - 1] = 0;
        strcpy(g_dir, path);
        char* slash = strrchr(g_dir, '\\');
        if (slash) slash[1] = 0; else g_dir[0] = 0;
        strcpy(g_ini, path);                              // WheelMouseHD.ini = the .asi's own name with .ini
        char* dot = strrchr(g_ini, '.'); char* sl2 = strrchr(g_ini, '\\');
        if (dot && (!sl2 || dot > sl2)) strcpy(dot, ".ini"); else strcat(g_ini, ".ini");
        _snprintf(g_logPath, MAX_PATH, "%sWheelMouseHD.log", g_dir); g_logPath[MAX_PATH - 1] = 0;
        CreateThread(NULL, 0, Worker, NULL, 0, NULL);
    }
    return TRUE;
}
