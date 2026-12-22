/*
  Offline self-test for the Overtime DLL. Nothing is launched: the ORIGINAL Darkest.exe is mapped as an
  image, the DLL installs its patches into that mapping, and every patch site is checked. The hooks and
  stubs are then run on fake game objects.

  usage: selftest <winmm.dll> <Darkest.exe>      prints RESULT: ALL OK on success
*/
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int   version;
    int   (*install)(BYTE *game_base);
    int   (*last_hero_tray_hook)(BYTE *actor);
    void  (*shop_hooks)(void **out, int *count);
    void *skill_damage_hook;
    void *crit_sound_stub, *week_skip_stub, *interest_stub;
    volatile LONG *week_skip_count;
} OvertimeTestApi;

static int g_fails;
static BYTE *g_base;

static void check(int ok, const char *what)
{
    printf("%-58s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) g_fails++;
}

static BYTE *rel(BYTE *insn, int len) { return insn + len + *(INT32 *)(insn + len - 4); }
static int far_jump(BYTE *cave) { return cave[0] == 0xFF && cave[1] == 0x25 && *(INT32 *)(cave + 2) == 0; }
static int far_jump_to(BYTE *cave, void *target) { return far_jump(cave) && *(void **)(cave + 6) == target; }
static int call_to(DWORD site, DWORD cave) { BYTE *s = g_base + site; return s[0] == 0xE8 && rel(s, 5) == g_base + cave; }

static UINT32 hash(const char *s) { UINT32 h = 0; while (*s) h = h * 0x35 + (BYTE)*s++; return h; }

/* Executable buffer for small wrappers that call a stub with chosen registers. */
static BYTE *g_code;
static void *wrap(const BYTE *code, size_t len, size_t addr_at, void *stub)
{
    memcpy(g_code, code, len);
    memcpy(g_code + addr_at, &stub, 8);
    return g_code;
}

static BYTE g_class[0x1600];
static void *fake_class_fn(void *self) { (void)self; return g_class; }

int wmain(int argc, wchar_t **argv)
{
    if (argc < 3) { printf("usage: selftest <winmm.dll> <Darkest.exe>\n"); return 2; }
    g_code = (BYTE *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_code) return 1;

    HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) { printf("FAIL: cannot load %ls (%lu)\n", argv[1], GetLastError()); return 1; }
    typedef const OvertimeTestApi *(*ApiFn)(void);
    ApiFn get_api = (ApiFn)GetProcAddress(dll, "OvertimeTestInterface");
    DWORD (WINAPI *time_fn)(void) = (DWORD (WINAPI *)(void))GetProcAddress(dll, "timeGetTime");
    if (!get_api || !time_fn) { printf("FAIL: missing exports\n"); return 1; }
    const OvertimeTestApi *api = get_api();

    /* winmm forwarding */
    {
        DWORD a = time_fn(); Sleep(20); DWORD b = time_fn();
        HMODULE owner = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)time_fn, &owner);
        check(b - a >= 10 && b - a < 1000 && owner && owner != dll, "winmm calls reach the system winmm.dll");
    }

    HMODULE img = LoadLibraryExW(argv[2], NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!img) { printf("FAIL: cannot map %ls (%lu)\n", argv[2], GetLastError()); return 1; }
    g_base = (BYTE *)img;

    /* shop slots must be original before the install */
    void *shop[64]; int shop_count = 0;
    api->shop_hooks(shop, &shop_count);
    int original = 0;
    for (int i = 0; i < shop_count; i++) if (*(BYTE **)(g_base + (DWORD)(ULONG_PTR)shop[3 * i]) == g_base + (DWORD)(ULONG_PTR)shop[3 * i + 1]) original++;
    check(shop_count == 12 && original == 12, "prestige shop vtable slots are original");

    /* provision skip: quest-select close callback and forward-button label */
    static const DWORD prov_slot[2] = { 0xEA2BD8, 0xEA2630 }, prov_fn[2] = { 0x6D90E0, 0x6D3570 };
    check(*(BYTE **)(g_base + prov_slot[0]) == g_base + prov_fn[0] && *(BYTE **)(g_base + prov_slot[1]) == g_base + prov_fn[1],
          "provision skip vtable slots are original");

    check(*(BYTE **)(g_base + 0xE70770) == g_base + 0x4C9210, "monster class destructor slot is original");

    /* raid end: popup jingle, results music */
    {
        int end_original = call_to(0x73FDB3, 0x2311E0);
        check(end_original && call_to(0x3D0E37, 0x788D10) && call_to(0x7890CD, 0x3F0D40) && call_to(0x7890F1, 0x3F0D40)
              && call_to(0x789105, 0x3F0D40), "raid end calls are original");
    }

    /* coin toss: battle torch update call and result animation lambda */
    check(call_to(0x75753E, 0x752240) && *(BYTE **)(g_base + 0xEB2660) == g_base + 0x7713D0
          && call_to(0x3D50E1, 0x753070), "coin toss calls and slots are original");
    /* hero cheer: crit sound call + tail jump, actor death slot */
    check(call_to(0x5ACECB, 0x5A9EF0) && g_base[0x5B4D0B] == 0xE9 && rel(g_base + 0x5B4D0B, 5) == g_base + 0x5A9EF0
          && *(BYTE **)(g_base + 0xEB1A80) == g_base + 0x770050
          && call_to(0x74D72C, 0x7686F0) && call_to(0x5AB558, 0x5B09E0) && call_to(0x5B09B2, 0x5B09E0), "hero cheer call, jump and slot are original");
    check(call_to(0x5481D0, 0x55A630), "trinket return call is original");
    check(call_to(0x60347D, 0x56E540), "crow trinket check call is original");
    {
        static const BYTE icon_cmp[9] = { 0x80, 0x3D, 0x48, 0x24, 0x36, 0x02, 0x00, 0x74, 0x71 };
        check(!memcmp(g_base + 0x6E4E7B, icon_cmp, 9) && g_base[0x6E0B00] == 0xC3 && g_base[0x6E0B01] == 0xCC,
              "last hero icon check is original, its cave is free");
    }

    /* town banner: vtable slots { slot, original function } and redirected calls */
    static const DWORD BANNER_SLOTS[5][2] = {
        { 0xEA25E8, 0x6CD840 },   /* TownDisplay::CreatePanels */
        { 0xE57340, 0x6600F0 },   /* EmptyBuildingDisplay draw */
        { 0xE980E0, 0x65E2D0 },   /* Buildings world sprite draw */
        { 0xE98100, 0x65D130 },   /* Buildings town "!" wanted */
        { 0xE77D18, 0x514D40 },   /* HeroDataAchievement heart attack event (unlock trackers) */
    };
    {
        int banner_original = 0;
        for (int i = 0; i < 5; i++) banner_original += *(BYTE **)(g_base + BANNER_SLOTS[i][0]) == g_base + BANNER_SLOTS[i][1];
        check(banner_original == 5, "banner vtable slots are original");
    }
    {   /* QuestCompleteAchievement (0x51B990) reads a hero's raid kills at hero+0x12FC, as banner_circus_results does */
        static const BYTE kills_disp[4] = { 0xFC, 0x12, 0x00, 0x00 };
        int found = 0;
        for (int i = 0; i < 0x600 && !found; i++) found = !memcmp(g_base + 0x51B990 + i, kills_disp, 4);
        check(found, "banner: hero raid kill field (0x12FC) used by the quest-complete achievement");
    }
    check(call_to(0x3DF77D, 0x3F7570) && call_to(0x6D6E4E, 0x65D6D0) && call_to(0x6D260A, 0x62F170) && call_to(0x6D6AEC, 0x276A30),
          "town menu calls are original");
    check(call_to(0x3C7280, 0x3E47B0), "campaign unload call is original");
    {
        static const BYTE open_sd[8] = { 0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41 }, close_sd[8] = { 0x48, 0x89, 0x7C, 0x24, 0x10, 0x55, 0x48, 0x8D },
                          open_rd[8] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57 };
        check(!memcmp(g_base + 0x293E90, open_sd, 8) && !memcmp(g_base + 0x294220, close_sd, 8) && !memcmp(g_base + 0x295050, open_rd, 8),
              "town menu: save file functions found");
    }
    {   /* push rbx; sub rsp,0x40; xorps; lea r9,[0x142A731E0] (language tables) */
        static const BYTE loc[16] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x0F, 0x57, 0xC0, 0x4C, 0x8D, 0x0D, 0x90, 0x13, 0x64, 0x02 };
        check(!memcmp(g_base + 0x431E40, loc, 16), "string lookup function found");
    }

    int r1 = api->install(g_base), r2 = api->install(g_base);
    check(r1 == 1, "install applies every patch");
    check(r2 == 2, "second install finds every patch present");

    /* Last Hero */
    {
        BYTE *cmp = g_base + 0x6E4E7B, *site = g_base + 0x6EDF66, *glue = g_base + 0x6ED501, *far_ = g_base + 0x6F1661;
        check(call_to(0x6E4E7B, 0x6E0B01) && cmp[5] == 0x66 && cmp[6] == 0x90 && cmp[7] == 0x74 && cmp[8] == 0x71
              && far_jump(g_base + 0x6E0B01), "last hero: icon load check goes to the stub (jz kept)");
        check(site[0] == 0x48 && site[1] == 0x8B && site[2] == 0xCE && site[3] == 0xE9 && rel(site + 3, 5) == glue
              && glue[0] == 0xE8 && rel(glue, 5) == far_ && glue[5] == 0x8B && glue[6] == 0xF8
              && glue[7] == 0xE9 && rel(glue + 7, 5) == g_base + 0x6ED78D
              && far_jump_to(far_, (void *)api->last_hero_tray_hook), "last hero: tray check goes to the hook");

        static void *vtable[16];
        static BYTE actor[0x2000];
        static void *buffs[2];
        for (int i = 0; i < 16; i++) vtable[i] = (void *)fake_class_fn;
        *(void ***)actor = vtable;
        memcpy(g_class + 0x48, "fake_monster", sizeof("fake_monster"));
        actor[0x1308] = 0; int h1 = api->last_hero_tray_hook(actor);
        actor[0x1308] = 1; int h2 = api->last_hero_tray_hook(actor);
        *(void **)(g_class + 0x2C8) = &buffs[0]; *(void **)(g_class + 0x2D0) = &buffs[1];
        actor[0x1308] = 0; int h3 = api->last_hero_tray_hook(actor);   /* no raid running: just the flag */
        check(h1 == 0 && h2 == 1 && h3 == 0, "last hero: hook returns the flag outside a fight");
    }

    /* prestige shop */
    {
        int hooked = 0;
        for (int i = 0; i < shop_count; i++) if (*(void **)(g_base + (DWORD)(ULONG_PTR)shop[3 * i]) == shop[3 * i + 2]) hooked++;
        check(hooked == 12, "prestige shop: 12 vtable slots hooked");
        check(call_to(0x3D2111, 0x3C54D1) && far_jump(g_base + 0x3C54D1), "prestige shop: icon loader call redirected");
        check(call_to(0x7DBD4D, 0x7D5FB0) && far_jump(g_base + 0x7D5FB0), "prestige shop: grid item call redirected (bracket cards)");
    }

    /* death's door */
    {
        check(call_to(0x5EC8C0, 0x3ABEC1) && call_to(0x5EFD86, 0x3ABEC1) && far_jump(g_base + 0x3ABEC1),
              "death's door: both monster init calls redirected");
        {
            HMODULE owner = NULL;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               *(LPCWSTR *)(g_base + 0xE70770), &owner);
            check(owner == dll, "death's door: monster class destructor hooked");
        }
        check(*(void **)(g_base + 0xE88350) == api->skill_damage_hook, "death's door: skill damage slot hooked");
        BYTE *p1 = g_base + 0x5A9F8A, *p2 = g_base + 0x5AA045;
        check(call_to(0x5A9F8A, 0x5E7E70) && call_to(0x5AA045, 0x5E7E70) && p1[5] == 0x66 && p1[6] == 0x90
              && p1[7] == 0x75 && p2[7] == 0x74 && far_jump_to(g_base + 0x5E7E70, api->crit_sound_stub),
              "death's door: crit sound checks redirected");

        /* mov rax,rcx ; call [stub] ; setnz al ; movzx eax,al ; ret   -> 1 = hero mode */
        static const BYTE code[] = { 0x48, 0x89, 0xC8, 0xFF, 0x15, 0x02, 0, 0, 0, 0xEB, 0x08, 0,0,0,0,0,0,0,0,
                                     0x0F, 0x95, 0xC0, 0x0F, 0xB6, 0xC0, 0xC3 };
        int (*run)(BYTE *) = (int (*)(BYTE *))wrap(code, sizeof(code), 11, api->crit_sound_stub);
        static BYTE act[0x1500], cls[0xC00];
        int c1, c2, c3, c4;
        act[0x1306] = 0; *(BYTE **)(act + 0x1468) = cls; c1 = run(act);          /* normal monster */
        act[0x1306] = 1; *(void **)(cls + 0xBC0) = NULL; c2 = run(act);           /* circus enemy */
        *(void **)(cls + 0xBC0) = cls; c3 = run(act);                             /* arena opponent */
        *(BYTE **)(act + 0x1468) = NULL; c4 = run(act);                           /* no class */
        check(!c1 && !c2 && c3 == 1 && c4 == 1, "death's door: crit stub answers 0 0 1 1");
    }

    /* quest rules */
    {
        check(call_to(0x3CC58B, 0x3B1301) && far_jump(g_base + 0x3B1301), "quests: quest-end roll redirected");
        BYTE *w = g_base + 0x3D559D, *n = g_base + 0x5537FB;
        check(call_to(0x3D559D, 0x3E3591) && w[5] == 0x66 && w[6] == 0x90 && w[7] == 0xC6
              && far_jump_to(g_base + 0x3E3591, api->week_skip_stub), "quests: week argument redirected");
        check(call_to(0x5537FB, 0x3E4212) && n[5] == 0x66 && n[6] == 0x90 && n[7] == 0x0F
              && far_jump_to(g_base + 0x3E4212, api->interest_stub), "quests: bank interest check redirected");

        static BYTE res[0x400];
#define QUEST(s) (*(UINT32 *)(res + 0x40) = hash(s))
        /* mov rax,rcx ; mov ecx,0x5555 ; push rdx ; mov edx,0x77 ; call [stub] ; cmp edx,0x77 ; pop rdx ;
           jne bad ; mov eax,ecx ; ret ; bad: mov eax,-1 ; ret      (also checks that rdx is kept) */
        static const BYTE week[] = { 0x48, 0x89, 0xC8, 0xB9, 0x55, 0x55, 0, 0, 0x52, 0xBA, 0x77, 0, 0, 0,
                                     0xFF, 0x15, 0x02, 0, 0, 0, 0xEB, 0x08, 0,0,0,0,0,0,0,0,
                                     0x83, 0xFA, 0x77, 0x5A, 0x75, 0x03, 0x89, 0xC8, 0xC3, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3 };
        int (*run)(BYTE *) = (int (*)(BYTE *))wrap(week, sizeof(week), 22, api->week_skip_stub);
        LONG skips = *api->week_skip_count;
        int w1, w2, w3, w4, w5;
        res[0x2F1] = 0; res[0x104] = 1; QUEST("plot_circusnovice_dungeon"); w1 = run(res);   /* no week anyway */
        res[0x2F1] = 1; res[0x104] = 0; w2 = run(res);                                        /* normal quest */
        res[0x104] = 1; QUEST("plot_crimson_court_1"); w3 = run(res);                         /* other plot quest */
        QUEST("plot_circusnovice_dungeon"); w4 = run(res);
        QUEST("plot_circusringmaster_dungeon"); w5 = run(res);
        check(!w1 && w2 == 1 && w3 == 1 && !w4 && !w5 && *api->week_skip_count - skips == 2,
              "quests: week stub answers 0 1 1 0 0 and counts 2 skips");

        /* mov rdx,rcx ; mov eax,0x77 ; call [stub] ; setz cl ; cmp eax,0x77 ; jne bad ; movzx eax,cl ; ret ;
           bad: mov eax,-1 ; ret      (1 = no interest; also checks that rax is kept) */
        static const BYTE interest[] = { 0x48, 0x89, 0xCA, 0xB8, 0x77, 0, 0, 0, 0xFF, 0x15, 0x02, 0, 0, 0, 0xEB, 0x08,
                                         0,0,0,0,0,0,0,0, 0x0F, 0x94, 0xC1, 0x83, 0xF8, 0x77, 0x75, 0x04, 0x0F, 0xB6, 0xC1,
                                         0xC3, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3 };
        run = (int (*)(BYTE *))wrap(interest, sizeof(interest), 16, api->interest_stub);
        int i1, i2, i3, i4, i5;
        res[0x2F1] = 0; res[0x104] = 1; QUEST("plot_circusnovice_dungeon"); i1 = run(res);
        res[0x2F1] = 1; res[0x104] = 0; i2 = run(res);
        res[0x104] = 1; QUEST("plot_crimson_court_1"); i3 = run(res);
        QUEST("plot_circusveteran_dungeon"); i4 = run(res);
        QUEST("plot_circuschampion_dungeon"); i5 = run(res);
        check(i1 == 1 && !i2 && !i3 && i4 == 1 && i5 == 1, "quests: interest stub answers 1 0 0 1 1");
    }

    /* provision skip */
    {
        HMODULE owner0 = NULL, owner1 = NULL;
        DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        GetModuleHandleExW(flags, *(LPCWSTR *)(g_base + prov_slot[0]), &owner0);
        GetModuleHandleExW(flags, *(LPCWSTR *)(g_base + prov_slot[1]), &owner1);
        check(owner0 == dll && owner1 == dll, "provision skip: 2 vtable slots hooked");
    }

    /* raid end */
    {
        check(call_to(0x5481D0, 0x540B52) && far_jump(g_base + 0x540B52), "trinket return: town visit restore call redirected");
        check(call_to(0x60347D, 0x541132) && far_jump(g_base + 0x541132), "trinket return: crow check call redirected");
        check(call_to(0x73FDB3, 0x4F89F0) && far_jump(g_base + 0x4F89F0), "raid end: popup jingle call redirected");
        check(call_to(0x3D0E37, 0x7C9210) && far_jump(g_base + 0x7C9210), "raid end: results call redirected");
        check(call_to(0x7890CD, 0x86B880) && call_to(0x7890F1, 0x86B880) && call_to(0x789105, 0x86B880)
              && far_jump(g_base + 0x86B880), "raid end: 3 results music calls redirected");
    }

    /* coin toss */
    {
        HMODULE owner = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           *(LPCWSTR *)(g_base + 0xEB2660), &owner);
        check(call_to(0x75753E, 0x3A1900) && far_jump(g_base + 0x3A1900) && owner == dll,
              "coin toss: torch update call redirected, lambda hooked");
        check(call_to(0x3D50E1, 0x503190) && far_jump(g_base + 0x503190), "coin toss: raid display init redirected");
    }

    /* hero cheer */
    {
        HMODULE owner = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           *(LPCWSTR *)(g_base + 0xEB1A80), &owner);
        check(call_to(0x5ACECB, 0x5AD6C1) && g_base[0x5B4D0B] == 0xE9 && rel(g_base + 0x5B4D0B, 5) == g_base + 0x5AD6C1
              && far_jump(g_base + 0x5AD6C1) && owner == dll
              && call_to(0x74D72C, 0x5A8E01) && far_jump(g_base + 0x5A8E01)
              && call_to(0x5AB558, 0x5A7031) && call_to(0x5B09B2, 0x5A7031) && far_jump(g_base + 0x5A7031), "hero cheer: crit, heal, popup and death hooks in place");
    }

    /* town banner building */
    check(call_to(0x3DF77D, 0x3E6D21) && far_jump(g_base + 0x3E6D21), "town menu: building registry call redirected");
    check(call_to(0x3C7280, 0x3C1202) && far_jump(g_base + 0x3C1202), "town menu: campaign unload redirected");
    check(call_to(0x6D6E4E, 0x3E9FE1) && far_jump(g_base + 0x3E9FE1), "town menu: building name draw redirected");
    check(call_to(0x6D260A, 0x6D3341) && far_jump(g_base + 0x6D3341), "town menu: nameplate draw redirected");
    check(call_to(0x6D6AEC, 0x6D4FB1) && far_jump(g_base + 0x6D4FB1), "town menu: hover button redirected");
    {
        int hooked = 0;
        for (int i = 0; i < 5; i++) {
            HMODULE owner = NULL;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               *(LPCWSTR *)(g_base + BANNER_SLOTS[i][0]), &owner);
            hooked += owner == dll;
        }
        check(hooked == 5, "town menu: 5 vtable slots hooked");
    }

    printf(g_fails ? "RESULT: %d FAILURE(S)\n" : "RESULT: ALL OK\n", g_fails);
    return g_fails ? 1 : 0;
}
