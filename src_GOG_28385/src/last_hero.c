/*
  Last Hero: when only one living circus enemy is left, it gets the Butcher's Circus last-hero buffs
  and the tray_last_hero icon, exactly like the last opponent in the arena. Corpses never count.

  The game's tray-icon check (GetIsBuffActive, icon type 26) runs for every unit on screen during a
  battle. It is redirected to last_hero_tray_hook, which:
    - gives circus enemy classes their last_hero buff list (monster files can't: the game reads
      "last_hero:" only for hero-based arena opponents);
    - calls the game's own last-hero routine for the enemy side, which applies the buffs once to the
      single survivor and sets its last-hero flag;
    - returns that flag, so the icon shows exactly as in the arena.
  The game normally loads overlays/tray_last_hero.png only with the arena DLC (cmp byte [flag],0 ; jz skip).
  That cmp now reads last_hero_icon_load instead: the arena flag, or the icon file exists (Overtime data loaded),
  set at every campaign load. So a profile without the mod no longer logs "Could not open file" for it.

  overtime.ini [last_hero] buffs = space-separated buff ids (default: the four circus_lasthero_* buffs).
*/
#include "overtime.h"

#define RVA_ICON_LOAD_CMP   0x6E4E7B   /* cmp byte [arena flag],0 ; then jz that skips loading tray_last_hero.png */
#define RVA_ARENA_FLAG      0x2A472CA  /* byte: arena DLC present */
#define RVA_CAVE_ICON       0x6E0B01   /* 15-byte cave */
#define ICON_PATH           "overlays/tray_last_hero.png"
#define RVA_ICON_CASE26     0x6EDF66   /* case 26: movzx edi,byte [rsi+0x1308] ; jmp exit */
#define RVA_ICON_EXIT       0x6ED78D   /* common exit, result in edi */
#define RVA_CAVE_GLUE       0x6ED501   /* 14-byte cave */
#define RVA_CAVE_FAR        0x6F1661   /* 14-byte cave */
#define RVA_LAST_HERO_FN    0x59AB80   /* char LastHero(void *, std::vector<Actor*> *team, int narration) */
#define RVA_NARRATION_ID    0x2A466B8  /* global: enemy-side last-hero narration id */
#define CLASS_LAST_HERO     0x2C8      /* ActorClass: last_hero buffs, std::vector<Buff*> */

static const char DEFAULT_BUFFS[] = "circus_lasthero_DMGlo circus_lasthero_DMGhi circus_lasthero_ACC circus_lasthero_DB";

/* Classes whose buffs could not be added (ids not found), so they aren't retried every frame.
   Cleared when a new raid starts, since the game reloads the classes for every raid. */
#define MAX_FAILED 16
static BYTE *g_failed[MAX_FAILED], *g_failed_raid;
static int g_failed_count;

static int class_list_empty(BYTE *cls)
{
    return *(void **)(cls + CLASS_LAST_HERO) == *(void **)(cls + CLASS_LAST_HERO + 8);
}

static int contains(BYTE **units, int count, BYTE *actor)
{
    for (int i = 0; i < count; i++) if (units[i] == actor) return 1;
    return 0;
}

/* Gives a circus enemy class its last_hero buffs. A filled list marks the class as done, so this
   works for every class load without remembering class pointers. */
static void prepare_class(BYTE *cls, BYTE *actor, BYTE *raid)
{
    if (!class_list_empty(cls) || str_equal(class_family(cls), "corpse")) return;
    if (raid != g_failed_raid) { g_failed_raid = raid; g_failed_count = 0; }
    for (int i = 0; i < g_failed_count; i++) if (g_failed[i] == cls) return;
    if (!raid_is_circus(raid)) return;
    int count;
    BYTE **enemies = raid_enemies(raid, &count);
    if (!enemies || !contains(enemies, count, actor)) return;

    char buffs[512];
    config_string("last_hero", "buffs", DEFAULT_BUFFS, buffs, sizeof(buffs));
    if (fill_buff_list(cls, CLASS_LAST_HERO, buffs, "last hero") <= 0 && g_failed_count < MAX_FAILED)
        g_failed[g_failed_count++] = cls;
}

