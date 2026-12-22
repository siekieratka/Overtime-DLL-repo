/*
  Prestige shop: a third Nomad Wagon store, "circus_trinket_supply" (added by the mod's
  circus.nomad_wagon.building.json), next to the Color of Madness comet shop. It sells every trinket of
  rarity circus_ringmaster that has a "shard" price, using that number as a price in prestige.

  The game only knows two store kinds, so ours is built as a copy of the comet store
  (ShardTrinketSupply: scrollable, saved per store id). While the game works on OUR store, a few game
  values are swapped and put back right after:
    store creation   our id -> a comet store object, renamed to our id
    panel creation   our store -> the scrollable comet panel
    stock            rarity circus_ringmaster instead of comet
    buy / can-afford currency prestige instead of shards; the gold price is ignored
    grid             prices shown in prestige, gold prices hidden
    art and layout   own background, character, switch button, price icon; fixed one-row layout
  All entry points are vtable slots (checked against the original value first), plus one call site
  for the currency icon loader.

  Mod files used (all optional, the comet art is used when one is missing):
    campaign/town/buildings/nomad_wagon/circus_trinket_supply.character_background.png
    campaign/town/buildings/nomad_wagon/circus_trinket_supply_character.png
    campaign/town/buildings/nomad_wagon/circus_trinket_supply_switch.png
    shared/estate/currency.prestige.exchange_icon.png
  overtime.ini: [unlock], [cards] (header text), [sound]. The stock is laid out as one row that
  scrolls left and right, in bracket cards (see "horizontal row" and "bracket cards" below).
*/
#include "overtime.h"

static const char SHOP_ID[]       = "circus_trinket_supply";
static const char SHOP_RARITY[]   = "circus_ringmaster";
static const char SHOP_CURRENCY[] = "prestige";

#define ART_BACKGROUND "campaign/town/buildings/nomad_wagon/circus_trinket_supply.character_background.png"
#define ART_CHARACTER  "campaign/town/buildings/nomad_wagon/circus_trinket_supply_character.png"
#define ART_SWITCH     "campaign/town/buildings/nomad_wagon/circus_trinket_supply_switch.png"
#define ART_PRICE_ICON "shared/estate/currency.prestige.exchange_icon.png"

/* vtable slots and their original functions */
#define RVA_SLOT_WAGON_STORE   0xE9C390   /* NomadWagon: Store *CreateStore(building, int id_hash) */
#define RVA_SLOT_STORE_DTOR    0xE9C3A8   /* ShardTrinketSupply: deleting destructor */
#define RVA_SLOT_STORE_STOCK   0xE9C3D0   /* ShardTrinketSupply: generate stock */
#define RVA_SLOT_PANEL         0xEBD878   /* NomadWagonDisplay: Panel *CreateStorePanel(?, store, ?) */
#define RVA_SLOT_BUY           0xEBD9B8   /* comet panel purchase lambda: (lambda, int *index) */
#define RVA_SLOT_AFFORD        0xEBD9F0   /* comet panel afford lambda: (this, result, entry**, item**) */
#define RVA_SLOT_PANEL_SHOW    0xEBD950   /* comet panel: PreChildrenShowInternal (builds the grid) */
#define RVA_SLOT_PANEL_CHAR    0xEBD968   /* comet panel: Texture *GetCharacterTexture(panel, out) */
#define RVA_SLOT_PANEL_SWITCH  0xEBD970   /* comet panel: Texture *GetSwitchTexture(panel, out) */
#define RVA_SLOT_WAGON_UPDATE  0xEBD848   /* NomadWagonDisplay: Update(display, float dt), every frame */
#define RVA_SLOT_WAGON_DRAW    0xEBD7E8   /* NomadWagonDisplay: draw (building screen base 0x66E9F0; background = building art node+0x88) */
#define RVA_SLOT_PANEL_UPDATE  0xEBD998   /* comet panel: Update(panel, float dt): wheel, scroll model, scrollbar */
#define RVA_FN_WAGON_STORE     0x547580
#define RVA_FN_STORE_DTOR      0x546FD0
#define RVA_FN_STORE_STOCK     0x547020
#define RVA_FN_PANEL           0x6940C0
#define RVA_FN_BUY             0x694770
#define RVA_FN_AFFORD          0x6943B0
#define RVA_FN_PANEL_SHOW      0x693540
#define RVA_FN_PANEL_CHAR      0x6934C0
#define RVA_FN_PANEL_SWITCH    0x693500
#define RVA_FN_WAGON_UPDATE    0x691360
#define RVA_FN_WAGON_DRAW      0x66E9F0
#define RVA_FN_PANEL_UPDATE    0x693EB0

/* horizontal row */
#define RVA_HSCROLL_STYLE      0x2BA6EC0  /* the game's horizontal ScrollBarWidget style (scrollbarleft/hmid/right) */
#define RVA_FN_SCROLL_STYLE    0x396490   /* ScrollBarWidget: load style (widget, style record) */
#define RVA_FN_SCROLL_LENGTH   0x3968C0   /* ScrollBarWidget: set length (widget, float) */
#define RVA_FN_SCROLL_DRAW     0x39B640   /* ScrollBarWidget: draw (widget, flags) */
#define RVA_FN_TRANSLATE       0x26C4A0   /* GUI: translate the current transform by (float[2]) */
#define RVA_XFORM_INDEX        0x11852F4  /* GUI transform stack: uint index */
#define RVA_XFORM_STACK        0x11854CC  /* GUI transform stack: 0x40-byte matrices */
#define RVA_XFORM_CURRENT      0x11852F8  /* GUI current transform (copy of the top) */
#define PANEL_SCROLL_POS       0xA0       /* float: current (smoothed) scroll */
#define PANEL_CONTENT_LEN      0x9C       /* float: content length */
#define PANEL_VIEW_LEN         0xA4       /* float: visible length */
#define PANEL_SCROLLBAR        0xB8       /* ScrollBarWidget (0x160 bytes) */
#define SCROLL_DIR_X           0x1D0      /* widget: float direction (1,0) horizontal, (0,1) vertical */
#define SCROLL_DIR_Y           0x1D4
#define SCROLL_LENGTH          0x1D8

