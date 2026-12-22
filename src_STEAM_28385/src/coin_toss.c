/*
  Circus coin toss at battle start ([coin_toss] in overtime.ini).

  Uses the game's own torch-settings transition (the Color of Madness light change), fed with circus data:
  - Every battle goes through bs_after_create_update_torch_settings (state 2; state 11 repeats it before
    each round), which calls RaidDisplay::UpdateTorchSettings (0x760BD0, call site 0x765ECE). If a torch
    setting with a transition_id is pending, that function plays the transition timescript (display
    +0x31D8) and the battle waits for it to finish.
  - Before that call, in a circus raid, the hook rolls 50/50 and calls Raid::SetTorchSettings (0x615D00)
    with the positive or negative circus torch setting in torch slot 2 (slot 3 is recalculated every round
    from the enemies), from mods\Overtime\scripts\circus.raid_settings.json. Those settings carry the buffs
    (hero_buff_list / monster_buff_list), the coin sprite (transition_sprite, animation = transition_id),
    the result sound and text (torch_settings_transition_announcement_result_<transition_id>).
  - For that one call the display's timescript is swapped for the circus one, so CoM keeps its own
    presentation.
  - The arena coin plays its flip sound in code, not from data, so the hook on the "show_result_animation"
    lambda (vtable slot 0xED37B8) plays it while a circus toss is running.
  - Battle music normally starts in the intro state, after the toss; the hook starts it before the toss.
  - The HUD (torch included) would show for the moment between the raid display being created and the
    toss. The raid display init (0x761A00, one call at 0x3E2031) is redirected: for a circus raid whose
    toss is still to come it sets the timescript layer HUD_alpha (global 0x10AA728) to 0. The toss
    timescript fades it back in; if a battle starts without a toss, the torch hook puts it back to 1.
  - The same display init hook tells the banner trackers that a circus raid starts (town_menu.c
    banner_circus_start), also with the coin toss off.
*/
#include "overtime.h"
#include <intrin.h>

#define RVA_TORCH_CALL         0x765ECE
#define RVA_FN_UPDATE_TORCH    0x760BD0
#define RVA_CAVE_TORCH         0x3AD500
#define RVA_FN_SET_TORCH       0x615D00   /* (raid, slot, id, force, play_transition) */
#define RVA_SLOT_RESULT_ANIM   0xED37B8   /* show_result_animation lambda, _Do_call */
#define RVA_FN_RESULT_ANIM     0x77FD60

#define RVA_FN_FILE_RESOLVE    0x2485E0   /* (fs, root, relative path, char out[0x200]) */
#define RVA_FN_LOAD_TIMESCRIPT 0x29EE30   /* (path) -> cached timescript */
#define RVA_FN_BATTLE_MUSIC    0x777BA0   /* RaidDisplay::PlayBattleMusic; does nothing if battle music already plays */

#define RVA_DISPLAY_INIT_CALL  0x3E2031
#define RVA_FN_DISPLAY_INIT    0x761A00
#define RVA_CAVE_DISPLAY_INIT  0x512140
#define RVA_LAYER_HUD_ALPHA    0x10AA728  /* timescript "layers" HUD_alpha, read by every HUD draw */

#define DISPLAY_TRANSITION_TS  0x31D8
#define RAID_TORCH_SLOTS       0x5CD0     /* 4 torch setting pointers; the highest set one is active */
#define RAID_TORCH_PENDING     0x5CF8
#define RAID_BATTLE_STATE      0x4B20     /* 2 = bs_after_create_update_torch_settings, 11 = the same before each round */
#define BATTLE_STATE_CREATED   2

static void (*o_result_anim)(BYTE *lambda);

static int g_enabled = 1, g_slot = 2;
static char g_positive[0x40], g_negative[0x40], g_script[0x100], g_flip_sound[0x80], g_dim_sound[0x80];
static void *g_timescript;
static int g_script_tried, g_flip_pending, g_hud_hidden;

static int toss_pending(BYTE *raid)
{
    return g_enabled && raid && raid_is_circus(raid) && !*(void **)(raid + RAID_TORCH_SLOTS + g_slot * 8);
}

static void hk_display_init(BYTE *display)
{
    ((void (*)(BYTE *))GAME(RVA_FN_DISPLAY_INIT))(display);
    if (raid_is_circus(current_raid())) banner_circus_start();
    if (toss_pending(current_raid())) { *(float *)GAME(RVA_LAYER_HUD_ALPHA) = 0.0f; g_hud_hidden = 1; }
}

