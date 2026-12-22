/* Small helpers for reading and extending the game's own data structures. */
#include "overtime.h"

BYTE *g_game;

#define RVA_BUFF_LIBRARY  0x1167F20   /* global: buff library, std::map<id hash, Buff> */
#define RVA_VECTOR_GROW   0x2399B0    /* std::vector<void*>::_Emplace_reallocate(vec, where, &value) */

const char *const CIRCUS_QUESTS[5] = {
    "plot_circusnovice_dungeon", "plot_circusapprentice_dungeon", "plot_circusveteran_dungeon",
    "plot_circuschampion_dungeon", "plot_circusringmaster_dungeon"
};

UINT32 id_hash(const char *s)
{
    UINT32 h = 0;
    while (*s) h = h * 0x35 + (BYTE)*s++;
    return h;
}

/* The game's own string lookup (the loaded loc2 tables of the current language), without its
   "[<id>]" fallback: 0x2A734C8 only caches those fallbacks, it is not the string table. */
const char *game_string(const char *key)
{
    struct { const char *text; UINT32 flags, pad; } out = { 0, 0, 0 };
    if (!key || !key[0]) return NULL;
    ((void (*)(void *, UINT32))GAME(RVA_FN_LOCALIZE))(&out, id_hash(key));
    return (out.flags & 0xFFFFF) && out.text ? out.text : NULL;
}

int str_equal(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

int str_starts_with(const char *s, const char *prefix)
{
    while (*prefix) if (*s++ != *prefix++) return 0;
    return 1;
}

void str_copy(char *dst, const char *src, int size)
{
    int n = 0;
    while (src[n] && n < size - 1) { dst[n] = src[n]; n++; }
    dst[n] = 0;
}

BYTE *actor_class(BYTE *actor)
{
    void **vtable = *(void ***)actor;
    return ((BYTE *(*)(void *))vtable[6])(actor);
}

const char *class_id(BYTE *cls)     { return (const char *)(cls + CLASS_ID); }
const char *class_family(BYTE *cls) { return (const char *)(cls + CLASS_FAMILY); }

BYTE *current_raid(void) { return *(BYTE **)GAME(RVA_RAID_PTR); }

/* The raid's dungeon field holds "circus" or the quest dungeon id (plot_circus*_dungeon). */
int raid_is_circus(BYTE *raid)
{
    const char *dungeon = raid ? *(const char **)(raid + RAID_DUNGEON) : NULL;
    if (!dungeon) return 0;
    return str_equal(dungeon, "circus") || str_starts_with(dungeon, "plot_circus");
}

BYTE **raid_enemies(BYTE *raid, int *count)
{
    BYTE **begin = *(BYTE ***)(raid + RAID_ENEMIES), **end = *(BYTE ***)(raid + RAID_ENEMIES + 8);
    if (!begin || end < begin || end - begin > 16) return NULL;
    for (BYTE **p = begin; p < end; p++) if (!*p) return NULL;
    *count = (int)(end - begin);
    return begin;
}

/* Same lookup the game's loader uses: red-black tree keyed by id hash, Buff stored at node+0x28. */
void *find_buff(const char *id)
{
    BYTE *library = *(BYTE **)GAME(RVA_BUFF_LIBRARY);
    BYTE *node = map_find(library ? *(BYTE **)library : NULL, id_hash(id), 0x20);
    return node ? node + 0x28 : NULL;
}

void vector_push_ptr(void *vec, void *value)
{
    void ***v = (void ***)vec;   /* begin, end, capacity */
    if (v[1] == v[2]) ((void *(*)(void *, void *, void *))GAME(RVA_VECTOR_GROW))(v, v[1], &value);
    else { *v[1] = value; v[1]++; }
}

/* Adds the buff ids (space separated) to the vector<Buff*> at cls+offset, only if it is empty.
   Returns the number added, or -1 if the list already had entries. */
int fill_buff_list(BYTE *cls, DWORD offset, const char *ids, const char *what)
{
    void **vec = (void **)(cls + offset);
    if (vec[0] != vec[1]) return -1;
    int added = 0;
    char id[80];
    for (const char *s = next_word(ids, id, sizeof(id)); id[0]; s = next_word(s, id, sizeof(id))) {
        void *buff = find_buff(id);
        if (!buff) { log_printf("%s: buff '%s' not found in the game's buff library", what, id); continue; }
        vector_push_ptr(vec, buff);
        added++;
    }
    return added;
}

/* MSVC std::map / std::set lookup: head->+8 root; node +0 left, +0x10 right, +0x19 is-nil. */
BYTE *map_find(BYTE *head, UINT32 key, DWORD key_offset)
{
    if (!head) return NULL;
    BYTE *best = NULL, *node = *(BYTE **)(head + 8);
    for (int guard = 0; node && !node[0x19] && guard < 64; guard++) {
        if (*(UINT32 *)(node + key_offset) < key) node = *(BYTE **)(node + 0x10);
        else { best = node; node = *(BYTE **)node; }
    }
    return (best && *(UINT32 *)(best + key_offset) == key) ? best : NULL;
}

/* Circus dungeon XP: progression +0x60, std::map<dungeon id hash, xp> (key +0x1C, value +0x20). */
int circus_xp(void)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    if (!campaign) return 0;
    BYTE *node = map_find(*(BYTE **)(campaign + CAMPAIGN_PROGRESSION + 0x60), id_hash("circus"), 0x1C);
    return node ? *(int *)(node + 0x20) : 0;
}

/* Plays an FMOD event; "" and "none" are silent. */
void play_sound(const char *event)
{
    if (!event || !event[0] || str_equal(event, "none")) return;
    static BYTE unused[64], callback[0x40];      /* empty std::function: impl pointer at +0x38 = NULL */
    for (int i = 0; i < 0x40; i++) callback[i] = 0;
    ((void (*)(const char *, void *, void *, void *))GAME(RVA_FN_PLAY_SOUND))(event, unused, callback, unused);
}

/* Whether a game-relative file exists (mods included), as the game's own loaders check. */
int game_file_exists(const char *path)
{
    BYTE *fs = *(BYTE **)GAME(RVA_FILESYSTEM);
    return fs && ((char (*)(BYTE *, void *, const char *))GAME(RVA_FN_FILE_EXISTS))(fs, *(void **)(fs + 0x18), path);
}

/* Queues a narration entry (audio/*.narration.json) with one tag, the way the game's own building code does
   (0x65F8A0: "enter_building" with the building id as tag). The json decides the line, its chance and how
   often it may play; subtitles come from str_vo_<event path>_0. */
void queue_narration(const char *entry, const char *tag)
{
    BYTE *manager = *(BYTE **)GAME(RVA_NARRATION);
    if (!manager) return;
    void *tags[3] = { 0, 0, 0 };
    UINT32 hash = id_hash(tag);
    ((void (*)(void *, const UINT32 *))GAME(RVA_FN_UINT_PUSH))(tags, &hash);
    if (!((char (*)(BYTE *, UINT32, void *, char))GAME(RVA_FN_QUEUE_NARRATION))(manager, id_hash(entry), tags, 0))
        log_printf("Narration: %s/%s not queued", entry, tag);
    ((void (*)(void *))GAME(RVA_FN_UINT_FREE))(tags);
}
