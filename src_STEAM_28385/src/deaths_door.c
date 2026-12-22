/*
  Hero-style death's door for circus enemies.

  Butcher's Circus opponents are Monster objects with a hero-mode byte (monster+0x1306). With it set,
  the game's own code gives the monster death's door: 0 HP = at death's door, every further hit rolls a
  deathblow (resistance index 6), HP below 0 = dead. Stress, afflictions and virtues come with it.

  The monster init (called from the Monster constructor and from a class change) is wrapped: after the
  original init, the byte is set for circus enemies (not corpses). Setting it after the init skips the
  hero-only init parts (trinket inventory and so on). For each class, once, the wrapper also fills what
  monster files can't carry: the corpse class used by the hero-mode death code, the deathblow
  resistance, the death's door / mortality / heart attack debuff lists, and an optional fixed affliction
  table (the hero overstressed_modifier line).

  Two side effects of hero mode are corrected:
    - damage: hero mode takes damage from the class weapon, which monsters don't have, so weaponless
      enemies use the monster skill damage instead;
    - crit sounds: hero mode plays the arena crowd sound (only in the arena banks), so weaponless
      enemies play their normal monster crit line (stubs.asm).

  The corpse class pointer is shared, but the MonsterClass destructor deletes whatever sits at
  class+0x11D0 (the arena puts a private copy there). So the destructor (vtable slot 0) is wrapped and
  clears the pointer first for every class this file filled; otherwise unloading the classes (leaving a
  circus raid, quitting) deletes the corpse class once per circus class and corrupts the heap.

  overtime.ini [deaths_door]: enabled, deathblow_resist, buffs, recovery_buffs, heart_attack_buffs.
               [overstressed_modifier]: <family> = trait chance trait chance ...
  Animations "afflicted" and "heroic" must exist in each monsters/<family>/anim folder.
*/
#include "overtime.h"

#define RVA_INIT_CALL_CTOR    0x5FB320   /* call MonsterInit in the Monster constructor */
#define RVA_INIT_CALL_CHANGE  0x5FE7E6   /* call MonsterInit on a class change */
#define RVA_FN_MONSTER_INIT   0x5FD930
#define RVA_CAVE_INIT         0x3B8171
#define RVA_FN_CLASS_BY_HASH  0x4DE3E0   /* MonsterClass *(uint id hash) */
#define RVA_FN_PUSH_4BYTE     0x2397D0   /* std::vector<4-byte>::push_back(vec, const T *) */
#define RVA_SLOT_SKILL_STATS  0xEA9508   /* Monster vt+0x88: copies the current skill's numbers into the stats */
#define RVA_FN_SKILL_STATS    0x5FD540
#define RVA_CRIT_CHECK_VO     0x5B89EA   /* cmp [rax+0x1306],dil ; jnz (skips the enemy's own crit line) */
#define RVA_CRIT_CHECK_CROWD  0x5B8AA5   /* cmp byte [rax+0x1306],0 ; jz (skips the arena crowd sound) */
#define RVA_CAVE_CRIT         0x5F68D0
#define RVA_SLOT_CLASS_DTOR   0xE91908   /* MonsterClass vtable slot 0: scalar deleting destructor */
#define RVA_FN_CLASS_DTOR     0x4D81C0
#define MAX_CORPSE_LINKS      64

#define CLASS_DD_BUFFS        0x260      /* deaths_door .buffs, vector<Buff*> */
#define CLASS_DD_RECOVERY     0x278      /* .recovery_buffs (mortality) */
#define CLASS_DD_HEART        0x290      /* .recovery_heart_attack_buffs */
#define CLASS_OVERSTRESS      0x4E0      /* vector<float> chances; +0x18 vector<uint> trait hashes; +0x30 float sum */
#define CLASS_RESISTANCES     0xB10      /* float[8]; [6] = death blow */
#define CLASS_WEAPON          0xBC0      /* hero weapon (NULL for monsters) */
#define CLASS_HERO_CORPSE     0x11D0     /* MonsterClass *corpse used by the hero-mode death code */
#define MONSTER_DEATH_CLASS   0x157C     /* uint: hash of the death class rolled for this monster */