/* unlock sets (overtime.ini [unlock]) */
#define RVA_TRINKET_LIBRARY    0x2C3C570  /* std::vector<TrinketRecord> (0x488 bytes each) */
#define TRINKET_RECORD_SIZE    0x488
#define TRINKET_ID_HASH        0x40
#define TRINKET_RARITY         0x338      /* int: rarity hash */
#define ITEM_SHARD             0xA0       /* ItemClass: "shard" price (our prestige price) */
#define RVA_FN_SPRITE_INIT     0x272790   /* GUI image widget parameters: init (0x360 bytes) */
#define RVA_FN_SPRITE_FREE     0x272950
#define RVA_FN_SPRITE_DRAW     0x274CA0   /* (kind 5 = image, params) */
#define RVA_FN_TEX_RESOLVE     0x25A040
#define RVA_FN_SET_COLOR       0x272BA0   /* (uint rgba) */
#define RVA_SPRITE_ANCHOR      0x2C3F4B0  /* value the game puts at params+0x18 for plain images */
#define ART_LOCK "campaign/town/buildings/nomad_wagon/circus_trinket_supply_lock.png"
#define ART_SHADE "campaign/town/buildings/nomad_wagon/circus_trinket_supply_shade.png"

/* bracket cards (overtime.ini [cards]) */
#define ART_CARD        "campaign/town/buildings/nomad_wagon/circus_trinket_supply_card.png"
#define ART_CARD_LOCKED "campaign/town/buildings/nomad_wagon/circus_trinket_supply_card_locked.png"
#define RVA_GRID_ITEM_CALL     0x7EA6CD   /* inventory grid draw (0x7E9F80): call that draws/handles one item */
#define RVA_FN_GRID_ITEM       0x7EBF70   /* char (0, entry, display index, ...6 more); runs in the item's transform */
#define RVA_CAVE_GRID_ITEM     0x7E4930

/* game values swapped while our store is used */
#define RVA_STORE_KIND_HASH    0x2B0F0A0  /* int: hash("shard_trinket_supply"), store factory */
#define RVA_PANEL_KIND_HASH    0x2BB2760  /* int: hash("shard_trinket_supply"), panel factory */
#define RVA_STOCK_RARITY       0x262CC78  /* int: hash("comet"), stock generation */
#define RVA_BUY_CURRENCY       0x2BB4060  /* int: hash("shard"), buy and afford */
#define RVA_GRID_CURRENCY      0x2C14430  /* item grid's static currency record { char name[64]; int hash; } */
#define RVA_COST_STYLE_ID      0x2C04A00  /* int: cost widget's own copy of hash("shard") (icon size/spacing) */
#define RVA_COMET_LAYOUT       0x2B8EA60  /* comet_layout record (0x34 bytes) */
#define RVA_COMET_GRID         0x2B8EAAC  /* comet_inventory_system_grid_layout record (0x18 bytes) */
#define RVA_BUILDING_ART       0x2B8CF68  /* std::map<building, art>; background Texture at node+0x88 */
#define RVA_PRICE_ICONS        0x2BFF7B0  /* std::map<currency, Texture>; Texture at node+0x68 */
#define RVA_ITEM_LIBRARY       0x118E0F8  /* std::vector<ItemClass*> */

/* game functions */
#define RVA_RESMGR_PTR         0x118DFD8  /* resource manager */
#define RVA_FN_TEX_CREATE      0x385ED0   /* (Texture *tmp, path, 0) */
#define RVA_FN_TEX_ASSIGN      0x24C500   /* (Texture *dst, Texture *src) */
#define RVA_FN_TEX_RELEASE     0x382860   /* (resmgr, Texture *) */
#define RVA_FN_TEX_COPY        0x24E6D0   /* (Texture *out, Texture *src) */
#define RVA_ICONS_CALL         0x3DF061   /* the single call to the currency icon loader */
#define RVA_FN_LOAD_ICONS      0x7BB9B0
#define RVA_CAVE_ICONS         0x3CC671

/* object layout */
#define STORE_NAME     0x20     /* char[64] */
#define STORE_HASH     0x60
#define STORE_INV      0x68     /* Inventory::System; slots vector begin/end at +0x08/+0x10 */
#define ENTRY_SIZE     0x5A8
#define ENTRY_TYPE     0x44
#define ENTRY_ID       0x88
#define ITEM_TYPE      0x40
#define ITEM_ID        0x84
#define ITEM_GOLD      0x9C
#define PANEL_STATE    0x58     /* int: non-zero while shown */
#define PANEL_STORE    0x80
#define WAGON_PANELS   0x260    /* std::vector<Panel*> */
#define LAYOUT_SIZE    0x34
#define GRID_SIZE      0x18

typedef struct { int a, b; void *p; } Texture;

static BYTE *(*o_store_factory)(void *building, int id_hash);
static void *(*o_store_dtor)(BYTE *self, UINT64 flags);
static void  (*o_store_stock)(BYTE *self);
static void *(*o_panel)(void *a1, BYTE *store, int a3);
static void  (*o_buy)(BYTE *lambda, int *index);
static BYTE *(*o_afford)(void *self, BYTE *result, void *entry_pp, BYTE **item_pp);
static void  (*o_panel_show)(BYTE *panel);
static void *(*o_panel_char)(BYTE *panel, void *out);
static void *(*o_panel_switch)(BYTE *panel, void *out);
static void  (*o_wagon_update)(BYTE *display, float dt);
static void  (*o_wagon_draw)(BYTE *display);
static void  (*o_panel_update)(BYTE *panel, float dt);

static BYTE *g_shop;    /* our live store object */

/* ---- store inventory: a fixed row of slots (999 for comet-type stores); empty slots have count 0 ---- */

static BYTE *shop_slots(int *count)
{
    *count = 0;
    if (!g_shop) return NULL;
    BYTE *b = *(BYTE **)(g_shop + STORE_INV + 8), *e = *(BYTE **)(g_shop + STORE_INV + 0x10);
    if (!b || e < b || (e - b) % ENTRY_SIZE || (e - b) / ENTRY_SIZE > 20000) return NULL;
    *count = (int)((e - b) / ENTRY_SIZE);
    return b;
}

static int shop_item_count(void)
{
    int n, items = 0;
    BYTE *p = shop_slots(&n);
    for (int i = 0; i < n; i++, p += ENTRY_SIZE) if (*(int *)p > 0) items++;
    return items;
}

static int shop_has_item(BYTE *item)
{
    int n;
    BYTE *p = shop_slots(&n);
    if (!item) return 0;
    for (int i = 0; i < n; i++, p += ENTRY_SIZE)
        if (*(int *)p > 0 && *(int *)(p + ENTRY_TYPE) == *(int *)(item + ITEM_TYPE) && *(int *)(p + ENTRY_ID) == *(int *)(item + ITEM_ID))
            return 1;
    return 0;
}

