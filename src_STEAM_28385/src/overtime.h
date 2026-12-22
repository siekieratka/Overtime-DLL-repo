/*
  Overtime - engine extension for Singleplayer Butcher's Circus (Darkest Dungeon, Steam build).

  Shared declarations. Every game address in this project is an RVA in the original Darkest.exe
  (SHA256 F9D914CA...7E0D12). Each patch checks the original bytes before writing, so on any other
  build nothing is changed.
*/
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>

#define OVERTIME_VERSION   "1.0.0"
#define OVERTIME_LOG_FILE  "overtime.log"
#define OVERTIME_INI_FILE  "overtime.ini"

typedef enum {
    PATCH_FAILED  = 0,   /* unexpected game code: nothing written */
    PATCH_APPLIED = 1,
    PATCH_PRESENT = 2    /* already applied (DLL loaded twice) */
} PatchResult;

/* Image base of Darkest.exe; GAME(rva) is a pointer into it. */
extern BYTE *g_game;
#define GAME(rva) (g_game + (rva))

/* ---- log.c ---- */
void log_reset(const char *first_line);
void log_printf(const char *fmt, ...);          /* %s %d %u %x %p %% */
int  log_format(char *buf, int cap, const char *fmt, va_list ap);

/* ---- config.c (overtime.ini next to Darkest.exe; every value has a built-in default) ---- */
int  config_int(const char *section, const char *key, int fallback);
void config_string(const char *section, const char *key, const char *fallback, char *out, DWORD size);
const char *parse_float(const char *s, float *out, int *ok);
const char *next_word(const char *s, char *out, int size);   /* splits on spaces, tabs and commas */

/* ---- patch.c ---- */
int  bytes_equal(const BYTE *a, const BYTE *b, DWORD n);
int  is_code_cave(const BYTE *at, DWORD n);                  /* n bytes of int3 right after a ret */
BYTE *rel32_target(const BYTE *insn, DWORD len);             /* target of a call/jmp/lea ending in rel32 */
void put_rel32(BYTE *dst, const BYTE *next_ip, const BYTE *target);
int  write_code(BYTE *at, const BYTE *bytes, DWORD len);
int  write_far_jump(BYTE *cave, const void *target);         /* jmp qword [rip+0] ; dq target (14 bytes) */

typedef struct { DWORD slot_rva, original_rva; void *hook; void **original; } VtableHook;
PatchResult hook_vtable(const VtableHook *hooks, int count);

/* Points every "call original" (or tail "jmp original") at the sites to a cave that jumps to hook (same arguments, same return). */
PatchResult redirect_calls(const DWORD *site_rvas, int count, DWORD original_rva, DWORD cave_rva, const void *hook);

/* Replaces a 7-byte instruction at each site with "call cave ; nop2". The cave jumps to stub, which must
   produce the same result as the replaced instruction and keep every other register.
   expect[0..6] = the original instruction, expect[7] = first byte of the next instruction. */
typedef struct { DWORD rva; BYTE expect[8]; } StubSite;
PatchResult call_stub_at(const StubSite *sites, int count, DWORD cave_rva, const void *stub);

/* ---- game.c: engine helpers ---- */
UINT32 id_hash(const char *s);                               /* the game's string id hash: h = h*0x35 + c */
int  str_equal(const char *a, const char *b);
int  str_starts_with(const char *s, const char *prefix);
void str_copy(char *dst, const char *src, int size);

BYTE *actor_class(BYTE *actor);
const char *class_id(BYTE *cls);                             /* e.g. "crusader_C" */
const char *class_family(BYTE *cls);                         /* e.g. "crusader", "corpse" */
BYTE *current_raid(void);
int  raid_is_circus(BYTE *raid);                             /* circus dungeon or a plot_circus* quest */
BYTE **raid_enemies(BYTE *raid, int *count);                 /* NULL if the list looks invalid */

void *find_buff(const char *id);
void vector_push_ptr(void *vec, void *value);                /* std::vector<void*>::push_back */
int  fill_buff_list(BYTE *cls, DWORD offset, const char *ids, const char *what);  /* -1 = list not empty */

