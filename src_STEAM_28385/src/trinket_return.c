/*
  Ringmaster trinkets return to the stash ([trinket_return] in overtime.ini).

  The game keeps two kinds of trinkets from being lost for good. At the start of every town visit
  (StartTownVisit 0x556FB0):
  - 0x569180 refills the Talisman of the Flame from the estate's saved unlock list
    (estate +0x170, std::map<trinket id hash, amount>, saved as "darkest_dungeon_trinket_unlocks");
  - 0x5695E0 (call 0x557180) gives back one copy of every trinket reward of a completed plot quest that
    nobody owns, using Trinket::GetOwnedTrinketIdCountMap (0x61D8B0).

  Overtime does the same for prestige-shop trinkets:
  - a purchase adds the trinket's id hash to that saved unlock list (prestige_shop.c calls
    trinket_return_record). The game saves and loads any id there, and its Talisman refill only acts
    on trinkets that have a "trinket_unlock" item class (Talisman of the Flame only), so our ids are
    stored and otherwise ignored;
  - after 0x5695E0, every recorded ringmaster trinket that nobody owns (stash,
    heroes, or held for a quest, as the game's own plot-quest check counts them) gets one copy back in
    the stash.

  When a party is lost, 0x611E30 offers each lost trinket to the Crow: if 0x57D4F0 (call 0x611EDD, edx =
  trinket id) says yes, the trinket goes to the Crow's holding inventory and the raid's "stolen by the Crow"
  count (results +0x3B0, the event log line) goes up. For ringmaster trinkets the hook answers no, so the
  Crow never takes them and the town-visit restore gives them back.

  The estate object is Campaign +0xE50; its trinket stash is +0x38.
*/
#include "overtime.h"

#define RVA_RESTORE_CALL       0x557180
#define RVA_FN_PLOT_RESTORE    0x5695E0   /* (estate) */
#define RVA_CAVE_RESTORE       0x540682
#define RVA_CROW_CHECK_CALL    0x611EDD
#define RVA_FN_CROW_CHECK      0x57D4F0   /* char (?, UINT32 trinket id): may the Crow take it */
#define RVA_CAVE_CROW          0x5426F2
#define RVA_FN_OWNED_MAP       0x61D8B0   /* (std::map *out, bool raid, bool kept) */
#define RVA_FN_MAP_FREE        0x385340   /* (std::map *, std::map *) */
#define RVA_FN_MAP_AT          0x384B40   /* int *(std::map *, const UINT32 *key): operator[] */
#define RVA_FN_ITEM_INIT       0x5DE5A0   /* (Item *, ItemClass *, int amount) */
#define RVA_FN_ITEM_COPY       0x3CDF60   /* Item *(Item *dst, const Item *src) */
#define RVA_FN_ITEM_DTOR       0x3CE100   /* (Item *) */
#define RVA_FN_INV_ADD         0x5DFB00   /* (Inventory *, Item *, bool) */
#define RVA_FN_STR_FREE        0x243C40
#define RVA_FN_VEC_FREE        0x2345D0
#define RVA_ITEM_LIBRARY       0x118E0F8  /* std::vector<ItemClass*> */
#define RVA_TRINKET_LIBRARY    0x2C3C570  /* std::vector<TrinketRecord> (0x488 bytes each) */

#define CAMPAIGN_ESTATE        0xE50
#define ESTATE_STASH           0x38
#define ESTATE_UNLOCKS         0x170
#define ITEM_SIZE              0x5A8
#define ICLASS_TYPE             0x40
#define ICLASS_ID               0x84
#define TRINKET_RECORD_SIZE    0x488
#define TRINKET_ID_HASH        0x40
#define TRINKET_RARITY         0x338
#define MAX_RECORDED           256

static int g_on = 1;

static BYTE *ringmaster_class(UINT32 id)
{
    BYTE *r = *(BYTE **)GAME(RVA_TRINKET_LIBRARY), *re = *(BYTE **)GAME(RVA_TRINKET_LIBRARY + 8);
    if (!r || re < r || (re - r) % TRINKET_RECORD_SIZE) return NULL;
    for (; r < re && *(UINT32 *)(r + TRINKET_ID_HASH) != id; r += TRINKET_RECORD_SIZE) {}
    if (r >= re || *(UINT32 *)(r + TRINKET_RARITY) != id_hash("circus_ringmaster")) return NULL;
    BYTE **lib = *(BYTE ***)GAME(RVA_ITEM_LIBRARY);
    if (!lib || !lib[0] || lib[1] < lib[0]) return NULL;
    UINT32 trinket = id_hash("trinket");
    for (BYTE **p = (BYTE **)lib[0]; p < (BYTE **)lib[1]; p++)
        if (*p && *(UINT32 *)(*p + ICLASS_TYPE) == trinket && *(UINT32 *)(*p + ICLASS_ID) == id) return *p;
    return NULL;
}