static int is_shop_panel(BYTE *panel) { return panel && g_shop && *(BYTE **)(panel + PANEL_STORE) == g_shop; }

/* ---- textures ---- */

static void tex_assign(Texture *dst, Texture *src) { ((void (*)(Texture *, Texture *))GAME(RVA_FN_TEX_ASSIGN))(dst, src); }

enum { ART_NOT_TRIED, ART_LOADED, ART_MISSING };

/* Loads a mod texture the way the game loads the comet art. */
static int load_texture(Texture *dst, const char *path)
{
    if (!game_file_exists(path)) {
        log_printf("Prestige shop: %s not found, using the comet art", path);
        return ART_MISSING;
    }
    Texture tmp = { 0, 0, 0 };
    ((void (*)(Texture *, const char *, int))GAME(RVA_FN_TEX_CREATE))(&tmp, path, 0);
    tex_assign(dst, &tmp);
    if (tmp.a >= 0 && tmp.b >= 0) {
        void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
        if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, &tmp);
    }
    return ART_LOADED;
}

typedef struct { const char *path; Texture tex; int state; } Art;
static Art g_background = { ART_BACKGROUND, { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_character  = { ART_CHARACTER,  { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_switch     = { ART_SWITCH,     { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_price_icon = { ART_PRICE_ICON, { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_lock       = { ART_LOCK,       { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_shade      = { ART_SHADE,      { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_card       = { ART_CARD,       { 0, -1, 0 }, ART_NOT_TRIED };
static Art g_card_locked = { ART_CARD_LOCKED, { 0, -1, 0 }, ART_NOT_TRIED };

static int art_ready(Art *art)
{
    if (art->state == ART_NOT_TRIED) art->state = load_texture(&art->tex, art->path);
    return art->state == ART_LOADED;
}

/* Called when the campaign closes (town_menu.c hk_unload_mods); the images load again when next needed. */
void shop_art_release(void)
{
    Art *const all[] = { &g_background, &g_character, &g_switch, &g_price_icon, &g_lock, &g_shade, &g_card, &g_card_locked };
    void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
    for (int i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        if (all[i]->state != ART_LOADED) continue;
        if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, &all[i]->tex);
        all[i]->tex.a = 0; all[i]->tex.b = -1; all[i]->tex.p = 0;
        all[i]->state = ART_NOT_TRIED;
    }
}

/* ---- unlock ranks ----
   Circus quests give circus dungeon XP ("completion_dungeon_xp": true in the mod's quest files). The
   XP keeps counting after the dungeon reaches its top level, so it is used directly as the prestige rank.
   A circus_ringmaster trinket's rank is its prestige price (1..69 in the mod, 1-3 trinkets each). A
   trinket needs circus XP >= its rank: until then it can't be bought and a lock icon is drawn over it. */

#define MAX_RANKED 512
static BYTE *g_ranked[MAX_RANKED];
static int g_ranked_count;

static BYTE **item_library(BYTE ***end)
{
    BYTE **lib = *(BYTE ***)GAME(RVA_ITEM_LIBRARY);
    *end = NULL;
    if (!lib || !lib[0] || lib[1] < lib[0]) return NULL;
    *end = (BYTE **)lib[1];
    return (BYTE **)lib[0];
}

static BYTE *trinket_record(UINT32 id)
{
    BYTE *b = *(BYTE **)GAME(RVA_TRINKET_LIBRARY), *e = *(BYTE **)GAME(RVA_TRINKET_LIBRARY + 8);
    if (!b || e < b || (e - b) % TRINKET_RECORD_SIZE) return NULL;
    for (BYTE *r = b; r < e; r += TRINKET_RECORD_SIZE)
        if (*(UINT32 *)(r + TRINKET_ID_HASH) == id) return r;
    return NULL;
}

/* Sorted list of all ringmaster trinkets (by price, then library order). The game reloads every item
   class when a campaign is loaded (returning from a raid, loading a save), so the list is rebuilt
   whenever the item library looks different, and when the store is created. */
static BYTE **g_ranked_lib, **g_ranked_lib_end, *g_ranked_first;
static UINT32 g_rank_generation;   /* +1 at every rebuild: item class pointers cached elsewhere are stale */

static void forget_ranks(void) { g_ranked_count = 0; g_ranked_lib = NULL; }

static void rank_trinkets(void)
{
    BYTE **end, **p = item_library(&end);
    if (!p) { g_ranked_count = 0; return; }
    if (g_ranked_count && p == g_ranked_lib && end == g_ranked_lib_end && p[0] == g_ranked_first) return;
    g_ranked_count = 0;
    g_ranked_lib = p; g_ranked_lib_end = end; g_ranked_first = p[0];
    UINT32 trinket = id_hash("trinket"), rarity = id_hash(SHOP_RARITY);
    int n = 0;
    for (; p < end && n < MAX_RANKED; p++) {
        BYTE *c = *p, *rec;
        if (!c || *(UINT32 *)(c + ITEM_TYPE) != trinket) continue;
        if (!(rec = trinket_record(*(UINT32 *)(c + ITEM_ID))) || *(UINT32 *)(rec + TRINKET_RARITY) != rarity) continue;
        int i = n++;
        while (i > 0 && *(int *)(g_ranked[i - 1] + ITEM_SHARD) > *(int *)(c + ITEM_SHARD)) { g_ranked[i] = g_ranked[i - 1]; i--; }
        g_ranked[i] = c;
    }
    g_ranked_count = n;
    g_rank_generation++;
}

/* [unlock] enabled, read when the prestige shop is opened (see apply_layout) */
static int g_unlock_on = 1;

/* Prestige rank of a trinket class: its prestige price, or 0 if it isn't a ringmaster trinket. */
static int unlock_rank(BYTE *cls)
{
    rank_trinkets();
    for (int i = 0; i < g_ranked_count; i++)
        if (g_ranked[i] == cls) { int price = *(int *)(cls + ITEM_SHARD); return price > 0 ? price : 1; }
    return 0;
}

static int class_locked(BYTE *cls)
{
    if (!cls || !g_unlock_on) return 0;
    int rank = unlock_rank(cls);
    return rank > 0 && rank > circus_xp();
}

static BYTE *entry_class(BYTE *entry)
{
    BYTE **end, **p = item_library(&end);
    for (; p && p < end; p++)
        if (*p && *(int *)(*p + ITEM_TYPE) == *(int *)(entry + ENTRY_TYPE) && *(int *)(*p + ITEM_ID) == *(int *)(entry + ENTRY_ID))
            return *p;
    return NULL;
}

/* ---- items for sale ----
   The trinkets for sale (slots with a count), in slot order, with their item class. Read every time the
   shop is updated or drawn, but the classes are looked up in the item library only when the stock changed
   (the slots are compared with the last read, which is cheap). Ranks are not cached: the ranked list can
   still be empty the first time (see rank_trinkets). */

#define MAX_SALE 1024
typedef struct { int type, id; BYTE *cls; } SaleItem;
static SaleItem g_sale[MAX_SALE];
static int g_sale_count;

static void read_sale(void)
{
    int n, k = 0;
    static UINT32 generation;
    rank_trinkets();
    if (generation != g_rank_generation) {   /* item classes were reloaded: drop the cached classes */
        generation = g_rank_generation;
        memset(g_sale, 0, sizeof(g_sale));
    }
    BYTE *slot = shop_slots(&n);
    for (int s = 0; s < n && k < MAX_SALE; s++, slot += ENTRY_SIZE) {
        if (*(int *)slot <= 0) continue;
        SaleItem *it = &g_sale[k++];
        int type = *(int *)(slot + ENTRY_TYPE), id = *(int *)(slot + ENTRY_ID);
        if (it->cls && it->type == type && it->id == id) continue;   /* same item as last time */
        it->type = type;
        it->id = id;
        it->cls = entry_class(slot);
    }
    g_sale_count = k;
}

static void reset_sale(void)
{
    memset(g_sale, 0, sizeof(g_sale));
    g_sale_count = 0;
}

/* ---- store hooks ---- */

static BYTE *hk_store_factory(void *building, int hash)
{
    if ((UINT32)hash != id_hash(SHOP_ID)) return o_store_factory(building, hash);
    BYTE *store = o_store_factory(building, *(int *)GAME(RVA_STORE_KIND_HASH));
    if (!store) { log_printf("Prestige shop: the game did not create the store"); return NULL; }
    for (int i = 0; i < 64; i++) store[STORE_NAME + i] = 0;
    str_copy((char *)store + STORE_NAME, SHOP_ID, 64);
    *(int *)(store + STORE_HASH) = hash;
    g_shop = store;
    reset_sale();
    forget_ranks();
    return store;
}

static void *hk_store_dtor(BYTE *self, UINT64 flags)
{
    if (self && self == g_shop) { g_shop = NULL; reset_sale(); forget_ranks(); }
    return o_store_dtor(self, flags);
}

static void hk_store_stock(BYTE *self)
{
    if (!self || self != g_shop) { o_store_stock(self); return; }
    int *rarity = (int *)GAME(RVA_STOCK_RARITY);
    int saved = *rarity;
    *rarity = (int)id_hash(SHOP_RARITY);
    /* The game sorts the new stock by price with an unstable sort, so trinkets of equal price could come
       out in any order. While it sorts, every ringmaster trinket gets its unlock order as a unique price:
       the shop row then follows the rank order exactly (two trinkets of one rank stay side by side). */
    static int prices[MAX_RANKED];
    rank_trinkets();
    for (int i = 0; i < g_ranked_count; i++) { prices[i] = *(int *)(g_ranked[i] + ITEM_SHARD); *(int *)(g_ranked[i] + ITEM_SHARD) = i + 1; }
    o_store_stock(self);
    for (int i = 0; i < g_ranked_count; i++) *(int *)(g_ranked[i] + ITEM_SHARD) = prices[i];
    *rarity = saved;
}

static void *hk_panel(void *a1, BYTE *store, int a3)
{
    if (!store || store != g_shop) return o_panel(a1, store, a3);
    int *kind = (int *)GAME(RVA_PANEL_KIND_HASH);
    int saved = *kind;
    *kind = (int)id_hash(SHOP_ID);
    void *panel = o_panel(a1, store, a3);
    *kind = saved;
    if (!panel) log_printf("Prestige shop: panel creation failed");
    return panel;
}

/* The estate bar plays its buy sound only for gold and shards, so prestige purchases play their own:
   overtime.ini [sound] buy = <FMOD event> ("none" = silent). */
static void play_buy_sound(void)
{
    char event[128];
    config_string("sound", "buy", "/town/booth_door", event, sizeof(event));
    play_sound(event);
}

static void hk_buy(BYTE *lambda, int *index)
{
    BYTE *inventory = lambda ? *(BYTE **)(lambda + 8) : NULL;
    if (!g_shop || inventory != g_shop + STORE_INV) { o_buy(lambda, index); return; }
    static int counts[1024];                     /* slot counts and ids before the purchase: */
    static UINT32 ids[1024];                     /* a sold-out slot is emptied, id included */
    int n, saved_n;
    BYTE *slot = shop_slots(&n);
    saved_n = n < 1024 ? n : 1024;
    for (int i = 0; i < saved_n; i++) { counts[i] = *(int *)(slot + i * ENTRY_SIZE); ids[i] = *(UINT32 *)(slot + i * ENTRY_SIZE + ENTRY_ID); }
    int *currency = (int *)GAME(RVA_BUY_CURRENCY);
    int saved = *currency, before = shop_item_count();
    *currency = (int)id_hash(SHOP_CURRENCY);
    o_buy(lambda, index);
    *currency = saved;
    if (shop_item_count() >= before) return;
    play_buy_sound();
    slot = shop_slots(&n);                       /* the bought trinket comes back after a party wipe */
    for (int i = 0; slot && i < saved_n && i < n; i++)
        if (*(int *)(slot + i * ENTRY_SIZE) < counts[i]) { trinket_return_record(ids[i]); break; }
}

static BYTE *hk_afford(void *self, BYTE *result, void *entry_pp, BYTE **item_pp)
{
    BYTE *item = item_pp ? *item_pp : NULL;
    if (!shop_has_item(item)) return o_afford(self, result, entry_pp, item_pp);
    int *currency = (int *)GAME(RVA_BUY_CURRENCY);
    int saved = *currency, gold = *(int *)(item + ITEM_GOLD);
    *currency = (int)id_hash(SHOP_CURRENCY);
    *(int *)(item + ITEM_GOLD) = 0;               /* the comet check also wants gold >= gold price */
    BYTE *r = o_afford(self, result, entry_pp, item_pp);
    *(int *)(item + ITEM_GOLD) = gold;
    *currency = saved;
    if (r && class_locked(item)) r[0x40] = 0;    /* result: char message[64]; bool ok; buying checks it too */
    return r;
}

/* ---- layout (fixed values set each time the prestige shop is shown) ---- */

static BYTE g_layout_saved[LAYOUT_SIZE], g_grid_saved[GRID_SIZE];
static int g_layout_ours;
static void read_card_config(void);
static void layout_cards(void);
static int g_card_count;
static float g_cards_width;

static void apply_layout(int ours)
{
    BYTE *L = GAME(RVA_COMET_LAYOUT), *G = GAME(RVA_COMET_GRID);
    if (ours == g_layout_ours) return;
    if (ours) {
        for (int i = 0; i < LAYOUT_SIZE; i++) g_layout_saved[i] = L[i];
        for (int i = 0; i < GRID_SIZE; i++) g_grid_saved[i] = G[i];
        /* positions fixed for the one-row prestige shop (currency and scroll threshold keep the comet values) */
        *(float *)(L + 0x14) = -310; *(float *)(L + 0x18) = 507;    /* inventory grid position (37 lower: the arena prize box height) */
        *(float *)(L + 0x1C) = 1115; *(float *)(L + 0x20) = 290;    /* inventory grid size */
        *(float *)(L + 0x2C) = 0;    *(float *)(L + 0x30) = -18;    /* scrollbar offset */
        *(int *)(G + 0x00) = 1;   /* one row: columns are faked per call below */
        *(float *)(G + 0x04) = 0;    *(float *)(G + 0x08) = 78;     /* grid start position */
        *(float *)(G + 0x0C) = 78;   *(float *)(G + 0x10) = 180;    /* item spacing */
        g_unlock_on = config_int("unlock", "enabled", 1) != 0;
        read_card_config();
    } else {
        for (int i = 0; i < LAYOUT_SIZE; i++) L[i] = g_layout_saved[i];
        for (int i = 0; i < GRID_SIZE; i++) G[i] = g_grid_saved[i];
    }
    g_layout_ours = ours;
}

/* The game loads currency.<id>.exchange_icon.png (the price icon) only for shards. */
static void apply_price_icon(void)
{
    if (!art_ready(&g_price_icon)) return;
    BYTE *node = map_find(*(BYTE **)GAME(RVA_PRICE_ICONS), id_hash(SHOP_CURRENCY), 0x60);
    if (!node) return;
    Texture *t = (Texture *)(node + 0x68);
    if (t->a != g_price_icon.tex.a || t->b != g_price_icon.tex.b) tex_assign(t, &g_price_icon.tex);
}

static Texture g_background_saved = { 0, -1, 0 };
static int g_background_ours;

static void apply_background(int ours)
{
    if (ours && !art_ready(&g_background)) return;
    if (ours == g_background_ours) return;
    BYTE *node = map_find(*(BYTE **)GAME(RVA_BUILDING_ART), id_hash("nomad_wagon"), 0x60);
    if (!node) return;
    Texture *t = (Texture *)(node + 0x88);
    if (ours) { tex_assign(&g_background_saved, t); tex_assign(t, &g_background.tex); }
    else tex_assign(t, &g_background_saved);
    g_background_ours = ours;
}

/* ---- horizontal row ----
   The comet panel only scrolls vertically: content = ceil(items / columns) * offset.y, the grid is
   shifted by -scroll on y, and its ScrollBarWidget is vertical. Our panel:
     update  sees columns = 1 and offset.y = offset.x, and a view length of grid_size.x, so the scroll
             model (mouse wheel, clamping, smoothing) works on the row's width;
     draw    sees an unlimited column count (one row, so the vertical scroll stays off) and
             start_pos.x - scroll, which slides the row under the grid's clip rect;
     scrollbar is switched to the game's horizontal style and drawn by us at
             inventory_grid_pos + scroll_bar_offset, with length inventory_grid_size.x. */

#define LAYOUT_GRID_POS_X  0x14
#define LAYOUT_GRID_POS_Y  0x18
#define LAYOUT_GRID_SIZE_X 0x1C
#define LAYOUT_SCROLLBAR_X 0x2C
#define LAYOUT_SCROLLBAR_Y 0x30
#define GRID_COLUMNS       0x00
#define GRID_START_X       0x04
#define GRID_OFFSET_X      0x0C
#define GRID_OFFSET_Y      0x10

static int horizontal_active(BYTE *panel) { return g_layout_ours && is_shop_panel(panel); }

/* Turns the panel's scrollbar horizontal and keeps its length at the grid width. The panel is our
   store's own, so it never needs turning back. */
static void set_scrollbar_horizontal(BYTE *panel)
{
    BYTE *w = panel + PANEL_SCROLLBAR;
    float *dx = (float *)(w + SCROLL_DIR_X), *dy = (float *)(w + SCROLL_DIR_Y);
    if (!(*dx == 1.0f && *dy == 0.0f)) {
        BYTE *style = GAME(RVA_HSCROLL_STYLE);
        if (!str_equal((const char *)style, "shared/widgets/scrollbarleft.png")) {
            static int warned;
            if (!warned) { warned = 1; log_printf("Prestige shop: horizontal scrollbar style not found, keeping it vertical"); }
            return;
        }
        *dx = 1.0f;
        *dy = 0.0f;
        ((void (*)(BYTE *, BYTE *))GAME(RVA_FN_SCROLL_STYLE))(w, style);
    }
    float len = *(float *)(GAME(RVA_COMET_LAYOUT) + LAYOUT_GRID_SIZE_X);
    if (*(float *)(w + SCROLL_LENGTH) != len) ((void (*)(BYTE *, float))GAME(RVA_FN_SCROLL_LENGTH))(w, len);
}

static void hk_panel_update(BYTE *panel, float dt)
{
    if (!horizontal_active(panel)) { o_panel_update(panel, dt); return; }
    set_scrollbar_horizontal(panel);
    BYTE *L = GAME(RVA_COMET_LAYOUT), *G = GAME(RVA_COMET_GRID);
    int columns = *(int *)(G + GRID_COLUMNS);
    float row = *(float *)(G + GRID_OFFSET_Y);
    *(int *)(G + GRID_COLUMNS) = 1;
    layout_cards();
    *(float *)(G + GRID_OFFSET_Y) = g_cards_width / (g_card_count > 0 ? g_card_count : 1);
    *(float *)(panel + PANEL_VIEW_LEN) = *(float *)(L + LAYOUT_GRID_SIZE_X);
    o_panel_update(panel, dt);
    *(int *)(G + GRID_COLUMNS) = columns;
    *(float *)(G + GRID_OFFSET_Y) = row;
}

/* GUI transform stack: push a copy of the top, moved by (x, y); pop restores the previous one. */
static void push_translate(float x, float y)
{
    UINT32 *index = (UINT32 *)GAME(RVA_XFORM_INDEX);
    BYTE *stack = GAME(RVA_XFORM_STACK);
    memcpy(stack + (*index + 1) * 0x40, stack + *index * 0x40, 0x40);
    (*index)++;
    float xy[2] = { x, y };
    ((void (*)(float *))GAME(RVA_FN_TRANSLATE))(xy);
}

static void pop_transform(void)
{
    UINT32 *index = (UINT32 *)GAME(RVA_XFORM_INDEX);
    (*index)--;
    memcpy(GAME(RVA_XFORM_CURRENT), GAME(RVA_XFORM_STACK) + *index * 0x40, 0x40);
}

/* Draws the scrollbar at a panel position, like the game does for the vertical one. */
static void draw_scrollbar(BYTE *panel, float x, float y)
{
    push_translate(x, y);
    ((void (*)(BYTE *, UINT32))GAME(RVA_FN_SCROLL_DRAW))(panel + PANEL_SCROLLBAR, 1);
    pop_transform();
}

/* Draws a texture at its own size with its top-left corner at (x, y), the way the item grid draws
   its background image. colour is multiplied in (0xAABBGGRR). */
static void draw_image_coloured(Texture *tex, float x, float y, UINT32 colour)
{
    static BYTE params[0x400];
    Texture tmp = { 0, -1, 0 };
    memset(params, 0, sizeof(params));
    push_translate(x, y);
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_INIT))(params);
    ((void (*)(Texture *, Texture *))GAME(RVA_FN_TEX_COPY))(&tmp, tex);
    tex_assign((Texture *)(params + 0x40), &tmp);
    if (tmp.a >= 0 && tmp.b >= 0) {
        void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
        if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, &tmp);
    }
    *(UINT64 *)(params + 0x18) = *(UINT64 *)GAME(RVA_SPRITE_ANCHOR);
    ((void (*)(BYTE *))GAME(RVA_FN_TEX_RESOLVE))(params + 0x40);
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(colour);
    ((void (*)(int, BYTE *))GAME(RVA_FN_SPRITE_DRAW))(5, params);
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_FREE))(params);
    if (colour != 0xFFFFFFFF) ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(0xFFFFFFFF);
    pop_transform();
}

static void draw_image(Texture *tex, float x, float y) { draw_image_coloured(tex, x, y, 0xFFFFFFFF); }

/* ---- locked trinket shade ----
   The item draw sets its own colour, so a locked slot is darkened like the arena prize box: a black
   80x152 image (the 72x144 slot plus its frame) drawn over it at SHADE_COLOUR, then the lock. */

#define SHADE_COLOUR 0xD8000000   /* black, about 85% opaque */

/* ---- bracket cards ----
   In the horizontal row, trinkets of the same rank share a card (prize booth art, like the Butcher's
   Circus prize box): one or two trinkets centred on it. Only trinkets still for sale are laid out, so a
   sold-out rank has no card and the cards after it move up. Locked ranks use the grey card.
   The grid draws item k at row start + k * offset.x inside its own transform and handles the mouse in
   the same call (0x7EBF70). While our grid is drawn, that call is redirected: it draws the card before
   the first trinket of a rank, then moves the trinket to its card position, so hover and buying follow.
   The update hook gives the scroll model the row width with the cards (offset.y = width / items). */

#define CARD_WIDTH   330.0f
#define CARD_Y       -70.0f   /* card top, relative to the trinket */
#define ITEM_WIDTH   72.0f
#define ITEM_GAP     10.0f
#define LOCK_Y       34.0f    /* lock icon, relative to the trinket */

/* Header text ("Prestige Level N") on each card. Text uses the image params block with draw kind 7
   (0x2783B0): +0x18 position, +0x130 = +inf (no wrap), +0x140 alignment (the game uses 0, 1 and 4).
   The font is the global current font, looked up by font_ref id hash (0x271310); colour by colour id. */
#define RVA_FN_TEXT_DRAW     0x2783B0
#define RVA_FN_FONT_FIND     0x271310
#define RVA_FN_SET_COLOUR_ID 0x272C50
#define RVA_CURRENT_FONT     0x2622CD8
static char g_header_key[64];
static char g_header[64], g_header_font[64], g_header_colour[64], g_header_colour_locked[64];
#define HEADER_X     165.0f   /* card centre */
#define HEADER_Y     12.0f
#define HEADER_ALIGN 1        /* centred */

static void draw_text(const char *text, float x, float y, const char *font, const char *colour)
{
    static BYTE params[0x400];
    BYTE *f = ((BYTE *(*)(UINT32))GAME(RVA_FN_FONT_FIND))(id_hash(font));
    if (!f) return;
    BYTE **current = (BYTE **)GAME(RVA_CURRENT_FONT), *saved = *current;
    *current = f;
    memset(params, 0, sizeof(params));
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_INIT))(params);
    *(float *)(params + 0x18) = x;
    *(float *)(params + 0x1C) = y;
    *(UINT32 *)(params + 0x130) = 0x7F800000;
    *(int *)(params + 0x140) = HEADER_ALIGN;
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOUR_ID))(id_hash(colour));
    ((void (*)(BYTE *, const char *))GAME(RVA_FN_TEXT_DRAW))(params, text);
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_FREE))(params);
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(0xFFFFFFFF);
    *current = saved;
}