static BYTE *g_linked[MAX_CORPSE_LINKS];   /* classes whose +0x11D0 points at a shared corpse class */
static int g_linked_count;
static void *(*o_class_dtor)(BYTE *cls, UINT64 flags);

/* Returns 0 when the link table is full: the class is then left unlinked (monster mode). */
static int link_corpse(BYTE *cls, BYTE *corpse)
{
    int known = 0;
    for (int i = 0; i < g_linked_count; i++) if (g_linked[i] == cls) { known = 1; break; }
    if (!known) {
        if (g_linked_count >= MAX_CORPSE_LINKS) return 0;
        g_linked[g_linked_count++] = cls;
    }
    *(BYTE **)(cls + CLASS_HERO_CORPSE) = corpse;
    return 1;
}

static void *hk_class_dtor(BYTE *cls, UINT64 flags)
{
    for (int i = 0; i < g_linked_count; i++) {
        if (g_linked[i] != cls) continue;
        *(BYTE **)(cls + CLASS_HERO_CORPSE) = NULL;   /* shared, not ours to delete */
        g_linked[i] = g_linked[--g_linked_count];
        break;
    }
    return o_class_dtor(cls, flags);
}

static const char *const DD_KEYS[3] = { "buffs", "recovery_buffs", "heart_attack_buffs" };
static const DWORD DD_OFFSETS[3] = { CLASS_DD_BUFFS, CLASS_DD_RECOVERY, CLASS_DD_HEART };
static const char *const DD_DEFAULTS[3] = {   /* the base hero lists */
    "deathsdoorACCDebuff deathsdoorDMGLowDebuff deathsdoorDMGHighDebuff deathsdoorSPDDebuff deathsdoorSRDebuff",
    "mortalityACCDebuff mortalityDMGLowDebuff mortalityDMGHighDebuff mortalitySPDDebuff mortalitySRDebuff",
    "heartattackACCDebuff heartattackDMGLowDebuff heartattackDMGHighDebuff heartattackSPDDebuff heartattackSRDebuff"
};

/* Fixed affliction table: the affliction roll uses it instead of the normal one when not empty.
   Returns entries added, or -1 if the class already had a table. */
static int fill_overstress(BYTE *cls, const char *spec)
{
    BYTE *chances = cls + CLASS_OVERSTRESS, *traits = chances + 0x18;
    float *sum = (float *)(chances + 0x30);
    if (*(void **)chances != *(void **)(chances + 8)) return -1;
    void (*push)(void *, const void *) = (void (*)(void *, const void *))GAME(RVA_FN_PUSH_4BYTE);
    int added = 0;
    char trait[64];
    for (const char *s = next_word(spec, trait, sizeof(trait)); trait[0]; s = next_word(s, trait, sizeof(trait))) {
        float chance = 0;
        int ok = 0;
        s = parse_float(s, &chance, &ok);
        if (!ok || chance <= 0) break;
        UINT32 h = id_hash(trait);
        push(chances, &chance);
        push(traits, &h);
        *sum += chance;
        added++;
    }
    return added;
}

/* Deathblow resistance, debuff lists, affliction table. Runs at every monster init; each part only
   fills what is still empty, so a class is set up once per load (the game reloads the classes for
   every raid, so a list of prepared class pointers would go stale). */
static void prepare_class(BYTE *cls)
{
    int fresh = 0;
    for (int j = 0; j < 3; j++) {
        char ids[512];
        config_string("deaths_door", DD_KEYS[j], DD_DEFAULTS[j], ids, sizeof(ids));
        if (fill_buff_list(cls, DD_OFFSETS[j], ids, "death's door") >= 0) fresh = 1;
    }
    if (!fresh) return;   /* lists already filled: this class load was prepared before */

    float *deathblow = (float *)(cls + CLASS_RESISTANCES) + 6;
    int resist = config_int("deaths_door", "deathblow_resist", 67);
    if (*deathblow == 0.0f && resist >= 0) *deathblow = (float)resist / 100.0f;

    char spec[256];
    const char *family = class_family(cls);
    config_string("overstressed_modifier", family, str_equal(family, "flagellant") ? "berserk 1.0" : "", spec, sizeof(spec));
    if (spec[0]) fill_overstress(cls, spec);
}

