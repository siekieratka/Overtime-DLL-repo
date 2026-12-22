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
    static const DWORD prov_slot[2] = { 0xEC3D58, 0xEC3820 }, prov_fn[2] = { 0x6E7A70, 0x6E1F00 };
    check(*(BYTE **)(g_base + prov_slot[0]) == g_base + prov_fn[0] && *(BYTE **)(g_base + prov_slot[1]) == g_base + prov_fn[1],
          "provision skip vtable slots are original");

    check(*(BYTE **)(g_base + 0xE91908) == g_base + 0x4D81C0, "monster class destructor slot is original");

    /* raid end: popup jingle, results music */
    {
        int end_original = call_to(0x74E743, 0x2312D0);
        check(end_original && call_to(0x3DDD87, 0x7976A0) && call_to(0x797A5D, 0x3FE2D0) && call_to(0x797A81, 0x3FE2D0)
              && call_to(0x797A95, 0x3FE2D0), "raid end calls are original");
    }

    /* coin toss: battle torch update call and result animation lambda */
    check(call_to(0x765ECE, 0x760BD0) && *(BYTE **)(g_base + 0xED37B8) == g_base + 0x77FD60
          && call_to(0x3E2031, 0x761A00), "coin toss calls and slots are original");
    /* hero cheer: crit sound call + tail jump, actor death slot */
    check(call_to(0x5BB92B, 0x5B8950) && g_base[0x5C376B] == 0xE9 && rel(g_base + 0x5C376B, 5) == g_base + 0x5B8950
          && *(BYTE **)(g_base + 0xED2B68) == g_base + 0x77E9E0
          && call_to(0x75C0BC, 0x777080) && call_to(0x5B9FB8, 0x5BF440) && call_to(0x5BF412, 0x5BF440), "hero cheer call, jump and slot are original");
    check(call_to(0x557180, 0x5695E0), "trinket return call is original");
    check(call_to(0x611EDD, 0x57D4F0), "crow trinket check call is original");
    {
        static const BYTE icon_cmp[9] = { 0x80, 0x3D, 0xA8, 0x9C, 0x37, 0x02, 0x00, 0x74, 0x71 };
        check(!memcmp(g_base + 0x6F380B, icon_cmp, 9) && g_base[0x6EF490] == 0xC3 && g_base[0x6EF491] == 0xCC,
              "last hero icon check is original, its cave is free");
    }

    /* town banner: vtable slots { slot, original function } and redirected calls */
    static const DWORD BANNER_SLOTS[5][2] = {
        { 0xEC37D8, 0x6DC140 },   /* TownDisplay::CreatePanels */
        { 0xE782D0, 0x66E9F0 },   /* EmptyBuildingDisplay draw */
        { 0xEB9240, 0x66CBD0 },   /* Buildings world sprite draw */
        { 0xEB9260, 0x66BA30 },   /* Buildings town "!" wanted */
        { 0xE98E90, 0x523CF0 },   /* HeroDataAchievement heart attack event (unlock trackers) */
    };
    {
        int banner_original = 0;
        for (int i = 0; i < 5; i++) banner_original += *(BYTE **)(g_base + BANNER_SLOTS[i][0]) == g_base + BANNER_SLOTS[i][1];
        check(banner_original == 5, "banner vtable slots are original");
    }
    {   /* QuestCompleteAchievement (0x52A940) reads a hero's raid kills at hero+0x12FC, as banner_circus_results does */
        static const BYTE kills_disp[4] = { 0xFC, 0x12, 0x00, 0x00 };
        int found = 0;
        for (int i = 0; i < 0x600 && !found; i++) found = !memcmp(g_base + 0x52A940 + i, kills_disp, 4);
        check(found, "banner: hero raid kill field (0x12FC) used by the quest-complete achievement");
    }
    check(call_to(0x3EC6CD, 0x404B00) && call_to(0x6E57DE, 0x66BFD0) && call_to(0x6E0F9A, 0x63DA70) && call_to(0x6E547C, 0x276B20),
          "town menu calls are original");
    check(call_to(0x3D3B30, 0x3F1700), "campaign unload call is original");
    {
        static const BYTE open_sd[8] = { 0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41 }, close_sd[8] = { 0x48, 0x89, 0x7C, 0x24, 0x10, 0x55, 0x48, 0x8D },
                          open_rd[8] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57 };
        check(!memcmp(g_base + 0x293F80, open_sd, 8) && !memcmp(g_base + 0x294310, close_sd, 8) && !memcmp(g_base + 0x295140, open_rd, 8),
              "town menu: save file functions found");
    }
    {   /* push rbx; sub rsp,0x40; xorps; lea r9,[0x142A993D0] (language tables) */
        static const BYTE loc[16] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x0F, 0x57, 0xC0, 0x4C, 0x8D, 0x0D, 0xD0, 0x85, 0x65, 0x02 };
        check(!memcmp(g_base + 0x440DF0, loc, 16), "string lookup function found");
    }

    int r1 = api->install(g_base), r2 = api->install(g_base);
    check(r1 == 1, "install applies every patch");
    check(r2 == 2, "second install finds every patch present");

    /* Last Hero */
    {
        BYTE *cmp = g_base + 0x6F380B, *site = g_base + 0x6FC8F6, *glue = g_base + 0x6FBE91, *far_ = g_base + 0x6FFFF1;
        check(call_to(0x6F380B, 0x6EF491) && cmp[5] == 0x66 && cmp[6] == 0x90 && cmp[7] == 0x74 && cmp[8] == 0x71
              && far_jump(g_base + 0x6EF491), "last hero: icon load check goes to the stub (jz kept)");
        check(site[0] == 0x48 && site[1] == 0x8B && site[2] == 0xCE && site[3] == 0xE9 && rel(site + 3, 5) == glue
              && glue[0] == 0xE8 && rel(glue, 5) == far_ && glue[5] == 0x8B && glue[6] == 0xF8
              && glue[7] == 0xE9 && rel(glue + 7, 5) == g_base + 0x6FC11D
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
        check(call_to(0x3DF061, 0x3CC671) && far_jump(g_base + 0x3CC671), "prestige shop: icon loader call redirected");
        check(call_to(0x7EA6CD, 0x7E4930) && far_jump(g_base + 0x7E4930), "prestige shop: grid item call redirected (bracket cards)");
    }

    /* death's door */
    {
        check(call_to(0x5FB320, 0x3B8171) && call_to(0x5FE7E6, 0x3B8171) && far_jump(g_base + 0x3B8171),
              "death's door: both monster init calls redirected");
        {
            HMODULE owner = NULL;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               *(LPCWSTR *)(g_base + 0xE91908), &owner);
            check(owner == dll, "death's door: monster class destructor hooked");
        }
        check(*(void **)(g_base + 0xEA9508) == api->skill_damage_hook, "death's door: skill damage slot hooked");
        BYTE *p1 = g_base + 0x5B89EA, *p2 = g_base + 0x5B8AA5;
        check(call_to(0x5B89EA, 0x5F68D0) && call_to(0x5B8AA5, 0x5F68D0) && p1[5] == 0x66 && p1[6] == 0x90
              && p1[7] == 0x75 && p2[7] == 0x74 && far_jump_to(g_base + 0x5F68D0, api->crit_sound_stub),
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
        check(call_to(0x3D8FCB, 0x3BD651) && far_jump(g_base + 0x3BD651), "quests: quest-end roll redirected");
        BYTE *w = g_base + 0x3E24ED, *n = g_base + 0x5627AB;
        check(call_to(0x3E24ED, 0x3F04E1) && w[5] == 0x66 && w[6] == 0x90 && w[7] == 0xC6
              && far_jump_to(g_base + 0x3F04E1, api->week_skip_stub), "quests: week argument redirected");
        check(call_to(0x5627AB, 0x3F1162) && n[5] == 0x66 && n[6] == 0x90 && n[7] == 0x0F
              && far_jump_to(g_base + 0x3F1162, api->interest_stub), "quests: bank interest check redirected");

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
        check(call_to(0x557180, 0x540682) && far_jump(g_base + 0x540682), "trinket return: town visit restore call redirected");
        check(call_to(0x611EDD, 0x5426F2) && far_jump(g_base + 0x5426F2), "trinket return: crow check call redirected");
        check(call_to(0x74E743, 0x5079A0) && far_jump(g_base + 0x5079A0), "raid end: popup jingle call redirected");
        check(call_to(0x3DDD87, 0x7D7B90) && far_jump(g_base + 0x7D7B90), "raid end: results call redirected");
        check(call_to(0x797A5D, 0x87AB70) && call_to(0x797A81, 0x87AB70) && call_to(0x797A95, 0x87AB70)
              && far_jump(g_base + 0x87AB70), "raid end: 3 results music calls redirected");
    }

    /* coin toss */
    {
        HMODULE owner = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           *(LPCWSTR *)(g_base + 0xED37B8), &owner);
        check(call_to(0x765ECE, 0x3AD500) && far_jump(g_base + 0x3AD500) && owner == dll,
              "coin toss: torch update call redirected, lambda hooked");
        check(call_to(0x3E2031, 0x512140) && far_jump(g_base + 0x512140), "coin toss: raid display init redirected");
    }

    /* hero cheer */
    {
        HMODULE owner = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           *(LPCWSTR *)(g_base + 0xED2B68), &owner);
        check(call_to(0x5BB92B, 0x5BC121) && g_base[0x5C376B] == 0xE9 && rel(g_base + 0x5C376B, 5) == g_base + 0x5BC121
              && far_jump(g_base + 0x5BC121) && owner == dll
              && call_to(0x75C0BC, 0x5B7861) && far_jump(g_base + 0x5B7861)
              && call_to(0x5B9FB8, 0x5B5A91) && call_to(0x5BF412, 0x5B5A91) && far_jump(g_base + 0x5B5A91), "hero cheer: crit, heal, popup and death hooks in place");
    }

    /* town banner building */
    check(call_to(0x3EC6CD, 0x3F3C71) && far_jump(g_base + 0x3F3C71), "town menu: building registry call redirected");
    check(call_to(0x3D3B30, 0x3CDA12) && far_jump(g_base + 0x3CDA12), "town menu: campaign unload redirected");
    check(call_to(0x6E57DE, 0x3F7241) && far_jump(g_base + 0x3F7241), "town menu: building name draw redirected");
    check(call_to(0x6E0F9A, 0x6E1CD1) && far_jump(g_base + 0x6E1CD1), "town menu: nameplate draw redirected");
    check(call_to(0x6E547C, 0x6E3941) && far_jump(g_base + 0x6E3941), "town menu: hover button redirected");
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