/* The header string (localized [cards] header_key, else [cards] header), its first %d or %u = n */
static void format_header(char *out, int size, int n)
{
    char digits[12];
    int d = 0, o = 0;
    const char *fmt = game_string(g_header_key);
    if (!fmt) fmt = g_header;
    do { digits[d++] = (char)('0' + n % 10); n /= 10; } while (n && d < 11);
    for (const char *s = fmt; *s && o < size - 1; s++) {
        if (s[0] == '%' && (s[1] == 'd' || s[1] == 'u') && d) { while (d && o < size - 1) out[o++] = digits[--d]; s++; }
        else out[o++] = *s;
    }
    out[o] = 0;
}

static void read_card_config(void)
{
    config_string("cards", "header_key", "str_circus_prestige_level", g_header_key, sizeof(g_header_key));
    config_string("cards", "header", "Prestige Level %d", g_header, sizeof(g_header));
    config_string("cards", "header_font", "town_roster_number", g_header_font, sizeof(g_header_font));   /* ubuntu_medium, as the arena prize box */
    config_string("cards", "header_colour", "notable", g_header_colour, sizeof(g_header_colour));
    config_string("cards", "header_colour_locked", "neutral", g_header_colour_locked, sizeof(g_header_colour_locked));
}

typedef struct { float x, card_x; int first, locked, rank; } CardItem;
#define MAX_CARD_ITEMS 1024
static CardItem g_card_items[MAX_CARD_ITEMS];
static int g_cards_drawing;
static float g_item_pitch;