BYTE *map_find(BYTE *head, UINT32 key, DWORD key_offset);    /* MSVC std::map node whose UINT32 key is at key_offset */
int  circus_xp(void);                                        /* the profile's circus dungeon XP = prestige level reached */
void play_sound(const char *event);                          /* FMOD event; "" or "none" = silent */
int  game_file_exists(const char *path);                     /* game-relative path, mods included */
void queue_narration(const char *entry, const char *tag);    /* narration entry with one tag (audio/*.narration.json) */
const char *game_string(const char *key);                    /* localized text (loc2) for an id, NULL if the game has none */

extern const char *const CIRCUS_QUESTS[5];

/* Game memory layout used by more than one feature */
#define RVA_RAID_PTR        0x118E2C8   /* global: current raid object */
#define RVA_CAMPAIGN_PTR    0x118E138   /* global: Campaign::Current */
#define RVA_FILESYSTEM      0x1185248   /* global: file system object (+0x18 root) */
#define RVA_FN_FILE_EXISTS  0x248680    /* char (fs, root, relative path) */
#define RVA_FN_PLAY_SOUND   0x2312D0    /* (event, unused, std::function callback, unused) */
#define RVA_NARRATION       0x118E018   /* global: narration manager */
#define RVA_FN_QUEUE_NARRATION 0x400100 /* char (manager, UINT32 entry id hash, std::vector<UINT32> *tag hashes, char) */
#define RVA_FN_LOCALIZE     0x440DF0   /* (out {char *text; UINT32 flags}, UINT32 id hash): flags & 0xFFFFF = 0 when missing */
#define RVA_FN_UINT_PUSH    0x2397D0    /* std::vector<UINT32>::push_back(vector *, const UINT32 *) */
#define RVA_FN_UINT_FREE    0x243C40    /* std::vector<UINT32> destructor */
#define CAMPAIGN_PROGRESSION 0x1680     /* campaign: profile progression (dungeon XP, achievements, completed plot quests) */
#define RAID_DUNGEON        0x52C0      /* raid: pointer to the dungeon id string */
#define RAID_ENEMIES        0x48D0      /* raid: enemy units, std::vector<Actor*> */
#define ACTOR_HERO_MODE     0x1306      /* byte: hero-mode unit (Butcher's Circus opponent rules) */
#define ACTOR_LAST_HERO     0x1308      /* byte: last-hero flag */
#define ACTOR_CLASS         0x1468      /* Monster: MonsterClass* */
#define CLASS_ID            0x08        /* char[]: class id */
#define CLASS_FAMILY        0x48        /* char[]: family name */

/* ---- feature installers ---- */
PatchResult last_hero_install(void);
PatchResult shop_install(void);
PatchResult shop_icons_install(void);
PatchResult shop_cards_install(void);
void shop_art_release(void);                              /* campaign closes (town_menu.c hk_unload_mods) */
PatchResult deaths_door_install(void);
PatchResult skill_damage_install(void);
PatchResult crit_sound_install(void);
PatchResult quest_end_roll_install(void);
PatchResult week_skip_install(void);
PatchResult interest_install(void);
PatchResult provision_skip_install(void);
PatchResult raid_end_clap_install(void);
PatchResult raid_end_music_install(void);
PatchResult coin_toss_install(void);
PatchResult hero_cheer_install(void);
PatchResult trinket_return_install(void);
void trinket_return_record(UINT32 trinket_id);            /* prestige shop purchase */
PatchResult town_menu_install(void);                      /* town banner building */
void banner_enemy_killed(BYTE *raid, const char *family);  /* town_menu.c: a circus enemy died (hero_cheer.c death hook) */
void banner_circus_start(void);                             /* town_menu.c: a circus raid starts (coin_toss.c display init hook) */
void banner_circus_results(BYTE *results);                 /* town_menu.c: a circus quest ended (raid_end.c results hook) */

int  last_hero_tray_hook(BYTE *actor);
#ifdef OVERTIME_SELFTEST                /* used only by the offline self-test */
void shop_hook_list(void **out, int *count);
void *skill_damage_hook(void);
extern volatile LONG week_skip_count;
#endif

/* stubs.asm */
void crit_sound_stub(void);
void week_skip_stub(void);
void interest_stub(void);
void last_hero_icon_stub(void);
extern BYTE last_hero_icon_load;       /* last_hero.c: load tray_last_hero.png (arena DLC or Overtime data) */
void last_hero_campaign_load(void);    /* called at every campaign load (town_menu.c hk_build_defs) */
extern UINT32 circus_quest_hashes[5];  /* id hashes of CIRCUS_QUESTS, filled before the features install */
