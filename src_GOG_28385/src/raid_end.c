/*
  Raid end for circus quests ([raid_end] in overtime.ini).

  1. Crowd clap. UpdateQuestPresentationState (0x73FA90) plays /general/party/quest_goal_complete when
     the quest is complete, before the return-to-town popup (call 0x73FDB3, skipped by the game only in
     arena_mp). For circus quests that call plays a crowd clap instead, picked by the quest:
     novice/apprentice = clap_small, veteran/champion = clap_medium, ringmaster = clap_large.

  2. Results music. SetRaidFinishResults (0x788D10, called once at 0x3D0E37) starts the music: the arena
     asks the music system (0x3F0D40) for track type 1 with an event name, other raids for track types
     5/6/7 (call sites 0x7890CD, 0x7890F1, 0x789105). For circus results those calls play
     [raid_end] music instead, the way the arena does.

  Raid finish results start with a copy of the quest (+0x00 quest id).
*/
#include "overtime.h"

#define RVA_JINGLE_CALL        0x73FDB3
#define RVA_CAVE_JINGLE        0x4F89F0

#define RVA_SET_RESULTS_CALL   0x3D0E37
#define RVA_FN_SET_RESULTS     0x788D10
#define RVA_CAVE_SET_RESULTS   0x7C9210
#define RVA_FN_MUSIC_PLAY      0x3F0D40
#define RVA_CAVE_MUSIC         0x86B880
#define RVA_FN_NAMES_PUSH      0x239830   /* (vector<char[0x40]> *, const char *) */
#define RVA_FN_NAMES_FREE      0x2344E0

static char g_clap[3][0x80];      /* small, medium, large */
static char g_music[0x40];

static int g_results_circus;      /* set while SetRaidFinishResults runs */

static int is_circus_quest_id(const char *id) { return id && str_starts_with(id, "plot_circus"); }

/* ---- 1. crowd clap instead of the popup jingle ---- */

static const char *clap_for_quest(void)
{
    BYTE *raid = current_raid();
    const char *id = raid ? *(const char **)(raid + RAID_DUNGEON) : NULL;
    if (!is_circus_quest_id(id)) return NULL;
    id += 11;                                         /* after "plot_circus" */
    if (str_starts_with(id, "novice") || str_starts_with(id, "apprentice")) return g_clap[0];
    if (str_starts_with(id, "veteran") || str_starts_with(id, "champion"))  return g_clap[1];
    if (str_starts_with(id, "ringmaster")) return g_clap[2];
    return NULL;
}

static void hk_goal_jingle(const char *event, void *a, void *callback, void *b)
{
    const char *clap = clap_for_quest();
    if (clap && clap[0]) event = clap;
    ((void (*)(const char *, void *, void *, void *))GAME(RVA_FN_PLAY_SOUND))(event, a, callback, b);
}

/* ---- 2. results music ---- */

static void hk_set_results(BYTE *display, BYTE **results)
{
    g_results_circus = results && results[0] && is_circus_quest_id((const char *)results[0]);
    ((void (*)(BYTE *, BYTE **))GAME(RVA_FN_SET_RESULTS))(display, results);
    if (g_results_circus) banner_circus_results(results[0]);   /* banner unlock trackers: wins, hero kills */
    g_results_circus = 0;
}

static void hk_music_play(BYTE *music, int track, void *names, char flag)
{
    void (*play)(BYTE *, int, void *, char) = (void (*)(BYTE *, int, void *, char))GAME(RVA_FN_MUSIC_PLAY);
    if (!g_results_circus || !g_music[0]) { play(music, track, names, flag); return; }
    static char name[0x40];
    void *event[3] = { 0, 0, 0 };     /* std::vector<char[0x40]> */
    str_copy(name, g_music, sizeof(name));
    ((void (*)(void *, const char *))GAME(RVA_FN_NAMES_PUSH))(event, name);
    play(music, 1, event, 0);
    ((void (*)(void *))GAME(RVA_FN_NAMES_FREE))(event);
}

/* ---- install ---- */

PatchResult raid_end_clap_install(void)
{
    config_string("raid_end", "clap_small",  "/ui/crowd_clap_small", g_clap[0], sizeof(g_clap[0]));
    config_string("raid_end", "clap_medium", "/ui/crowd_clap_med",   g_clap[1], sizeof(g_clap[1]));
    config_string("raid_end", "clap_large",  "/ui/crowd_clap_lrg",   g_clap[2], sizeof(g_clap[2]));
    static const DWORD sites[1] = { RVA_JINGLE_CALL };
    return redirect_calls(sites, 1, RVA_FN_PLAY_SOUND, RVA_CAVE_JINGLE, (const void *)hk_goal_jingle);
}

PatchResult raid_end_music_install(void)
{
    config_string("raid_end", "music", "/music/circus_raidresult", g_music, sizeof(g_music));
    static const DWORD set_sites[1] = { RVA_SET_RESULTS_CALL };
    static const DWORD music_sites[3] = { 0x7890CD, 0x7890F1, 0x789105 };
    PatchResult a = redirect_calls(set_sites, 1, RVA_FN_SET_RESULTS, RVA_CAVE_SET_RESULTS, (const void *)hk_set_results);
    if (a == PATCH_FAILED) return a;
    PatchResult b = redirect_calls(music_sites, 3, RVA_FN_MUSIC_PLAY, RVA_CAVE_MUSIC, (const void *)hk_music_play);
    if (b == PATCH_FAILED) return b;
    return (a == PATCH_PRESENT && b == PATCH_PRESENT) ? PATCH_PRESENT : PATCH_APPLIED;
}