/* Positions (relative to the row start) of the trinkets for sale, in grid order. */
static void layout_cards(void)
{
    static int rank[MAX_CARD_ITEMS];
    int k = 0, reached = circus_xp();
    read_sale();
    for (; k < g_sale_count && k < MAX_CARD_ITEMS; k++) rank[k] = unlock_rank(g_sale[k].cls);
    g_card_count = k;
    float card_x = 0;
    for (int i = 0; i < k; ) {
        int j = i + 1;
        while (j < k && rank[i] > 0 && rank[j] == rank[i]) j++;
        float used = (j - i) * ITEM_WIDTH + (j - i - 1) * ITEM_GAP;
        float x = card_x + (CARD_WIDTH - used) * 0.5f - 5;   /* the arena prize box sits trinkets 5 px left of centre */
        for (int t = i; t < j; t++, x += ITEM_WIDTH + ITEM_GAP) {
            g_card_items[t].x = x;
            g_card_items[t].card_x = card_x;
            g_card_items[t].first = t == i;
            g_card_items[t].rank = rank[i];
            g_card_items[t].locked = g_unlock_on && rank[i] > reached;
        }
        card_x += CARD_WIDTH;
        i = j;
    }
    g_cards_width = card_x;
}

typedef char (*GridItemFn)(void *, BYTE *, UINT64, UINT64, UINT64, UINT64, UINT64, UINT64, UINT64);

