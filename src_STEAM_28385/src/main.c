/*
  Overtime - engine extension for Singleplayer Butcher's Circus (Darkest Dungeon, Steam build).

  Installed as winmm.dll next to Darkest.exe. Windows loads it instead of the system winmm for
  Darkest.exe only (the exe's own folder is searched first); every winmm function is forwarded to the
  real System32\winmm.dll. At start-up it patches the game in memory; the exe on disk is never changed.
  To uninstall, delete winmm.dll (and overtime.ini / overtime.log).
*/
#include "overtime.h"
#include "winmm_exports.h"

typedef struct { const char *name; PatchResult (*install)(void); } Feature;

static const Feature FEATURES[] = {
    { "Last Hero for the last circus enemy",              last_hero_install },
    { "Prestige shop in the Nomad Wagon",                 shop_install },
    { "Prestige price icon",                              shop_icons_install },
    { "Prestige shop bracket cards",                      shop_cards_install },
    { "Hero-style death's door for circus enemies",       deaths_door_install },
    { "Skill damage for weaponless hero-mode enemies",    skill_damage_install },
    { "Monster crit sounds for circus enemies",           crit_sound_install },
    { "No quest-end quirks or diseases after the circus", quest_end_roll_install },
    { "No new week after the circus",                     week_skip_install },
    { "No bank interest after the circus",                interest_install },
    { "Circus quests skip the provision screen",          provision_skip_install },
    { "Circus win popup plays a crowd clap",              raid_end_clap_install },
    { "Circus results music",                             raid_end_music_install },
    { "Circus coin toss at battle start",                 coin_toss_install },
    { "Hero crowd cheers in the circus",                  hero_cheer_install },
    { "Ringmaster trinkets return after a party wipe",    trinket_return_install },
    { "Banner Designer in town",                          town_menu_install },
};
#define FEATURE_COUNT ((int)(sizeof(FEATURES) / sizeof(FEATURES[0])))

/* Returns 1 when everything was applied, 2 when everything was already present, 0 if anything failed. */
static int overtime_install(BYTE *game_base)
{
    g_game = game_base;
    for (int i = 0; i < 5; i++) circus_quest_hashes[i] = id_hash(CIRCUS_QUESTS[i]);
    int applied = 0, present = 0, failed = 0;
    for (int i = 0; i < FEATURE_COUNT; i++) {
        PatchResult r = FEATURES[i].install();
        if (r == PATCH_APPLIED) applied++;
        else if (r == PATCH_PRESENT) present++;
        else failed++;
        log_printf("  %s %s", r == PATCH_APPLIED ? "[ok]    " : r == PATCH_PRESENT ? "[loaded]" : "[FAILED]", FEATURES[i].name);
    }
    if (failed) log_printf("%d feature(s) not installed: unexpected game code. Is this the Steam Darkest.exe (SHA256 F9D914CA...7E0D12)?", failed);
    return failed ? 0 : (applied ? 1 : 2);
}

static int host_is_darkest(void)
{
    WCHAR path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    const WCHAR *want = L"darkest.exe";
    if (n < 11 || n >= MAX_PATH) return 0;
    const WCHAR *tail = path + n - 11;
    if (n > 11 && tail[-1] != L'\\') return 0;
    for (int i = 0; i < 11; i++) {
        WCHAR c = tail[i];
        if (c >= L'A' && c <= L'Z') c = (WCHAR)(c + 32);
        if (c != want[i]) return 0;
    }
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        if (host_is_darkest()) {
            log_reset("Overtime " OVERTIME_VERSION " - Singleplayer Butcher's Circus engine extension");
            overtime_install((BYTE *)GetModuleHandleW(NULL));
        }
    }
    return TRUE;
}

/* ---- offline self-test interface (tests/selftest.c): only in the test build (build\test\winmm.dll,
   compiled with OVERTIME_SELFTEST); the release DLL has no extra export ---- */
#ifdef OVERTIME_SELFTEST

typedef struct {
    int   version;
    int   (*install)(BYTE *game_base);
    int   (*last_hero_tray_hook)(BYTE *actor);
    void  (*shop_hooks)(void **out, int *count);
    void *skill_damage_hook;
    void *crit_sound_stub, *week_skip_stub, *interest_stub;
    volatile LONG *week_skip_count;
} OvertimeTestApi;

__declspec(dllexport) const OvertimeTestApi *OvertimeTestInterface(void)
{
    static OvertimeTestApi api;
    api.version = 1;
    api.install = overtime_install;
    api.last_hero_tray_hook = last_hero_tray_hook;
    api.shop_hooks = shop_hook_list;
    api.skill_damage_hook = skill_damage_hook();
    api.crit_sound_stub = (void *)crit_sound_stub;
    api.week_skip_stub = (void *)week_skip_stub;
    api.interest_stub = (void *)interest_stub;
    api.week_skip_count = &week_skip_count;
    return &api;
}
#endif