static void hk_monster_init(BYTE *monster, void **class_ref)
{
    ((void (*)(BYTE *, void **))GAME(RVA_FN_MONSTER_INIT))(monster, class_ref);
    BYTE *cls = class_ref ? (BYTE *)class_ref[0] : NULL;
    if (!cls || monster[ACTOR_HERO_MODE] || str_equal(class_family(cls), "corpse")) return;
    if (!raid_is_circus(current_raid()) || !config_int("deaths_door", "enabled", 1)) return;

    /* The hero-mode death code takes the corpse class from class+0x11D0 (set only for arena opponents),
       so fill it from the death class rolled for this monster. Without one, stay in monster mode. */
    UINT32 death_class = *(UINT32 *)(monster + MONSTER_DEATH_CLASS);
    if (death_class) {
        BYTE *corpse = ((BYTE *(*)(UINT32))GAME(RVA_FN_CLASS_BY_HASH))(death_class);
        if (!corpse) { log_printf("Death's door: corpse class of %s not found, left in monster mode", class_id(cls)); return; }
        if (!link_corpse(cls, corpse)) { log_printf("Death's door: corpse link table full, %s left in monster mode", class_id(cls)); return; }
    }
    prepare_class(cls);
    monster[ACTOR_HERO_MODE] = 1;
}

PatchResult deaths_door_install(void)
{
    static const DWORD sites[2] = { RVA_INIT_CALL_CTOR, RVA_INIT_CALL_CHANGE };
    static const VtableHook dtor[1] = {
        { RVA_SLOT_CLASS_DTOR, RVA_FN_CLASS_DTOR, (void *)hk_class_dtor, (void **)&o_class_dtor },
    };
    PatchResult a = hook_vtable(dtor, 1);
    if (a == PATCH_FAILED) return a;
    if (a == PATCH_PRESENT) o_class_dtor = (void *(*)(BYTE *, UINT64))GAME(RVA_FN_CLASS_DTOR);
    PatchResult b = redirect_calls(sites, 2, RVA_FN_MONSTER_INIT, RVA_CAVE_INIT, (const void *)hk_monster_init);
    if (b == PATCH_FAILED) return b;
    return (a == PATCH_PRESENT && b == PATCH_PRESENT) ? PATCH_PRESENT : PATCH_APPLIED;
}

/* Damage: run the monster branch (skill .dmg, crit, accuracy) for hero-mode enemies without a weapon.
   Arena opponents (with a weapon) are untouched. */
static void (*o_skill_stats)(BYTE *monster, void *target);

static void hk_skill_stats(BYTE *monster, void *target)
{
    BYTE *cls = *(BYTE **)(monster + ACTOR_CLASS);
    if (monster[ACTOR_HERO_MODE] && cls && !*(void **)(cls + CLASS_WEAPON)) {
        monster[ACTOR_HERO_MODE] = 0;
        o_skill_stats(monster, target);
        monster[ACTOR_HERO_MODE] = 1;
        return;
    }
    o_skill_stats(monster, target);
}

#ifdef OVERTIME_SELFTEST
void *skill_damage_hook(void) { return (void *)hk_skill_stats; }
#endif

PatchResult skill_damage_install(void)
{
    static const VtableHook hook[1] = {
        { RVA_SLOT_SKILL_STATS, RVA_FN_SKILL_STATS, (void *)hk_skill_stats, (void **)&o_skill_stats }
    };
    return hook_vtable(hook, 1);
}

PatchResult crit_sound_install(void)
{
    static const StubSite sites[2] = {
        { RVA_CRIT_CHECK_VO,    { 0x40, 0x38, 0xB8, 0x06, 0x13, 0x00, 0x00, 0x75 } },
        { RVA_CRIT_CHECK_CROWD, { 0x80, 0xB8, 0x06, 0x13, 0x00, 0x00, 0x00, 0x74 } },
    };
    return call_stub_at(sites, 2, RVA_CAVE_CRIT, (const void *)crit_sound_stub);
}