static char hk_grid_item(void *a, BYTE *entry, UINT64 index, UINT64 r9, UINT64 s5, UINT64 s6, UINT64 s7, UINT64 s8, UINT64 s9)
{
    GridItemFn original = (GridItemFn)GAME(RVA_FN_GRID_ITEM);
    int k = (int)(UINT32)index;
    if (!g_cards_drawing || k >= g_card_count) return original(a, entry, index, r9, s5, s6, s7, s8, s9);

    CardItem *it = &g_card_items[k];
    float grid_x = k * g_item_pitch;          /* where the grid put this item */
    if (it->first) {
        Art *art = it->locked && art_ready(&g_card_locked) ? &g_card_locked : &g_card;
        float cx = it->card_x - grid_x, cy = CARD_Y;
        if (art_ready(art)) draw_image(&art->tex, cx, cy);
        if ((g_header[0] || g_header_key[0]) && it->rank > 0) {
            char text[96];
            format_header(text, sizeof(text), it->rank);
            draw_text(text, cx + HEADER_X, cy + HEADER_Y, g_header_font,
                      it->locked ? g_header_colour_locked : g_header_colour);
        }
    }
    push_translate(it->x - grid_x, 0);
    char r = original(a, entry, index, r9, s5, s6, s7, s8, s9);
    if (it->locked) {   /* darkened trinket, lock on top */
        if (art_ready(&g_shade)) draw_image_coloured(&g_shade.tex, -4, -4, SHADE_COLOUR);   /* 80x152: covers the frame too */
        if (art_ready(&g_lock)) draw_image(&g_lock.tex, 0, LOCK_Y);
    }
    pop_transform();
    return r;
}

