/*
  Hero crowd cheers: in a circus raid, player heroes get the same crowd sounds as circus enemies of
  their class. A hero crit (damage or heal) plays /char/enemy/<class>_vo_crit and a hero death plays
  /char/enemy/<class>_vo_death; the mod's guid overrides point those at the circus.bank sounds.

  - Damage crit: the skill crit-sound function (0x5A9EF0, reached by one call and one tail jump) runs
    once per skill use and checks every target for a crit, so an AoE crit cheers once. After the
    original runs, the hook repeats its checks (hit, any target crit, skill .has_crit_vo) and adds the
    cheer for heroes; circus enemies already play their own crit sound there.
  - Heal crit: heals (Battle::Actor_DoSkillFriendly, two calls) never reach that crit check. Each
    crit-healed target gets a hero_heal_crit or monster_heal_crit popup; the friendly-skill hook records
    the healer, and the first such popup shown plays its crit sound (heroes and circus enemies), once
    per skill use.
    Heal-over-time ticks show a different popup (hp_heal_dot_crit) and never cheer.
  - Death: the actor-death handler (vtable slot 0xEB1A80) plays /general/char/death_ally for heroes;
    the hook adds the cheer when that sound is played (the event object is the only argument).
    The same hook reports every circus enemy's death to the banner unlock trackers (town_menu.c),
    also with [hero_cheer] off.

  overtime.ini [hero_cheer]: enabled = 0/1; <hero class> = sound class to use instead, or none
  (default: duelist and runaway = none, they have no enemy sounds).
*/
#include "overtime.h"

#define RVA_FN_CRIT_SOUND    0x5A9EF0
#define RVA_CRIT_CALL        0x5ACECB   /* call 0x5A9EF0 */
#define RVA_CRIT_TAIL        0x5B4D0B   /* jmp 0x5A9EF0 */
#define RVA_CAVE_HERO_CRIT   0x5AD6C1   /* 15-byte cave */
#define RVA_SLOT_ACTOR_DEATH 0xEB1A80
#define RVA_FN_ACTOR_DEATH   0x770050
#define RVA_FN_FIND_ACTOR    0x5FC520   /* Actor *(raid, UINT32 actor id) */
#define RVA_FN_POPUP         0x7686F0   /* popup text: process entry (self, index, dt) */
#define RVA_POPUP_CALL       0x74D72C   /* its only call */
#define RVA_CAVE_POPUP       0x5A8E01   /* 15-byte cave */
#define RVA_FN_FRIENDLY      0x5B09E0   /* Battle::Actor_DoSkillFriendly(battle, actor, skill, targets, flag) */
#define RVA_FRIENDLY_CALL_1  0x5AB558
#define RVA_FRIENDLY_CALL_2  0x5B09B2
#define RVA_CAVE_FRIENDLY    0x5A7031   /* 15-byte cave */

/* crit-sound context */
#define CRIT_TARGETS_BEGIN   0x08       /* target results, stride 0x20, +0x11 = crit byte */
#define CRIT_TARGETS_END     0x10
#define CRIT_ACTOR           0x20
#define CRIT_SKILL           0x28       /* +0x460 = skill can crit */
#define CRIT_HIT             0x4C
#define SKILL_CAN_CRIT       0x460
/* death event */
#define DEATH_ACTOR_ID       0x08
#define DEATH_PLAY_SOUND     0x0C
/* popup text */
#define POPUPS               0x3168     /* entries, stride POPUP_SIZE */
#define POPUP_SIZE           200
#define POPUP_TYPE           0x58       /* int: index into the popup type table */
#define POPUP_SHOWN          0xB8       /* byte: set once the popup has been shown */
#define POPUP_HERO_HEAL_CRIT    13
#define POPUP_MONSTER_HEAL_CRIT 15

static int g_enabled = -1;

static int enabled(void)
{
    if (g_enabled < 0) g_enabled = config_int("hero_cheer", "enabled", 1);
    return g_enabled;
}

static void *vcall(BYTE *obj, int slot)
{
    return ((void *(*)(BYTE *))(*(void ***)obj)[slot])(obj);
}

/* Builds /char/enemy/<name><suffix> for an actor: a hero uses its class id (or its [hero_cheer] alias),
   a circus enemy (hero-mode monster) its family. Returns 0 when the actor has no crowd sound. */
static int actor_event(BYTE *actor, const char *suffix, char *event, int size)
{
    BYTE *cls = actor ? actor_class(actor) : 0;
    if (!cls) return 0;
    char name[64];
    if (vcall(actor, 2)) {                       /* monster */
        if (!actor[ACTOR_HERO_MODE]) return 0;
        str_copy(name, class_family(cls), sizeof(name));
    } else {
        const char *id = class_id(cls);
        const char *fallback = (str_equal(id, "duelist") || str_equal(id, "runaway")) ? "none" : id;
        config_string("hero_cheer", id, fallback, name, sizeof(name));
    }
    if (!name[0] || str_equal(name, "none")) return 0;
    str_copy(event, "/char/enemy/", size);
    int n = 0;
    while (event[n]) n++;
    for (const char *s = name; *s && n < size - 16; s++) event[n++] = *s;
    for (const char *s = suffix; *s && n < size - 1; s++) event[n++] = *s;
    event[n] = 0;
    return 1;
}

/* The current friendly skill: the healer's crit sound, and whether it already cheered. */
static char g_heal_crit_event[128];
static int  g_heal_cheered = 1;

static void (*o_crit_sound)(BYTE *ctx);