/* Called by the prestige shop after a purchase. */
void trinket_return_record(UINT32 id)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    if (!g_on || !campaign || !ringmaster_class(id)) return;
    int *amount = ((int *(*)(void *, const UINT32 *))GAME(RVA_FN_MAP_AT))(campaign + CAMPAIGN_ESTATE + ESTATE_UNLOCKS, &id);
    if (amount && *amount < 1) *amount = 1;
}

static void add_to_stash(BYTE *estate, BYTE *cls)
{
    static __declspec(align(16)) BYTE item[ITEM_SIZE], copy[ITEM_SIZE];
    void (*str_free)(void *) = (void (*)(void *))GAME(RVA_FN_STR_FREE);
    memset(item, 0, sizeof(item));
    ((void (*)(BYTE *, BYTE *, int))GAME(RVA_FN_ITEM_INIT))(item, cls, 1);
    BYTE *c = ((BYTE *(*)(BYTE *, BYTE *))GAME(RVA_FN_ITEM_COPY))(copy, item);
    ((void (*)(BYTE *, BYTE *, char))GAME(RVA_FN_INV_ADD))(estate + ESTATE_STASH, c, 1);
    ((void (*)(BYTE *))GAME(RVA_FN_ITEM_DTOR))(c);
    /* item members, freed in the order the game's own plot-quest restore frees them */
    str_free(item + 0x580);
    str_free(item + 0xE0);
    ((void (*)(void *))GAME(RVA_FN_VEC_FREE))(item + 0xB8);
    str_free(item + 0xA0);
    ((void (*)(void *, void *))GAME(RVA_FN_MAP_FREE))(item + 0x90, item + 0x90);
}

/* In-order walk of an MSVC std::map<UINT32, int>: node left +0, parent +8, right +0x10, nil +0x19,
   key +0x1C, value +0x20. */
static int recorded_ids(BYTE *head, UINT32 *out, int max)
{
    int n = 0;
    if (!head) return 0;
    BYTE *node = *(BYTE **)head;                     /* leftmost */
    while (node != head && !node[0x19] && n < max) {
        if (*(int *)(node + 0x20) > 0) out[n++] = *(UINT32 *)(node + 0x1C);
        BYTE *right = *(BYTE **)(node + 0x10);
        if (!right[0x19]) {
            node = right;
            while (!(*(BYTE **)node)[0x19]) node = *(BYTE **)node;
        } else {
            BYTE *parent = *(BYTE **)(node + 8);
            while (!parent[0x19] && node == *(BYTE **)(parent + 0x10)) { node = parent; parent = *(BYTE **)(node + 8); }
            node = parent;
        }
    }
    return n;
}

static void hk_town_restore(BYTE *estate)
{
    ((void (*)(BYTE *))GAME(RVA_FN_PLOT_RESTORE))(estate);
    if (!g_on || !estate) return;
    static UINT32 ids[MAX_RECORDED];
    int n = recorded_ids(*(BYTE **)(estate + ESTATE_UNLOCKS), ids, MAX_RECORDED);
    if (!n) return;
    struct { BYTE *head; UINT64 size; } owned = { 0, 0 };
    ((void *(*)(void *, char, char))GAME(RVA_FN_OWNED_MAP))(&owned, 0, 1);
    for (int i = 0; i < n; i++) {
        BYTE *cls = ringmaster_class(ids[i]);
        if (!cls) continue;
        BYTE *node = map_find(owned.head, ids[i], 0x1C);
        if (node && *(int *)(node + 0x20) > 0) continue;
        add_to_stash(estate, cls);
        log_printf("Ringmaster trinket returned to the stash: %x", ids[i]);
    }
    ((void (*)(void *, void *))GAME(RVA_FN_MAP_FREE))(&owned, &owned);
}

static char hk_crow_check(void *self, UINT32 id)
{
    if (g_on && ringmaster_class(id)) return 0;
    return ((char (*)(void *, UINT32))GAME(RVA_FN_CROW_CHECK))(self, id);
}

PatchResult trinket_return_install(void)
{
    g_on = config_int("trinket_return", "enabled", 1) != 0;
    static const DWORD sites[1] = { RVA_RESTORE_CALL };
    static const DWORD crow_sites[1] = { RVA_CROW_CHECK_CALL };
    PatchResult a = redirect_calls(sites, 1, RVA_FN_PLOT_RESTORE, RVA_CAVE_RESTORE, (const void *)hk_town_restore);
    if (a == PATCH_FAILED) return a;
    PatchResult b = redirect_calls(crow_sites, 1, RVA_FN_CROW_CHECK, RVA_CAVE_CROW, (const void *)hk_crow_check);
    if (b == PATCH_FAILED) return b;
    return (a == PATCH_PRESENT && b == PATCH_PRESENT) ? PATCH_PRESENT : PATCH_APPLIED;
}