int last_hero_tray_hook(BYTE *actor)
{
    BYTE *cls = actor_class(actor);
    BYTE *raid = current_raid();
    if (!cls || actor[ACTOR_LAST_HERO] || !raid) return actor[ACTOR_LAST_HERO];

    prepare_class(cls, actor, raid);
    if (class_list_empty(cls)) return 0;

    int count;
    BYTE **enemies = raid_enemies(raid, &count);
    if (!enemies || !contains(enemies, count, actor)) return 0;

    typedef char (*LastHeroFn)(void *, void *team, int narration);
    ((LastHeroFn)GAME(RVA_LAST_HERO_FN))(NULL, raid + RAID_ENEMIES, *(int *)GAME(RVA_NARRATION_ID));
    return actor[ACTOR_LAST_HERO];
}

/* Read by last_hero_icon_stub (stubs.asm). 1 until the first campaign load: the old behaviour (always load). */
BYTE last_hero_icon_load = 1;

void last_hero_campaign_load(void)
{
    last_hero_icon_load = (BYTE)(*GAME(RVA_ARENA_FLAG) || game_file_exists(ICON_PATH));
}

static const BYTE ORIGINAL_CASE26[12] = { 0x0F, 0xB6, 0xBE, 0x08, 0x13, 0x00, 0x00, 0xE9, 0x1B, 0xF8, 0xFF, 0xFF };

/* cmp byte [arena flag],0 -> call cave (to last_hero_icon_stub) ; nop2 */
static PatchResult icon_load_install(void)
{
    /* cmp byte [rip+0x2362448],0 (= RVA_ARENA_FLAG) ; then jz */
    static const StubSite site[1] = { { RVA_ICON_LOAD_CMP, { 0x80, 0x3D, 0x48, 0x24, 0x36, 0x02, 0x00, 0x74 } } };
    return call_stub_at(site, 1, RVA_CAVE_ICON, (const void *)last_hero_icon_stub);
}

PatchResult last_hero_install(void)
{
    BYTE *site = GAME(RVA_ICON_CASE26);
    BYTE *glue = GAME(RVA_CAVE_GLUE), *far_cave = GAME(RVA_CAVE_FAR), *exit_ = GAME(RVA_ICON_EXIT);
    BYTE *cmp = GAME(RVA_ICON_LOAD_CMP), *icon_cave = GAME(RVA_CAVE_ICON);
    /* icon load check: original, or already ours (call icon cave) */
    int icon_ours = cmp[0] == 0xE8 && rel32_target(cmp, 5) == icon_cave;
    static const BYTE ORIGINAL_CMP[8] = { 0x80, 0x3D, 0x48, 0x24, 0x36, 0x02, 0x00, 0x74 };
    if (!icon_ours && (!bytes_equal(cmp, ORIGINAL_CMP, 8) || !is_code_cave(icon_cave, 14))) return PATCH_FAILED;

    /* site: mov rcx,rsi ; jmp glue ; int3 x4 */
    BYTE s[12] = { 0x48, 0x8B, 0xCE, 0xE9, 0, 0, 0, 0, 0xCC, 0xCC, 0xCC, 0xCC };
    put_rel32(s + 4, site + 8, glue);
    /* glue: call far_cave ; mov edi,eax ; jmp exit ; int3 x2 */
    BYTE g[14] = { 0xE8, 0, 0, 0, 0, 0x8B, 0xF8, 0xE9, 0, 0, 0, 0, 0xCC, 0xCC };
    put_rel32(g + 1, glue + 5, far_cave);
    put_rel32(g + 8, glue + 12, exit_);
    /* far_cave: jmp qword [rip+0] ; dq last_hero_tray_hook */
    BYTE f[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    UINT64 t = (UINT64)(ULONG_PTR)&last_hero_tray_hook;
    for (int i = 0; i < 8; i++) f[6 + i] = (BYTE)(t >> (8 * i));

    if (icon_ours && bytes_equal(site, s, 12) && bytes_equal(glue, g, 14) && bytes_equal(far_cave, f, 14))
        return PATCH_PRESENT;
    if (icon_ours || !bytes_equal(site, ORIGINAL_CASE26, 12) || !is_code_cave(glue, 14) || !is_code_cave(far_cave, 14))
        return PATCH_FAILED;
    /* helpers first, entry points last */
    if (!write_code(far_cave, f, 14) || !write_code(glue, g, 14) || !write_code(site, s, 12))
        return PATCH_FAILED;
    return icon_load_install() == PATCH_APPLIED ? PATCH_APPLIED : PATCH_FAILED;
}