static void hk_crit_sound(BYTE *ctx)
{
    o_crit_sound(ctx);
    if (!ctx[CRIT_HIT] || !enabled() || !raid_is_circus(current_raid())) return;
    BYTE *skill = *(BYTE **)(ctx + CRIT_SKILL), *actor = *(BYTE **)(ctx + CRIT_ACTOR);
    BYTE crit = 0;
    for (BYTE *t = *(BYTE **)(ctx + CRIT_TARGETS_BEGIN); t && t != *(BYTE **)(ctx + CRIT_TARGETS_END); t += 0x20)
        crit |= t[0x11];
    if (!crit || !skill || !skill[SKILL_CAN_CRIT] || !actor || vcall(actor, 2)) return;  /* monsters play their own */
    char event[128];
    if (actor_event(actor, "_vo_crit", event, sizeof(event))) play_sound(event);
}

/* Heal crit, first half: the healer's sound is recorded when the skill starts; hk_popup plays it. */
static void (*o_friendly)(BYTE *battle, BYTE *actor, BYTE *skill, void *targets, char flag);

static void hk_friendly(BYTE *battle, BYTE *actor, BYTE *skill, void *targets, char flag)
{
    g_heal_cheered = 1;
    if (actor && enabled() && raid_is_circus(current_raid())
        && actor_event(actor, "_vo_crit", g_heal_crit_event, sizeof(g_heal_crit_event)))
        g_heal_cheered = 0;
    o_friendly(battle, actor, skill, targets, flag);
}

static void (*o_popup)(BYTE *self, UINT32 index, float dt);

static void hk_popup(BYTE *self, UINT32 index, float dt)
{
    BYTE *entry = *(BYTE **)(self + POPUPS) + (UINT64)index * POPUP_SIZE;
    int type = *(int *)(entry + POPUP_TYPE);
    BYTE was_shown = entry[POPUP_SHOWN];
    o_popup(self, index, dt);
    if (g_heal_cheered || was_shown || (type != POPUP_HERO_HEAL_CRIT && type != POPUP_MONSTER_HEAL_CRIT)) return;
    entry = *(BYTE **)(self + POPUPS) + (UINT64)index * POPUP_SIZE;
    if (!entry[POPUP_SHOWN]) return;
    g_heal_cheered = 1;
    play_sound(g_heal_crit_event);
}

static void (*o_actor_death)(BYTE *ev);

static void hk_actor_death(BYTE *ev)
{
    BYTE *raid = current_raid();
    char event[128];
    int cheer = 0;
    const char *killed = 0;                      /* banner kill record: a circus enemy's class family */
    BYTE *dead = raid_is_circus(raid)
               ? ((BYTE *(*)(BYTE *, UINT32))GAME(RVA_FN_FIND_ACTOR))(raid, *(UINT32 *)(ev + DEATH_ACTOR_ID)) : 0;
    if (dead) {
        cheer = ev[DEATH_PLAY_SOUND] && enabled() && vcall(dead, 4) && actor_event(dead, "_vo_death", event, sizeof(event));
        BYTE *cls = vcall(dead, 2) ? actor_class(dead) : 0;      /* monster; not only in hero mode: [deaths_door] may be off */
        if (cls && !str_equal(class_family(cls), "corpse")) killed = class_family(cls);
    }
    o_actor_death(ev);
    if (killed) banner_enemy_killed(raid, killed);   /* after the death: the heroes' kill counts include it */
    if (cheer) play_sound(event);
}

PatchResult hero_cheer_install(void)
{
    static const DWORD sites[2] = { RVA_CRIT_CALL, RVA_CRIT_TAIL };
    static const DWORD popup_site[1] = { RVA_POPUP_CALL };
    static const DWORD friendly_sites[2] = { RVA_FRIENDLY_CALL_1, RVA_FRIENDLY_CALL_2 };
    o_crit_sound = (void (*)(BYTE *))GAME(RVA_FN_CRIT_SOUND);
    o_popup = (void (*)(BYTE *, UINT32, float))GAME(RVA_FN_POPUP);
    o_friendly = (void (*)(BYTE *, BYTE *, BYTE *, void *, char))GAME(RVA_FN_FRIENDLY);
    PatchResult a = redirect_calls(sites, 2, RVA_FN_CRIT_SOUND, RVA_CAVE_HERO_CRIT, (const void *)hk_crit_sound);
    if (a == PATCH_FAILED) return a;
    PatchResult c = redirect_calls(popup_site, 1, RVA_FN_POPUP, RVA_CAVE_POPUP, (const void *)hk_popup);
    if (c == PATCH_FAILED) return c;
    PatchResult d = redirect_calls(friendly_sites, 2, RVA_FN_FRIENDLY, RVA_CAVE_FRIENDLY, (const void *)hk_friendly);
    if (d == PATCH_FAILED) return d;
    static const VtableHook death[1] = {
        { RVA_SLOT_ACTOR_DEATH, RVA_FN_ACTOR_DEATH, (void *)hk_actor_death, (void **)&o_actor_death },
    };
    PatchResult b = hook_vtable(death, 1);
    if (b == PATCH_FAILED) return b;
    if (b == PATCH_PRESENT) o_actor_death = (void (*)(BYTE *))GAME(RVA_FN_ACTOR_DEATH);
    return (a == PATCH_PRESENT && b == PATCH_PRESENT && c == PATCH_PRESENT && d == PATCH_PRESENT) ? PATCH_PRESENT : PATCH_APPLIED;
}