static void *circus_timescript(void)
{
    if (g_script_tried) return g_timescript;
    g_script_tried = 1;
    if (!g_script[0]) return NULL;
    if (!game_file_exists(g_script)) {
        log_printf("Coin toss: %s not found, using the default transition", g_script);
        return NULL;
    }
    BYTE *fs = *(BYTE **)GAME(RVA_FILESYSTEM);
    static char full[0x400];
    ((void (*)(BYTE *, void *, const char *, char *))GAME(RVA_FN_FILE_RESOLVE))(fs, *(void **)(fs + 0x18), g_script, full);
    g_timescript = ((void *(*)(const char *))GAME(RVA_FN_LOAD_TIMESCRIPT))(full);
    return g_timescript;
}

static void hk_update_torch(BYTE *display)
{
    void (*update)(BYTE *) = (void (*)(BYTE *))GAME(RVA_FN_UPDATE_TORCH);
    BYTE *raid = current_raid();
    if (!toss_pending(raid) || *(int *)(raid + RAID_BATTLE_STATE) != BATTLE_STATE_CREATED
        || *(void **)(raid + RAID_TORCH_PENDING)) {
        if (g_hud_hidden) { g_hud_hidden = 0; *(float *)GAME(RVA_LAYER_HUD_ALPHA) = 1.0f; }
        update(display);
        return;
    }
    g_hud_hidden = 0;   /* the toss timescript fades the HUD back in */

    int positive = (int)((__rdtsc() >> 4) & 1);
    const char *id = positive ? g_positive : g_negative;
    ((void (*)(BYTE *, UINT32, const char *, char, char))GAME(RVA_FN_SET_TORCH))(raid, (UINT32)g_slot, id, 0, 1);
    if (!*(void **)(raid + RAID_TORCH_PENDING)) {
        log_printf("Coin toss: torch setting %s has no transition", id);
        *(float *)GAME(RVA_LAYER_HUD_ALPHA) = 1.0f;
        update(display);
        return;
    }

    void **ts = (void **)(display + DISPLAY_TRANSITION_TS), *saved = *ts, *mine = circus_timescript();
    if (mine) *ts = mine;
    g_flip_pending = 1;
    ((void (*)(BYTE *))GAME(RVA_FN_BATTLE_MUSIC))(display);   /* normally started by the intro, after the toss */
    play_sound(g_dim_sound);
    update(display);
    *ts = saved;
}

static void hk_result_anim(BYTE *lambda)
{
    o_result_anim(lambda);
    if (g_flip_pending) { g_flip_pending = 0; play_sound(g_flip_sound); }
}

static const VtableHook HOOKS[] = {
    { RVA_SLOT_RESULT_ANIM, RVA_FN_RESULT_ANIM, (void *)hk_result_anim, (void **)&o_result_anim },
};

PatchResult coin_toss_install(void)
{
    g_enabled = config_int("coin_toss", "enabled", 1) != 0;
    g_slot = config_int("coin_toss", "torch_slot", 2);
    if (g_slot < 1 || g_slot > 2) g_slot = 2;   /* 0 = base torch, 3 = monsters' torch (reset every round) */
    config_string("coin_toss", "positive", "circus_coin_heads", g_positive, sizeof(g_positive));
    config_string("coin_toss", "negative", "circus_coin_tails", g_negative, sizeof(g_negative));
    config_string("coin_toss", "timescript", "scripts/timescript/circus_coin_toss.times", g_script, sizeof(g_script));
    config_string("coin_toss", "flip_sound", "/ui/coinflip_flip", g_flip_sound, sizeof(g_flip_sound));
    config_string("coin_toss", "dim_sound", "/ui/coinflip_lightsdim", g_dim_sound, sizeof(g_dim_sound));

    static const DWORD sites[1] = { RVA_TORCH_CALL };
    PatchResult a = redirect_calls(sites, 1, RVA_FN_UPDATE_TORCH, RVA_CAVE_TORCH, (const void *)hk_update_torch);
    if (a == PATCH_FAILED) return a;
    PatchResult b = hook_vtable(HOOKS, 1);
    if (b == PATCH_FAILED) return b;
    if (b == PATCH_PRESENT) o_result_anim = (void (*)(BYTE *))GAME(RVA_FN_RESULT_ANIM);
    static const DWORD init_sites[1] = { RVA_DISPLAY_INIT_CALL };
    PatchResult c = redirect_calls(init_sites, 1, RVA_FN_DISPLAY_INIT, RVA_CAVE_DISPLAY_INIT, (const void *)hk_display_init);
    if (c == PATCH_FAILED) return c;
    return (a == PATCH_PRESENT && b == PATCH_PRESENT && c == PATCH_PRESENT) ? PATCH_PRESENT : PATCH_APPLIED;
}