/* ---- panel hooks ---- */

#define MAX_HIDDEN_PRICES 1024

static void hk_panel_show(BYTE *panel)
{
    if (!is_shop_panel(panel)) { apply_layout(0); o_panel_show(panel); return; }
    apply_layout(1);

    /* show prices in prestige: rename the grid's "shard" currency record while the grid is built */
    BYTE *rec = GAME(RVA_GRID_CURRENCY), saved[0x44];
    int rec_ok = str_equal((const char *)rec, "shard") && *(UINT32 *)(rec + 0x40) == id_hash("shard");
    if (rec_ok) {
        for (int i = 0; i < 0x44; i++) { saved[i] = rec[i]; if (i < 0x40) rec[i] = 0; }
        str_copy((char *)rec, SHOP_CURRENCY, 0x40);
        *(UINT32 *)(rec + 0x40) = id_hash(SHOP_CURRENCY);
    }
    /* hide the gold prices of our items (static arrays: no stack probe without a CRT) */
    static BYTE *items[MAX_HIDDEN_PRICES];
    static int gold[MAX_HIDDEN_PRICES];
    int hidden = 0;
    read_sale();
    for (int i = 0; i < g_sale_count && hidden < MAX_HIDDEN_PRICES; i++) {
        BYTE *c = g_sale[i].cls;
        if (c && *(int *)(c + ITEM_GOLD)) { items[hidden] = c; gold[hidden] = *(int *)(c + ITEM_GOLD); *(int *)(c + ITEM_GOLD) = 0; hidden++; }
    }

    /* one row of bracket cards, slid by the scroll */
    BYTE *L = GAME(RVA_COMET_LAYOUT), *G = GAME(RVA_COMET_GRID);
    int columns = *(int *)(G + GRID_COLUMNS);
    float start_x = *(float *)(G + GRID_START_X);
    *(int *)(G + GRID_COLUMNS) = 0x7FFFFFFF;
    *(float *)(G + GRID_START_X) = start_x - *(float *)(panel + PANEL_SCROLL_POS);

    /* The cost widget gives shards their own icon size and spacing (comet shop look). Every price and
       tooltip cost of the grid is built inside this draw (grid 0x7E9F80 > item 0x7EBF70 > tooltip
       0x7E8050 > cost 0x7C9CF0), so that check points at prestige only for this call. */
    UINT32 *cost_style = (UINT32 *)GAME(RVA_COST_STYLE_ID), cost_saved = *cost_style;
    *cost_style = id_hash(SHOP_CURRENCY);

    layout_cards();
    g_item_pitch = *(float *)(G + GRID_OFFSET_X);
    g_cards_drawing = 1;
    o_panel_show(panel);
    g_cards_drawing = 0;
    *cost_style = cost_saved;

    *(int *)(G + GRID_COLUMNS) = columns;
    *(float *)(G + GRID_START_X) = start_x;
    if (*(float *)(panel + PANEL_CONTENT_LEN) > *(float *)(panel + PANEL_VIEW_LEN) + 1.0f)
        draw_scrollbar(panel, *(float *)(L + LAYOUT_GRID_POS_X) + *(float *)(L + LAYOUT_SCROLLBAR_X),
                              *(float *)(L + LAYOUT_GRID_POS_Y) + *(float *)(L + LAYOUT_SCROLLBAR_Y));

    while (hidden > 0) { hidden--; *(int *)(items[hidden] + ITEM_GOLD) = gold[hidden]; }
    if (rec_ok) for (int i = 0; i < 0x44; i++) rec[i] = saved[i];
}

static void *panel_texture(BYTE *panel, void *out, Art *art, void *(*original)(BYTE *, void *))
{
    if (!is_shop_panel(panel) || !art_ready(art)) return original(panel, out);
    ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_COPY))(out, &art->tex);
    return out;
}
static void *hk_panel_char(BYTE *panel, void *out)   { return panel_texture(panel, out, &g_character, o_panel_char); }
static void *hk_panel_switch(BYTE *panel, void *out) { return panel_texture(panel, out, &g_switch, o_panel_switch); }

/* Whether the prestige shop panel is the one shown in the wagon. */
static int wagon_shows_ours(BYTE *display)
{
    if (!display || !g_shop) return 0;
    BYTE **b = *(BYTE ***)(display + WAGON_PANELS), **e = *(BYTE ***)(display + WAGON_PANELS + 8);
    if (b && e >= b && e - b <= 16)
        for (BYTE **p = b; p < e; p++)
            if (*p && *(BYTE **)(*p + PANEL_STORE) == g_shop && *(int *)(*p + PANEL_STATE) != 0) return 1;
    return 0;
}

static void hk_wagon_update(BYTE *display, float dt)
{
    /* preload while another shop is shown, so the first switch to ours doesn't flicker */
    if (g_shop) { art_ready(&g_background); art_ready(&g_character); art_ready(&g_lock); art_ready(&g_shade); art_ready(&g_card); art_ready(&g_card_locked); }

    apply_layout(wagon_shows_ours(display));
    o_wagon_update(display, dt);
}

/* The prestige background is swapped in only while the wagon draws, so it is never left in place when
   the wagon closes on the prestige shop (otherwise it would show for one frame when the wagon is reopened). */
static void hk_wagon_draw(BYTE *display)
{
    int ours = wagon_shows_ours(display);
    if (ours) apply_background(1);
    o_wagon_draw(display);
    if (ours) apply_background(0);
}

/* Currency icons are reloaded by one game function; after it runs, prestige gets its price icon. */
static void hk_load_icons(UINT64 a, UINT64 b, UINT64 c, UINT64 d)
{
    ((void (*)(UINT64, UINT64, UINT64, UINT64))GAME(RVA_FN_LOAD_ICONS))(a, b, c, d);
    g_price_icon.state = ART_NOT_TRIED;   /* textures were reloaded */
    apply_price_icon();
}

/* ---- install ---- */

static const VtableHook SHOP_HOOKS[] = {
    { RVA_SLOT_WAGON_STORE,  RVA_FN_WAGON_STORE,  (void *)hk_store_factory, (void **)&o_store_factory },
    { RVA_SLOT_STORE_DTOR,   RVA_FN_STORE_DTOR,   (void *)hk_store_dtor,    (void **)&o_store_dtor },
    { RVA_SLOT_STORE_STOCK,  RVA_FN_STORE_STOCK,  (void *)hk_store_stock,   (void **)&o_store_stock },
    { RVA_SLOT_PANEL,        RVA_FN_PANEL,        (void *)hk_panel,         (void **)&o_panel },
    { RVA_SLOT_BUY,          RVA_FN_BUY,          (void *)hk_buy,           (void **)&o_buy },
    { RVA_SLOT_AFFORD,       RVA_FN_AFFORD,       (void *)hk_afford,        (void **)&o_afford },
    { RVA_SLOT_PANEL_SHOW,   RVA_FN_PANEL_SHOW,   (void *)hk_panel_show,    (void **)&o_panel_show },
    { RVA_SLOT_PANEL_CHAR,   RVA_FN_PANEL_CHAR,   (void *)hk_panel_char,    (void **)&o_panel_char },
    { RVA_SLOT_PANEL_SWITCH, RVA_FN_PANEL_SWITCH, (void *)hk_panel_switch,  (void **)&o_panel_switch },
    { RVA_SLOT_WAGON_UPDATE, RVA_FN_WAGON_UPDATE, (void *)hk_wagon_update,  (void **)&o_wagon_update },
    { RVA_SLOT_WAGON_DRAW,   RVA_FN_WAGON_DRAW,   (void *)hk_wagon_draw,    (void **)&o_wagon_draw },
    { RVA_SLOT_PANEL_UPDATE, RVA_FN_PANEL_UPDATE, (void *)hk_panel_update,  (void **)&o_panel_update },
};
#define SHOP_HOOK_COUNT ((int)(sizeof(SHOP_HOOKS) / sizeof(SHOP_HOOKS[0])))

PatchResult shop_install(void)
{
    return hook_vtable(SHOP_HOOKS, SHOP_HOOK_COUNT);
}

PatchResult shop_cards_install(void)
{
    static const DWORD sites[1] = { RVA_GRID_ITEM_CALL };
    return redirect_calls(sites, 1, RVA_FN_GRID_ITEM, RVA_CAVE_GRID_ITEM, (const void *)hk_grid_item);
}

PatchResult shop_icons_install(void)
{
    static const DWORD sites[1] = { RVA_ICONS_CALL };
    return redirect_calls(sites, 1, RVA_FN_LOAD_ICONS, RVA_CAVE_ICONS, (const void *)hk_load_icons);
}

#ifdef OVERTIME_SELFTEST
/* For the self-test: slot RVAs, original RVAs and hook addresses in table order. */
void shop_hook_list(void **out, int *count)
{
    for (int i = 0; i < SHOP_HOOK_COUNT; i++) {
        out[3 * i + 0] = (void *)(ULONG_PTR)SHOP_HOOKS[i].slot_rva;
        out[3 * i + 1] = (void *)(ULONG_PTR)SHOP_HOOKS[i].original_rva;
        out[3 * i + 2] = SHOP_HOOKS[i].hook;
    }
    *count = SHOP_HOOK_COUNT;
}
#endif
