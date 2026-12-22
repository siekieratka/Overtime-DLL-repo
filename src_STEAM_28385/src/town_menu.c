/* Town banner building: a clickable banner over the estate crest that opens a building screen.

   The game's buildings come from a registry (TownDefinition::BuildDefinitions, 0x404B00):
   std::map<BuildingType, { std::function<Building::Base*()>, std::function<BuildingDisplay*()> }>.
   The game's building types are fixed globals; ours ("circus_banner", hamlet layer) lives in the DLL.
   After the registry is built we add it with the game's own empty building (Building::Empty) and empty
   building screen (EmptyBuildingDisplay). The town then loads circus_banner_layout for it, creates
   its screen and opens it like any building (hover, click, zoom, fades). Hover text: town_name_<id>
   and str_<id>_summary. The game's type lookup by id (0x405DC0) doesn't know our type; its four users
   (activity log, upgrade trees) skip unknown types.

   The town only creates building pictures for a fixed list, so after TownDisplay::CreatePanels we add
   our picture ourselves. Its layout is drawn as GUI (draw_as_gui, like the arena banner), so the
   game draws no sprite: the banner layers are drawn by us right after the estate nameplate (every frame,
   zooms included), at a fixed spot in the top-left corner; the mod's nameplate has no crest. The hover box
   and hover name are moved there too.

   Inside the empty screen we draw, at the arena designer's positions, a preview, a column of section icons,
   a grid of piece cards and Apply All. Picks show only in the preview until Apply All puts them on the town
   banner; reopening the menu starts again from the applied banner. Cards sit on their rarity frame and show
   a tooltip (unlock, name, rarity) on hover; the grid scrolls like the arena designer's (wheel, arrows, pip). */
#include "overtime.h"

/* building registry */
#define RVA_FN_BUILD_DEFS      0x404B00   /* TownDefinition::BuildDefinitions() */
#define RVA_BUILD_DEFS_CALL    0x3EC6CD   /* its only call */
#define RVA_CAVE_BUILD_DEFS    0x3F3C71
#define RVA_FN_UNLOAD_MODS     0x3F1700   /* (campaign): unmounts the profile's mods, reloads their files that are still in use */
#define RVA_UNLOAD_MODS_CALL   0x3D3B30   /* its only call, in the campaign unload; the town is gone by then */
#define RVA_CAVE_UNLOAD_MODS   0x3CDA12
#define RVA_FN_REGISTRY_AT     0x406780   /* map operator[]: (unused, void **result, BuildingType *) -> result */
#define REGISTRY_ENTRY         0x78       /* node: { function base (0x40); function display (0x40) } */
#define FUNCTION_IMPL          0x38       /* std::function: impl pointer after 0x38 bytes of storage */
#define TYPE_NAME_SIZE         0x40       /* BuildingType: char name[64], hash, int layer (0 = hamlet), flags */
#define TYPE_SIZE              0x54
#define TYPE_HASH              0x40
#define TYPE_LAYER             0x44
#define TYPE_FLAGS             0x4E       /* byte, set on every hamlet building */
#define TYPE_OPENS_SCREEN      0x4D       /* byte: 1 = click opens the building screen (hamlet buildings) */
#define RVA_FN_NEW             0xB9FB80   /* operator new */
#define RVA_FN_EMPTY_BUILDING  0x407820   /* lambda: new Building::Empty with type "hamlet" (type copy at +0x20) */
#define RVA_FN_DISPLAY_CTOR    0x66D230   /* BuildingDisplay::BuildingDisplay(this, BuildingType *) */
#define RVA_VT_EMPTY_DISPLAY   0xE78218   /* TownUI::Panel::EmptyBuildingDisplay */
#define EMPTY_DISPLAY_SIZE     0x260
#define DISPLAY_TYPE_HASH      0xE4       /* display's own BuildingType copy (+0xA4), hash */

/* town screen */
#define RVA_SLOT_CREATE_PANELS 0xEC37D8   /* TownDisplay::CreatePanels (slot 6) */
#define RVA_FN_CREATE_PANELS   0x6DC140
#define TOWN_PICTURES          0x5560     /* TownDisplay: std::map<BuildingType, Buildings*> */
#define RVA_FN_PICTURE_AT      0x6E6CA0   /* that map's operator[]: (map, BuildingType *) -> Buildings ** */
#define RVA_FN_PICTURE_CTOR    0x66B4B0   /* TownUI::Panel::Buildings(this, BuildingType *, layout *, 0) */
#define PICTURE_SIZE           0x240
#define PICTURE_TYPE           0x18       /* Buildings: BuildingType * */
#define PICTURE_ENTER_SOUND    0x178      /* Buildings: FMOD event played when the building opens */
#define RVA_LAYOUTS            0x2B8D4A8  /* std::map<type hash, building layout>: head pointer */
#define LAYOUT_NODE_KEY        0x5C
#define LAYOUT_NODE_VALUE      0x70
#define RVA_IN_ARENA_LAYER     0x2A6D4B9  /* byte: town shows the arena layer */

#define RVA_NAME_DRAW_CALL     0x6E57DE   /* building-name pass: call that draws one building's name */
#define RVA_FN_NAME_DRAW       0x66BFD0   /* (Buildings *, char hovered); runs at the building's screen position */
#define RVA_CAVE_NAME_DRAW     0x3F7241

#define RVA_NAMEPLATE_CALL     0x6E0F9A   /* TownDisplay GUI draw: draws the estate nameplate (with the crest) */
#define RVA_FN_NAMEPLATE_DRAW  0x63DA70
#define RVA_CAVE_NAMEPLATE     0x6E1CD1

#define RVA_HOVER_BUTTON_CALL  0x6E547C   /* TownDisplay::UpdateHighlightedBuilding: per-building GUI button test */
#define RVA_FN_HOVER_BUTTON    0x276B20   /* (char *result, button *, std::function *, void *) */
#define RVA_CAVE_HOVER         0x6E3941
#define HOVER_BUTTON_ID        0x08       /* building hash + HOVER_ID_SALT */
#define HOVER_ID_SALT          0x626C64
#define HOVER_BUTTON_X         0x18       /* GUI rectangle x, y, w, h */
#define HOVER_BUTTON_Y         0x1C
#define HOVER_BUTTON_W         0x130
#define HOVER_BUTTON_H         0x134

#define RVA_SLOT_PICTURE_DRAW  0xEB9240   /* Buildings: world sprite draw (slot 0); sprite at +0x38 */
#define RVA_FN_PICTURE_DRAW    0x66CBD0
#define PICTURE_SPRITE         0x38
#define RVA_SLOT_ALERT         0xEB9260   /* Buildings: town "!" wanted (slot +0x20); base: NoveltyTracker says a page is unseen */
#define RVA_FN_ALERT           0x66BA30

/* the game's animated "!" (building tabs): NoveltyTracker's fx/estate_exclamation skeleton, animation "alert" */
#define RVA_NOVELTY_TRACKER    0x118E2E0  /* NoveltyTracker *; skeleton handle at +0xA8 */
#define NOVELTY_SKELETON       0xA8
#define RVA_FN_SPINE_NEW       0x2580A0   /* SpineSprite *(skeleton handle *, char) */
#define RVA_FN_SPINE_ANIM      0x2581F0   /* (SpineSprite *, const char *name, char loop, char restart) */
#define RVA_FN_SPINE_UPDATE    0x258540   /* (SpineSprite *, float dt) */
#define RVA_FN_SPINE_CMD       0x4131C0   /* draw command (cmd, SpineSprite *, float pos[2] *, std::function *, std::function *) */
#define SPINE_DRAW             9          /* draw command type, as the tabs' "!" */

#define RVA_SLOT_EMPTY_DRAW    0xE782D0   /* EmptyBuildingDisplay draw (slot 23, building screen base) */
#define RVA_FN_EMPTY_DRAW      0x66E9F0

#define RVA_MOUSE_X            0x118D528  /* float: GUI mouse position */
#define RVA_MOUSE_Y            0x118D52C

/* drawing */
#define RVA_FN_TRANSLATE       0x26C4A0
#define RVA_XFORM_INDEX        0x11852F4
#define RVA_XFORM_STACK        0x11854CC
#define RVA_XFORM_CURRENT      0x11852F8
#define RVA_FN_SPRITE_INIT     0x272790
#define RVA_FN_SPRITE_FREE     0x272950
#define RVA_FN_SPRITE_DRAW     0x274CA0
#define RVA_FN_GUI_PUSH_CLIP   0x272D20    /* GUI_PushClip(float x0, float x1, float y0, float y1): draw commands queued
                                              (0x274CA0) until the pop are scissored to it, as the game's scroll lists */
#define RVA_FN_GUI_POP_CLIP    0x272EB0    /* GUI_PopClip() */
#define RVA_FN_TEX_RESOLVE     0x25A040
#define RVA_FN_SET_COLOR       0x272BA0
#define RVA_SPRITE_ANCHOR      0x2C3F4B0
#define RVA_RESMGR_PTR         0x118DFD8
#define RVA_FN_TEX_CREATE      0x385ED0
#define RVA_FN_TEX_ASSIGN      0x24C500
#define RVA_FN_TEX_RELEASE     0x382860
#define RVA_FN_TEX_COPY        0x24E6D0

typedef struct { int a, b; void *p; } Texture;
typedef struct { const char *path; Texture tex; int state; } Art;
enum { ART_NOT_TRIED, ART_LOADED, ART_MISSING };

#define ART(path) { path, { 0, -1, 0 }, ART_NOT_TRIED }
#define BANNER_DIR "campaign/town/buildings/circus_banner/circus_banner_"
/* Banner sections, in drawing order (bottom layer first); the menu lists them in SECTION_COLUMN order,
   like the arena. Pieces come from banner_pieces.h, grouped by section; each has a town image
   (0.40 scale) and a preview image (0.58 scale), both trimmed to the visible part and drawn at the
   piece's offset, and a grid card (72x144). Empty pieces draw nothing. */
enum { AURA, POLE, TRAPPINGS, CREST, ORNAMENT, HEADPIECE, SECTIONS };
static const int SECTION_COLUMN[SECTIONS] = { CREST, POLE, HEADPIECE, TRAPPINGS, ORNAMENT, AURA };
static const char *const SECTION_NAME[SECTIONS] = { "aura", "pole", "trappings", "crest", "ornament", "headpiece" };

/* Rarities (read from the arena designer's tooltips): card frame art, text colour id and string id
   circus_banner_rarity_<name> all use the name. */
enum { VERY_COMMON, COMMON, UNCOMMON, RARE, VERY_RARE, COMET, CRIMSON_COURT, RARITIES };
static const char *const RARITY_NAME[RARITIES] = { "very_common", "common", "uncommon", "rare", "very_rare", "comet", "crimson_court" };

typedef struct { int section; const char *set; int empty; int rarity; float town_offset[2], preview_offset[2]; } BannerPieceDef;
#include "banner_pieces.h"

#define PIECES_DIR "campaign/town/buildings/circus_banner/pieces/"
typedef struct { Art town, preview, card; char path[3][96]; char key[96]; int unlocked, fresh; } Piece;   /* key: save key "u_<section>_<set>";
                                                                                                 fresh: unlocked, card not hovered yet ("!") */
static Piece g_piece[BANNER_PIECE_COUNT];
static int g_first[SECTIONS], g_count[SECTIONS];       /* section's pieces: g_piece[g_first + i], i < g_count (pieces are grouped by section) */

static void str_cat(char *dst, const char *src, int size)
{
    int n = 0;
    while (n < size - 1 && dst[n]) n++;
    str_copy(dst + n, src, size - n);
}

static void init_pieces(void)
{
    static const char *const kind[3] = { "town", "preview", "card" };
    for (int i = 0; i < BANNER_PIECE_COUNT; i++) {
        const BannerPieceDef *d = &BANNER_PIECES[i];
        Piece *p = &g_piece[i];
        Art *art[3] = { &p->town, &p->preview, &p->card };
        for (int k = 0; k < 3; k++) {
            char *s = p->path[k];
            str_copy(s, PIECES_DIR, 96);
            str_cat(s, SECTION_NAME[d->section], 96);
            str_cat(s, "_", 96);
            str_cat(s, d->set, 96);
            str_cat(s, "_", 96);
            str_cat(s, kind[k], 96);
            str_cat(s, ".png", 96);
            art[k]->path = s;
            art[k]->tex.b = -1;
            art[k]->state = (k < 2 && d->empty) ? ART_MISSING : ART_NOT_TRIED;
        }
        str_copy(p->key, "u_", 96);
        str_cat(p->key, SECTION_NAME[d->section], 96);
        str_cat(p->key, "_", 96);
        str_cat(p->key, d->set, 96);
        if (!g_count[d->section]) g_first[d->section] = i;
        g_count[d->section]++;
    }
}

static Piece *piece(int section, int i) { return &g_piece[g_first[section] + i]; }
static const BannerPieceDef *piece_def(int section, int i) { return &BANNER_PIECES[g_first[section] + i]; }

/* Unlocks: the default pieces (sets "default" and "empty") are always owned; every other piece unlocks by
   its rule in UNLOCK_RULES. An unlocked piece is saved in the profile's banner file and stays unlocked. */

static int piece_default(int section, int i)
{
    const char *set = piece_def(section, i)->set;
    return str_equal(set, "default") || str_equal(set, "empty");
}

/* overtime.ini [banner_unlock] enabled = 0: every piece can be picked. Read at town load and menu open, never
   saved: the profile's banner file keeps only real unlocks, so switching it back on locks the rest again. */
static int g_all_unlocked;
static void read_unlock_switch(void) { g_all_unlocked = config_int("banner_unlock", "enabled", 1) == 0; }

static int piece_earned(int section, int i) { return piece_default(section, i) || piece(section, i)->unlocked; }
static int piece_owned(int section, int i)  { return g_all_unlocked || piece_earned(section, i); }
static Art g_section_icon[SECTIONS] = {
    ART(BANNER_DIR "section_aura.png"),  ART(BANNER_DIR "section_pole.png"),     ART(BANNER_DIR "section_trappings.png"),
    ART(BANNER_DIR "section_crest.png"), ART(BANNER_DIR "section_ornament.png"), ART(BANNER_DIR "section_headpiece.png"),
};
static Art g_section_selected = ART(BANNER_DIR "section_selected.png");
static Art g_card_selected = ART(BANNER_DIR "card_selected.png");
static Art g_card_lock  = ART(BANNER_DIR "lock.png");    /* 72x72 */
static const float g_locked_brightness = 0.45f;   /* locked card art and frame, measured from the arena */
#define CARD_LOCK_Y       34.0f        /* lock icon, relative to the card art */
static Art g_apply = ART(BANNER_DIR "apply.png");
static Art g_rarity_frame[RARITIES] = {
    ART(BANNER_DIR "rarity_very_common.png"), ART(BANNER_DIR "rarity_common.png"), ART(BANNER_DIR "rarity_uncommon.png"),
    ART(BANNER_DIR "rarity_rare.png"),        ART(BANNER_DIR "rarity_very_rare.png"), ART(BANNER_DIR "rarity_comet.png"),
    ART(BANNER_DIR "rarity_crimson_court.png"),
};
/* grid scrollbar: the game's standard widget (the arena designer uses it too) */
enum { SCROLL_UP, SCROLL_DOWN, SCROLL_TOP, SCROLL_MID, SCROLL_BOTTOM, SCROLL_PIP, SCROLL_ART };
static Art g_scroll_art[SCROLL_ART] = {
    ART("shared/widgets/scrollbar_uparrow.png"), ART("shared/widgets/scrollbar_downarrow.png"),   /* 41x25 */
    ART("shared/widgets/scrollbartop.png"), ART("shared/widgets/scrollbarmid.png"),               /* 21x12, 21x29 */
    ART("shared/widgets/scrollbarbottom.png"), ART("shared/widgets/scrollpip.png"),               /* 21x12, 24x24 */
};
/* Grid lines between the cards, like the arena designer's: the trinket inventory's own line art (its grid is the
   same 7 columns, 80x160). v_grid: 5 cells of column lines (centres at x 2..401, y 7..163); h_grid: a row line
   (y 3..7). Placed as measured on the arena designer: column lines centred at x 955 + 80n, a row line under
   every row but the section's last at y 416 + 160n. */
static Art g_grid_v = ART("campaign/town/realm_inventory/realminventory_v_grid.png");   /* 404x164 */
static Art g_grid_h = ART("campaign/town/realm_inventory/realminventory_h_grid.png");   /* 628x12 */
static const float g_grid_v_offset[2] = { 76, -11 };         /* v_grid top-left from a row's first card frame */
static const float g_grid_h_offset[2] = { 0, 148.5f };       /* h_grid top-left from a row's first card frame */

static int g_choice[SECTIONS];                         /* applied piece per section (town banner) */
static int g_section_new[SECTIONS];                    /* section has a newly unlocked piece and was not clicked since ("!") */
static int g_pending[SECTIONS];                        /* piece per section picked in the menu (preview) */
static int g_frames_closed = 2;                        /* town frames since the menu was last drawn */
static int g_section = CREST;                          /* section shown in the menu */
/* Town banner, its hover box, name and "!" move together; placed so the banner shows as much of its top and left
   as the arena's (measured on the arena town screen, scaled to our banner). The name pass draws the name at
   anchor - (bbox_size.x / 2, bbox_size.y) + text_offset and the "!" at anchor + alert_offset + (0, -bbox_size.y / 2)
   (0x66BFD0); bbox and alert offset (circus_banner.town.layout.darkest) are the arena banner's, scaled by 0.40 / 0.58. */
static const float g_banner_pos[2] = { -91, -72 };            /* town: banner art top-left, GUI (hangs from the corner) */
static const float g_hover_rect[4] = { 27, 17, 170, 400 };   /* town: hover/click box x, y, w, h, GUI */
static const float g_name_pos[2] = { 259, 465 };             /* town: building anchor in the name pass, GUI */
/* menu, GUI positions measured from the arena banner designer */
static const float g_preview_pos[2] = { 190, 123 };          /* banner preview art top-left */
static const float g_section_pos[2] = { 1508, 222 };         /* first section icon top-left */
static const float g_section_step = 58;                      /* section icons: vertical spacing */
static const float g_section_size = 56;
static const float g_grid_pos[2] = { 877, 262 };             /* first card frame top-left */
static const float g_grid_step[2] = { 80, 160 };             /* card frames: spacing */
static const float g_card_inset = 3.5f;                      /* card art inside its frame */
static const float g_card_size[2] = { 79, 151 };             /* card frame (click area) */
#define GRID_COLUMNS 7
#define GRID_ROWS 3                                    /* visible rows */
/* Scrolling like the arena designer's: by pixels, not rows. A wheel notch or arrow click moves a third of the
   scroll range (3 notches top to bottom), the wheel works over the pieces panel, the pip can be dragged anywhere,
   and grid and pip glide to each new position. */
static float g_scroll_px;                              /* grid scrolled down by this many GUI pixels (shown) */
static float g_scroll_target;                          /* where wheel, arrows and pip send it; g_scroll_px glides there */
static LONGLONG g_scroll_tick;                         /* QueryPerformanceCounter at the last glide step */
#define SCROLL_GLIDE_RATE 12.0f                        /* per second: measured from the arena designer's pip */
static int g_pip_drag;                                 /* pip held with the mouse */
static float g_pip_grab;                               /* mouse y minus pip top when grabbed */
#define SCROLL_NOTCHES 3.0f
/* Grid clip (GUI_PushClip x0, x1, y0, y1): cards are drawn only inside it, so rows slide in and out of the
   grid like the game's own scroll lists. Spans the 3 visible rows (frames 151 high, 160 apart). */
static const float g_grid_clip[4] = { 877, 1437, 258, 737 };       /* x: the 7 columns exactly (row lines end there, as the arena's) */
/* Wheel area: the whole pieces panel, grid gaps and the scrollbar included (x0, y0, x1, y1). */
static const float g_wheel_area[4] = { 867, 222, 1500, 835 };
static const float g_apply_pos[2] = { 1075, 824 };           /* Apply All button top-left (200x64) */
static const float g_apply_text_offset[2] = { 100, 1 };      /* label, centred */
static const float g_scroll_pos[2] = { 1456, 222 };          /* scrollbar: up arrow top-left */
static const float g_scroll_bottom = 835;                    /* scrollbar: down arrow bottom */
static const float g_card_alert_offset[2] = { 39.5f, 75.5f }; /* new piece "!": centred on its card frame (the sprite's origin is its centre) */
static const float g_section_alert_offset[2] = { 28, 28 };   /* new pieces "!": centred on the section icon */

static void tex_assign(Texture *dst, Texture *src) { ((void (*)(Texture *, Texture *))GAME(RVA_FN_TEX_ASSIGN))(dst, src); }

static int art_ready(Art *art)
{
    if (art->state == ART_NOT_TRIED) {
        if (!game_file_exists(art->path)) {
            log_printf("Town menu: %s not found", art->path);
            art->state = ART_MISSING;
        } else {
            Texture tmp = { 0, 0, 0 };
            ((void (*)(Texture *, const char *, int))GAME(RVA_FN_TEX_CREATE))(&tmp, art->path, 0);
            tex_assign(&art->tex, &tmp);
            if (tmp.a >= 0 && tmp.b >= 0) {
                void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
                if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, &tmp);
            }
            art->state = ART_LOADED;
        }
    }
    return art->state == ART_LOADED;
}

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

/* Text: image params block drawn with kind 7 (0x2783B0), font looked up by font_ref id, colour by id. */
#define RVA_CURRENT_FONT     0x2622CD8
#define RVA_FN_TEXT_DRAW     0x2783B0
#define RVA_FN_FONT_FIND     0x271310
#define RVA_FN_SET_COLOUR_ID 0x272C50
#define RVA_FN_COLOUR_ENTRY  0x2704D0   /* (buffer *, colour id, char *found) -> colour entry; its colour = 4 halfs (RGBA) at +0x44 */
#define RVA_FN_SET_COLOUR_HALF 0x272B40 /* (UINT64 4 halfs RGBA): the draw colour multiplier; above 1 brightens */
#define RVA_FN_FLOAT_TO_HALF 0x230990   /* (UINT32 bits of a float, in ecx) -> half */

/* Mouseover highlight, measured from the arena banner and its Apply All button: the art (and text) drawn
   about 1.35 times brighter. */
static const float g_highlight = 1.35f;
static const float g_card_highlight = 1.4f;     /* designer piece cards */
static const float g_section_highlight = 1.45f; /* designer section icons */

static float half_to_float(USHORT h)
{
    int e = (h >> 10) & 0x1F, m = h & 0x3FF;
    float v = e ? (float)(m | 0x400) : (float)m;
    for (e = (e ? e : 1) - 25; e > 0; e--) v *= 2;
    for (; e < 0; e++) v *= 0.5f;
    return (h & 0x8000) ? -v : v;
}

/* Multiplies r, g, b of the colour halfs by k and makes them the draw colour. */
static void set_colour_halfs(const USHORT *rgba, float k)
{
    USHORT (*to_half)(UINT32) = (USHORT (*)(UINT32))GAME(RVA_FN_FLOAT_TO_HALF);
    UINT64 packed = 0;
    for (int i = 0; i < 4; i++) {
        float v = half_to_float(rgba[i]) * k;
        UINT32 bits;
        memcpy(&bits, &v, 4);
        USHORT h = i < 3 ? to_half(bits) : rgba[i];
        packed |= (UINT64)h << (16 * i);
    }
    ((void (*)(UINT64))GAME(RVA_FN_SET_COLOUR_HALF))(packed);
}

static void set_brightness(float k)
{
    static const USHORT WHITE[4] = { 0x3C00, 0x3C00, 0x3C00, 0x3C00 };     /* 1.0 */
    if (k == 1.0f) ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(0xFFFFFFFF);
    else set_colour_halfs(WHITE, k);
}

static void draw_text_centred(const char *text, float x, float y, const char *font, const char *colour, float bright)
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
    *(int *)(params + 0x140) = 1;
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOUR_ID))(id_hash(colour));
    if (bright != 1.0f) {
        BYTE buffer[0x100], found = 0;
        BYTE *c = ((BYTE *(*)(BYTE *, UINT32, BYTE *))GAME(RVA_FN_COLOUR_ENTRY))(buffer, id_hash(colour), &found);
        if (found) set_colour_halfs((const USHORT *)(c + 0x44), bright);
    }
    ((void (*)(BYTE *, const char *))GAME(RVA_FN_TEXT_DRAW))(params, text);
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_FREE))(params);
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(0xFFFFFFFF);
    *current = saved;
}

/* Draws art with its top-left at x, y, stretched by sx, sy (scales the x and y axes of the transform).
   bright: brightness multiplier (1 = as is). */
static void draw_art_bright(Art *art, float x, float y, float sx, float sy, float bright)
{
    static BYTE params[0x400];
    if (!art_ready(art)) return;
    Texture tmp = { 0, -1, 0 };
    memset(params, 0, sizeof(params));
    push_translate(x, y);
    if (sx != 1.0f || sy != 1.0f) {
        float *cur = (float *)GAME(RVA_XFORM_CURRENT);
        float *top = (float *)(GAME(RVA_XFORM_STACK) + *(UINT32 *)GAME(RVA_XFORM_INDEX) * 0x40);
        for (int k = 0; k < 4; k++) {
            cur[k] *= sx; top[k] *= sx;
            cur[4 + k] *= sy; top[4 + k] *= sy;
        }
    }
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_INIT))(params);
    ((void (*)(Texture *, Texture *))GAME(RVA_FN_TEX_COPY))(&tmp, &art->tex);
    tex_assign((Texture *)(params + 0x40), &tmp);
    if (tmp.a >= 0 && tmp.b >= 0) {
        void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
        if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, &tmp);
    }
    *(UINT64 *)(params + 0x18) = *(UINT64 *)GAME(RVA_SPRITE_ANCHOR);
    ((void (*)(BYTE *))GAME(RVA_FN_TEX_RESOLVE))(params + 0x40);
    set_brightness(bright);
    ((void (*)(int, BYTE *))GAME(RVA_FN_SPRITE_DRAW))(5, params);
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_FREE))(params);
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(0xFFFFFFFF);
    pop_transform();
}

/* The game's animated "!" (one sprite, drawn at every spot that needs it; advanced once per menu frame). */
static BYTE *g_alert;
static DWORD g_alert_tick;

static void alert_create(void)
{
    if (g_alert) return;
    BYTE *tracker = *(BYTE **)GAME(RVA_NOVELTY_TRACKER);
    if (!tracker) return;
    g_alert = ((BYTE *(*)(BYTE *, char))GAME(RVA_FN_SPINE_NEW))(tracker + NOVELTY_SKELETON, 1);
    if (g_alert) ((char (*)(BYTE *, const char *, char, char))GAME(RVA_FN_SPINE_ANIM))(g_alert, "alert", 1, 0);
}

static void alert_update(void)
{
    if (!g_alert) return;
    DWORD now = GetTickCount();
    float dt = g_alert_tick ? (float)(now - g_alert_tick) / 1000.0f : 0.0f;
    if (dt > 0.1f) dt = 0.1f;                          /* menu reopened after a while */
    g_alert_tick = now;
    ((void (*)(BYTE *, float))GAME(RVA_FN_SPINE_UPDATE))(g_alert, dt);
}

static void draw_alert(float x, float y)
{
    static BYTE cmd[0x500];
    static UINT64 no_fn[2][8];                         /* two empty std::function */
    if (!g_alert) return;
    float pos[2] = { 0, 0 };
    memset(no_fn, 0, sizeof(no_fn));
    push_translate(x, y);
    ((void (*)(UINT32))GAME(RVA_FN_SET_COLOR))(0xFFFFFFFF);
    BYTE *c = ((BYTE *(*)(BYTE *, BYTE *, float *, void *, void *))GAME(RVA_FN_SPINE_CMD))(cmd, g_alert, pos, no_fn[0], no_fn[1]);
    ((void (*)(int, BYTE *))GAME(RVA_FN_SPRITE_DRAW))(SPINE_DRAW, c);
    ((void (*)(BYTE *))GAME(RVA_FN_SPRITE_FREE))(c);
    pop_transform();
}

static void draw_art_scaled(Art *art, float x, float y, float sx, float sy) { draw_art_bright(art, x, y, sx, sy, 1.0f); }
static void draw_art(Art *art, float x, float y) { draw_art_scaled(art, x, y, 1.0f, 1.0f); }

#define TYPE_ID_LITERAL "circus_banner"
static const char TYPE_ID[] = TYPE_ID_LITERAL;
static BYTE g_type[TYPE_SIZE];

static void init_type(void)
{
    memset(g_type, 0, TYPE_SIZE);
    str_copy((char *)g_type, TYPE_ID, TYPE_NAME_SIZE);
    *(UINT32 *)(g_type + TYPE_HASH) = id_hash(TYPE_ID);
    *(int *)(g_type + TYPE_LAYER) = 0;
    g_type[TYPE_OPENS_SCREEN] = 1;
    g_type[TYPE_FLAGS] = 1;
}

static UINT32 type_hash(void) { return *(UINT32 *)(g_type + TYPE_HASH); }
static void *game_new(size_t n) { return ((void *(*)(size_t))GAME(RVA_FN_NEW))(n); }

/* ---- registry entry: two std::function objects whose impl lives in their own storage ---- */

static void *fn_copy(void **self, void *where) { *(void **)where = *self; return where; }
static const void *fn_target(void **self) { return self; }
static void fn_delete(void **self, int dealloc) { (void)self; (void)dealloc; }
static void *fn_get(void **self) { return self; }

static void *new_building(void **self)
{
    (void)self;
    BYTE *b = ((BYTE *(*)(void *))GAME(RVA_FN_EMPTY_BUILDING))(NULL);
    if (b) memcpy(b + 0x20, g_type, TYPE_SIZE);
    return b;
}

static void *new_display(void **self)
{
    (void)self;
    BYTE *d = (BYTE *)game_new(EMPTY_DISPLAY_SIZE);
    memset(d, 0, EMPTY_DISPLAY_SIZE);
    ((void (*)(BYTE *, BYTE *))GAME(RVA_FN_DISPLAY_CTOR))(d, g_type);
    *(void **)d = GAME(RVA_VT_EMPTY_DISPLAY);
    return d;
}

static void *const BUILDING_FN[6] = { (void *)fn_copy, (void *)fn_copy, (void *)new_building, (void *)fn_target, (void *)fn_delete, (void *)fn_get };
static void *const DISPLAY_FN[6]  = { (void *)fn_copy, (void *)fn_copy, (void *)new_display,  (void *)fn_target, (void *)fn_delete, (void *)fn_get };

/* Mod state across campaign loads in one game session: the profile's mods decide each load whether our data is
   there. While it is not, the banner is off. */
static int g_active;

/* Our images are released when the campaign closes and loaded again with the next town. The game reloads every
   mod file still in use when it unmounts the mods (the files are gone then: "Error loading PNG") and again when
   it mounts them (a slow load). */
static void art_release(Art *art)
{
    if (art->state != ART_LOADED) return;
    void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
    if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, &art->tex);
    art->tex.a = 0; art->tex.b = -1; art->tex.p = 0;
    art->state = ART_NOT_TRIED;
}

static void hk_unload_mods(BYTE *campaign)
{
    for (int i = 0; i < BANNER_PIECE_COUNT; i++) { art_release(&g_piece[i].town); art_release(&g_piece[i].preview); art_release(&g_piece[i].card); }
    for (int s = 0; s < SECTIONS; s++) art_release(&g_section_icon[s]);
    for (int r = 0; r < RARITIES; r++) art_release(&g_rarity_frame[r]);
    for (int k = 0; k < SCROLL_ART; k++) art_release(&g_scroll_art[k]);
    art_release(&g_section_selected); art_release(&g_card_selected); art_release(&g_card_lock); art_release(&g_apply);
    art_release(&g_grid_v); art_release(&g_grid_h);
    shop_art_release();
    log_printf("Campaign closed: banner and shop images released");
    ((void (*)(BYTE *))GAME(RVA_FN_UNLOAD_MODS))(campaign);
}

static void hk_build_defs(void)
{
    ((void (*)(void))GAME(RVA_FN_BUILD_DEFS))();
    last_hero_campaign_load();                        /* the profile's mods are known now: Last Hero icon on or off */
    g_active = 0;

    /* The profile loads its mods before the definitions are built: without the Overtime data (mod not enabled in
       this profile) the game would build our type with no building.json, layout or art and crash, so leave it out. */
    if (!game_file_exists("campaign/town/buildings/" TYPE_ID_LITERAL "/" TYPE_ID_LITERAL ".building.json")) {
        log_printf("Town menu: mod data not loaded (mod not enabled in this profile), banner off");
        return;
    }
    void *result[2] = { 0, 0 };
    void **r = ((void **(*)(void *, void **, BYTE *))GAME(RVA_FN_REGISTRY_AT))(NULL, result, g_type);
    BYTE *entry = (r && *r) ? (BYTE *)*r + REGISTRY_ENTRY : NULL;
    if (!entry || *(void **)(entry + FUNCTION_IMPL) || *(void **)(entry + 0x40 + FUNCTION_IMPL)) {
        log_printf("Town menu: building not registered");
        return;
    }
    *(void *const **)entry = BUILDING_FN;
    *(BYTE **)(entry + FUNCTION_IMPL) = entry;
    *(void *const **)(entry + 0x40) = DISPLAY_FN;
    *(BYTE **)(entry + 0x40 + FUNCTION_IMPL) = entry + 0x40;
    g_active = 1;
}

/* ---- town picture ---- */

/* Mouse wheel: the game reads input through SDL2; an SDL event watch sees every event, so wheel steps are
   counted here and used by the menu (SDL_MOUSEWHEEL: type 0x403, int y at +0x14, > 0 = away from user). */
#define SDL_MOUSEWHEEL 0x403
static volatile LONG g_wheel;
static int g_wheel_watched;

static int __cdecl wheel_watch(void *user, void *event)
{
    (void)user;
    if (*(UINT32 *)event == SDL_MOUSEWHEEL) InterlockedExchangeAdd(&g_wheel, *(INT32 *)((BYTE *)event + 0x14));
    return 0;
}

static void watch_wheel(void)
{
    if (g_wheel_watched) return;
    HMODULE sdl = GetModuleHandleA("SDL2.dll");
    void (*add_watch)(int (__cdecl *)(void *, void *), void *) =
        sdl ? (void (*)(int (__cdecl *)(void *, void *), void *))GetProcAddress(sdl, "SDL_AddEventWatch") : NULL;
    if (!add_watch) { log_printf("Town menu: no SDL_AddEventWatch, no wheel scrolling"); return; }
    g_wheel_watched = 1;
    add_watch(wheel_watch, NULL);
}

static int g_picture_added;
static void (*o_create_panels)(BYTE *town);

/* ---- per-profile save: persist.circus_banner.json in the profile folder ----
   Written with the game's own save files code, the way the arena DLC saves persist.banner_custom.json
   (0x540CE0 / 0x540ED0), but in save location 5 = the current profile folder (persist.estate.json's).
   Content (data[0]): "rules" (the unlock rules version), the circus trackers ("kills", "killed_classes",
   "wins", "perfect_wins"), the chosen piece of each section (<section name>: id hash of the piece's set),
   u_<section>_<set> = unlocked, n_<section>_<set> = not seen yet ("!"), new_<section> = section marked new.
   Written on Apply All, when pieces unlock and by the circus trackers; read each time the town screen is
   built. A piece that no longer exists falls back to the section's first piece. */
#define RVA_FN_SAVE_OPEN       0x293F80   /* (BYTE location, name, UINT32 version, char log, char binary, UINT32) -> SaveData * */
#define RVA_FN_SAVE_CLOSE      0x294310   /* (SaveData *): writes the file, deletes the object */
#define RVA_FN_RESTORE_OPEN    0x295140   /* (char location, name, UINT32 version, char log, USHORT min build) -> RestoreData * or NULL */
#define RVA_RESTORE_OPEN_COUNT 0x2A96B74  /* int: open RestoreData count (open adds 1, the caller subtracts 1 after deleting) */
#define SAVE_LOCATION_PROFILE  5
#define SAVE_FILE              "persist.circus_banner.json"
#define SAVE_VERSION           1
#define SD_PUSH                0x08       /* vtable: (sd, int index) enter element; RestoreData returns char found */
#define SD_POP                 0x20
#define SD_WRITE_INT           0x98       /* SaveData: (sd, key, const int *) */
#define SD_READ_INT            0xA8       /* RestoreData: (rd, key, int *) */

typedef void *(*SdFn)();
static SdFn sd_fn(BYTE *sd, int offset) { return *(SdFn *)(*(BYTE **)sd + offset); }

/* Unlock-rules version, saved as "rules" in the banner file. A file with another version (or none: files
   from before the rules) is ignored once, as if the banner were new to the profile; bump it when the rules
   change so every profile is checked again from scratch. */
#define BANNER_RULES_VERSION 24

/* Circus record of the profile, kept across rules versions: enemies killed, a bit per class family in
   CIRCUS_FAMILIES, circus quests won with no hero lost, circus quests won (banner_enemy_killed, banner_circus_results). */
static int g_kills, g_killed_classes, g_perfect_wins, g_wins;

/* Sounds from circus_banner.bank (audio/circus_banner.campaign.guid_overrides.json): picking a piece plays its
   section's change sound; the empty aura and trappings play the remove sound instead. */
static const char *const CHANGE_SOUND[SECTIONS] = {
    "/ui/town/circus_banner_change_aura", "/ui/town/circus_banner_change_pole", "/ui/town/circus_banner_change_trappings",
    "/ui/town/circus_banner_change_crest", "/ui/town/circus_banner_change_ornaments", "/ui/town/circus_banner_change_headpiece" };

static void new_key(char *dst, const char *unlock_key)    /* "u_<section>_<set>" -> "n_<section>_<set>": card "!" */
{
    int n = 0;
    while (unlock_key[n] && n < 95) { dst[n] = unlock_key[n]; n++; }
    dst[n] = 0;
    dst[0] = 'n';
}

static void save_banner(void)
{
    BYTE *sd = ((BYTE *(*)(BYTE, const char *, UINT32, char, char, UINT32))GAME(RVA_FN_SAVE_OPEN))
               (SAVE_LOCATION_PROFILE, SAVE_FILE, SAVE_VERSION, 0, 0, 0);
    if (!sd) { log_printf("Town menu: banner not saved"); return; }
    ((void (*)(BYTE *, int))sd_fn(sd, SD_PUSH))(sd, 0);
    { int rules = BANNER_RULES_VERSION; ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, "rules", &rules); }
    ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, "kills", &g_kills);
    ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, "killed_classes", &g_killed_classes);
    ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, "perfect_wins", &g_perfect_wins);
    ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, "wins", &g_wins);
    for (int s = 0; s < SECTIONS; s++) {
        int value = (int)id_hash(piece_def(s, g_choice[s])->set);
        ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, SECTION_NAME[s], &value);
    }
    for (int i = 0; i < BANNER_PIECE_COUNT; i++)
        if (g_piece[i].unlocked) {
            int one = 1;
            ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, g_piece[i].key, &one);
            if (g_piece[i].fresh) {
                char key[96];
                new_key(key, g_piece[i].key);
                ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, key, &one);
            }
        }
    for (int s = 0; s < SECTIONS; s++)
        if (g_section_new[s]) {
            int one = 1;
            char key[32] = "new_";
            str_cat(key, SECTION_NAME[s], sizeof(key));
            ((void (*)(BYTE *, const char *, const int *))sd_fn(sd, SD_WRITE_INT))(sd, key, &one);
        }
    ((void (*)(BYTE *))sd_fn(sd, SD_POP))(sd);
    ((void (*)(BYTE *))GAME(RVA_FN_SAVE_CLOSE))(sd);
}

/* Returns BANNER_LOADED, BANNER_OLDER (saved banner from older unlock rules: pieces found again on this load
   were known before, so they get no "!") or BANNER_FIRST (no saved banner: the mod runs for the first time
   in this profile). */
enum { BANNER_LOADED, BANNER_OLDER, BANNER_FIRST };
static int load_banner(void)
{
    int older = BANNER_LOADED;
    memset(g_choice, 0, sizeof(g_choice));
    memset(g_section_new, 0, sizeof(g_section_new));
    for (int i = 0; i < BANNER_PIECE_COUNT; i++) g_piece[i].unlocked = g_piece[i].fresh = 0;
    g_kills = g_killed_classes = g_perfect_wins = g_wins = 0;
    BYTE *rd = ((BYTE *(*)(char, const char *, UINT32, char, USHORT))GAME(RVA_FN_RESTORE_OPEN))
               (SAVE_LOCATION_PROFILE, SAVE_FILE, SAVE_VERSION, 0, 0);
    if (!rd) return BANNER_FIRST;                      /* no saved banner in this profile: default pieces */
    if (((char (*)(BYTE *, int))sd_fn(rd, SD_PUSH))(rd, 0)) {
        int rules = 0;
        ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, "rules", &rules);
        ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, "kills", &g_kills);
        ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, "killed_classes", &g_killed_classes);
        ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, "perfect_wins", &g_perfect_wins);
        ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, "wins", &g_wins);
        if (rules != BANNER_RULES_VERSION) { log_printf("Town menu: banner file from older unlock rules, starting fresh"); older = BANNER_OLDER; }
        else {
            for (int s = 0; s < SECTIONS; s++) {
                int value = 0;                             /* stays 0 when the key is missing: no set hashes to 0 */
                ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, SECTION_NAME[s], &value);
                for (int i = 0; i < g_count[s]; i++)
                    if ((int)id_hash(piece_def(s, i)->set) == value) { g_choice[s] = i; break; }
            }
            for (int i = 0; i < BANNER_PIECE_COUNT; i++) {
                int value = 0;
                ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, g_piece[i].key, &value);
                g_piece[i].unlocked = value != 0;
                if (!g_piece[i].unlocked) continue;
                char key[96];
                value = 0;
                new_key(key, g_piece[i].key);
                ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, key, &value);
                g_piece[i].fresh = value != 0;
            }
            for (int s = 0; s < SECTIONS; s++) {
                int value = 0;
                char key[32] = "new_";
                str_cat(key, SECTION_NAME[s], sizeof(key));
                ((void (*)(BYTE *, const char *, int *))sd_fn(rd, SD_READ_INT))(rd, key, &value);
                g_section_new[s] = value != 0;
            }
        }
        ((void (*)(BYTE *))sd_fn(rd, SD_POP))(rd);
    }
    ((void (*)(BYTE *, int))sd_fn(rd, 0))(rd, 1);      /* deleting destructor */
    (*(int *)GAME(RVA_RESTORE_OPEN_COUNT))--;
    return older;
}

/* Per-piece unlocks. Default pieces need none; a piece not listed never unlocks.
   RULE_ACHIEVEMENT (rows with only a name): the profile's own achievement of that name is completed (the game
   tracks achievements per profile on GOG too; only reporting them to Steam fails), so progress made before the
   mod was installed counts. In the circus only the daze and enemy heart attack arena achievements are earned;
   arena wins, kills and perfect wins need the arena dungeon, so those use our own trackers below.
   RULE_PRESTIGE: circus XP >= value. RULE_QUEST: a plot quest of that id was won. RULE_ROUND_ONE_KILL: a circus
   enemy died in the first round of a battle. RULE_KILLS: the profile's circus kill record reached value.
   RULE_ALL_CLASSES: an enemy of every class in CIRCUS_FAMILIES was killed. RULE_HERO_KILLS: one hero killed
   value enemies in one raid. RULE_HERO_HEART_ATTACKS: one of the player's heroes suffered value heart attacks
   in one raid (so survived all but the last). RULE_NO_TRINKET_WIN: a circus quest won with no trinket on any
   party hero. RULE_PERFECT_WINS: value circus quests won with no hero lost. RULE_ANY_CIRCUS_WIN: any of the
   CIRCUS_QUESTS was won (every circus fight is one of them). RULE_WINS: value circus quests won. The kill,
   heart attack and win-count rules count only what happens with the DLL installed (banner_enemy_killed,
   hk_heart_attack, banner_circus_results unlock them at once). RULE_HERO_KILLS is decided at the end of a won
   circus quest, from the game's per-raid kill count of each hero. */
enum { RULE_ACHIEVEMENT, RULE_PRESTIGE, RULE_QUEST, RULE_ROUND_ONE_KILL, RULE_KILLS, RULE_ALL_CLASSES,
       RULE_HERO_KILLS, RULE_HERO_HEART_ATTACKS, RULE_NO_TRINKET_WIN, RULE_PERFECT_WINS, RULE_ANY_CIRCUS_WIN,
       RULE_WINS };
static const char *const CIRCUS_FAMILIES[] = {        /* circus enemy classes (mods/Overtime/monsters); bit i */
    "abomination", "antiquarian", "arbalest", "bounty_hunter", "crusader", "flagellant", "grave_robber", "hellion",
    "highwayman", "houndmaster", "jester", "leper", "man_at_arms", "musketeer", "occultist", "plague_doctor",
    "shieldbreaker", "vestal",
};
#define FAMILY_COUNT (int)(sizeof(CIRCUS_FAMILIES) / sizeof(CIRCUS_FAMILIES[0]))
#define ALL_FAMILIES ((1 << FAMILY_COUNT) - 1)
typedef struct { int section; const char *set; const char *achievement; int kind, value; } UnlockRule;
static const UnlockRule UNLOCK_RULES[] = {
    /* campaign and bosses */
    { CREST,     "campaign_easy",      "first_boss" },                     /* Estate Crest */
    { ORNAMENT,  "campaign_easy",      "ten_victories" },                  /* Estate Ornaments */
    { HEADPIECE, "campaign_easy",      "medium_quest" },                   /* Estate Headpiece */
    { POLE,      "campaign_hard",      "kill_all_bosses" },                /* Darkest Dungeon Pole */
    { CREST,     "campaign_hard",      "game_complete" },                  /* Darkest Dungeon Crest */
    { ORNAMENT,  "campaign_hard",      "slay_4_champions" },               /* Darkest Dungeon Ornaments */
    { HEADPIECE, "campaign_hard",      "town_fully_upgraded" },            /* Red Hook Headpiece */
    { POLE,      "boss_necromancer",   "plot_kill_necromancer_1" },        /* Restless Pole */
    { TRAPPINGS, "boss_cannon",        "plot_kill_brigand_cannon_1" },     /* 8-Pounder Trappings */
    { TRAPPINGS, "boss_sapper",        "defeat_the_brigand_vulf" },        /* Vvulf's Trappings */
    { TRAPPINGS, "boss_hag",           "plot_kill_hag_1" },                /* Wyrd Trappings */
    { CREST,     "boss_collector",     "ancestors_trinkets" },             /* Collector's Crest */
    { CREST,     "boss_formless",      "plot_kill_formless_flesh_1" },     /* Fleshy Crest */
    { CREST,     "boss_drowned",       "plot_kill_drowned_crew_1" },       /* Drowned Crest */
    { HEADPIECE, "boss_siren",         "plot_kill_siren_1" },              /* Pelagic Headpiece */
    { HEADPIECE, "boss_prophet",       "plot_kill_prophet_1" },            /* Pillory Headpiece */
    { HEADPIECE, "boss_shambler",      "slay_a_shambler" },                /* Writhing Headpiece */
    { HEADPIECE, "boss_swine",         "plot_kill_swine_prince_1" },       /* Usurper's Headpiece */
    { HEADPIECE, "arena_achievementB", "deaths_door_survived_5_attacks" }, /* Contender Headpiece */
    /* The Crimson Court */
    { AURA,      "cc",                 "slay_the_viscount" },              /* Bloodsucker Aura: Just the Cheque */
    { POLE,      "cc",                 "collect_the_invitation" },         /* Bloodsucker Pole: An Unexpected Party */
    { TRAPPINGS, "cc",                 "slay_the_countess" },              /* Bloodsucker Trappings */
    { CREST,     "cc",                 "entire_roster_has_curse" },        /* Bloodsucker Crest: Blood Cult */
    { ORNAMENT,  "cc",                 "collect_trinket_set" },            /* Bloodsucker Ornaments: Happy Together */
    { HEADPIECE, "cc",                 "slay_the_baron" },                 /* Bloodsucker Headpiece */
    { AURA,      "fanatics",           "slay_the_fanatic" },               /* Fanatic Aura */
    { POLE,      "fanatics",           "slay_the_fanatic" },               /* Fanatic Pole */
    { TRAPPINGS, "fanatics",           "slay_the_fanatic" },               /* Fanatic Trappings */
    { CREST,     "fanatics",           "slay_the_fanatic" },               /* Fanatic Crest */
    { ORNAMENT,  "fanatics",           "slay_the_fanatic" },               /* Fanatic Ornament */
    { HEADPIECE, "fanatics",           "slay_the_fanatic" },               /* Fanatic Headpiece */
    /* The Color of Madness */
    { AURA,      "com",                "merciful_act" },                   /* Refracted Aura: kill the Miller */
    { POLE,      "com",                "taste_of_madness" },               /* Fractured Pole: A Taste Of Madness */
    { TRAPPINGS, "com",                "lining_pocket" },                  /* Crystalline Trappings: Lining the Jeweller's Pockets */
    { CREST,     "com",                "shards_well_spent" },              /* Fractured Crest: Shards Well Spent */
    { ORNAMENT,  "com",                "defeat_thing_from_stars" },        /* Crystalline Ornaments: There Are No Words */
    { HEADPIECE, "com",                "defeat_sleeper" },                 /* Sleeper's Headpiece */
    { AURA,      "desync",             "four_afflicted" },                 /* Desynchronized Aura: Twisted and about to break */
    { POLE,      "desync",             "quest_20k_gold" },                 /* Desynchronized Pole: Greater riches were never witnessed... */
    { TRAPPINGS, "desync",             "quest_30_heirloom" },              /* Desynchronized Trappings: A collection of treasured antiques... */
    { CREST,     "desync",             "long_quest" },                     /* Desynchronized Crest: A grueling adventure comes to a close... */
    { ORNAMENT,  "desync",             "all_regions" },                    /* Desynchronized Ornament: I've seen every corner of this ruined land... */
    { HEADPIECE, "desync",             "kill_boss_with_four_afflicted" },  /* Desynchronized Headpiece: Dysfunction */
    /* arena seasons 1-5: one achievement per set, every section */
    { AURA,      "arena_bugsA",        "beast_100" },                      /* Arachnid: And we slew the beasts that creepeth... */
    { POLE,      "arena_bugsA",        "beast_100" },
    { TRAPPINGS, "arena_bugsA",        "beast_100" },
    { CREST,     "arena_bugsA",        "beast_100" },
    { ORNAMENT,  "arena_bugsA",        "beast_100" },
    { HEADPIECE, "arena_bugsA",        "beast_100" },
    { AURA,      "arena_bugsB",        "unholy_100" },                     /* Blowfly: And we slew the abominations that haunteth... */
    { POLE,      "arena_bugsB",        "unholy_100" },
    { TRAPPINGS, "arena_bugsB",        "unholy_100" },
    { CREST,     "arena_bugsB",        "unholy_100" },
    { ORNAMENT,  "arena_bugsB",        "unholy_100" },
    { HEADPIECE, "arena_bugsB",        "unholy_100" },
    { AURA,      "founder",            "human_100" },                      /* Founder: And we slew the men who were wicked... */
    { POLE,      "founder",            "human_100" },
    { TRAPPINGS, "founder",            "human_100" },
    { CREST,     "founder",            "human_100" },
    { ORNAMENT,  "founder",            "human_100" },
    { HEADPIECE, "founder",            "human_100" },
    { AURA,      "lovestruck",         "total_enemies" },                  /* Lovestruck: The fiends must be driven back... */
    { POLE,      "lovestruck",         "total_enemies" },
    { TRAPPINGS, "lovestruck",         "total_enemies" },
    { CREST,     "lovestruck",         "total_enemies" },
    { ORNAMENT,  "lovestruck",         "total_enemies" },
    { HEADPIECE, "lovestruck",         "total_enemies" },
    { AURA,      "deep",               "eldritch_100" },                   /* Deep Ones: And we slew the evils that lurketh... */
    { POLE,      "deep",               "eldritch_100" },
    { TRAPPINGS, "deep",               "eldritch_100" },
    { CREST,     "deep",               "eldritch_100" },
    { ORNAMENT,  "deep",               "eldritch_100" },
    { HEADPIECE, "deep",               "eldritch_100" },
    /* prestige sets: circus XP (prestige) reached */
    { CREST,    "arena_prestigeA",   0, RULE_PRESTIGE, 30 },  /* Brawler Crest */
    { CREST,    "arena_prestigeB",   0, RULE_PRESTIGE, 50 },  /* Glorious Crest */
    { CREST,    "arena_prestigeC",   0, RULE_PRESTIGE, 55 },  /* Gladiator Crest */
    { CREST,    "arena_prestigeD",   0, RULE_PRESTIGE, 71 },  /* Prestigous Crest */
    { POLE,     "arena_prestigeA",   0, RULE_PRESTIGE, 10 },  /* Brawler Pole */
    { POLE,     "arena_prestigeB",   0, RULE_PRESTIGE, 35 },  /* Glorious Pole */
    { HEADPIECE, "arena_prestigeA",   0, RULE_PRESTIGE, 20 },  /* Brawler Headpiece */
    { HEADPIECE, "arena_prestigeC",   0, RULE_PRESTIGE, 60 },  /* Gladiator Headpiece */
    { HEADPIECE, "arena_prestigeD",   0, RULE_PRESTIGE, 72 },  /* Prestigous Headpiece */
    { ORNAMENT, "arena_prestigeA",   0, RULE_PRESTIGE, 15 },  /* Brawler Ornament */
    { ORNAMENT, "arena_prestigeB",   0, RULE_PRESTIGE, 40 },  /* Glorious Ornament */
    { ORNAMENT, "arena_prestigeC",   0, RULE_PRESTIGE, 65 },  /* Gladiator Ornament */
    { ORNAMENT, "arena_prestigeD",   0, RULE_PRESTIGE, 73 },  /* Prestigous Ornament */
    { TRAPPINGS, "arena_prestigeA",   0, RULE_PRESTIGE, 25 },  /* Brawler Trappings */
    { TRAPPINGS, "arena_prestigeD",   0, RULE_PRESTIGE, 74 },  /* Prestigous Trappings */
    { AURA,     "arena_prestigeB",   0, RULE_PRESTIGE, 45 },  /* Glorious Aura */
    { AURA,     "arena_prestigeC",   0, RULE_PRESTIGE, 70 },  /* Gladiator Aura */
    { AURA,     "arena_prestigeD",   0, RULE_PRESTIGE, 75 },  /* Prestigous Aura */
    /* leagues: that league's circus quest won */
    { HEADPIECE, "arena_league1",     "plot_circusnovice_dungeon", RULE_QUEST, 0 },  /* Novice League Headpiece */
    { HEADPIECE, "arena_league2",     "plot_circusapprentice_dungeon", RULE_QUEST, 0 },  /* Apprentice League Headpiece */
    { HEADPIECE, "arena_league3",     "plot_circusveteran_dungeon", RULE_QUEST, 0 },  /* Veteran League Headpiece */
    { HEADPIECE, "arena_league4",     "plot_circuschampion_dungeon", RULE_QUEST, 0 },  /* Champion League Headpiece */
    { HEADPIECE, "arena_league5",     "plot_circusringmaster_dungeon", RULE_QUEST, 0 },  /* Darkest League Headpiece */
    /* Challenger, Contender, Ringmaster: game achievements that count in our circus (dazes, enemy heart attacks),
       otherwise our own circus trackers (banner_enemy_killed, hk_heart_attack, banner_circus_results) */
    { CREST,    "arena_achievementA", "plot_circusnovice_dungeon", RULE_QUEST, 0 },  /* Challenger Crest: a novice circus fight won */
    { POLE,     "arena_achievementA", 0, RULE_ANY_CIRCUS_WIN, 0 },  /* Challenger Pole: any circus fight won */
    { POLE,     "arena_achievementB", 0, RULE_ROUND_ONE_KILL, 0 },  /* Contender Pole */
    { HEADPIECE, "arena_achievementA", "arena_first_heartattack" },  /* Challenger Headpiece */
    { HEADPIECE, "arena_achievementC", "arena_heartattack_150" },  /* Ringmaster Headpiece */
    { ORNAMENT, "arena_achievementA", 0, RULE_ALL_CLASSES, 0 },  /* Challenger Ornament */
    { ORNAMENT, "arena_achievementB", 0, RULE_HERO_KILLS, 4 },  /* Contender Ornament */
    { ORNAMENT, "arena_achievementC", 0, RULE_KILLS, 600 },  /* Ringmaster Ornaments */
    { TRAPPINGS, "arena_achievementA", "arena_daze_ten_enemies" },  /* Challenger Trappings */
    { TRAPPINGS, "arena_achievementB", 0, RULE_HERO_HEART_ATTACKS, 4 },  /* Contender Trappings: one hero suffers 4 heart attacks in a raid */
    { TRAPPINGS, "arena_achievementC", 0, RULE_PRESTIGE, 75 },  /* Ringmaster Trappings: max prestige */
    { AURA,     "arena_achievementB", 0, RULE_NO_TRINKET_WIN, 0 },  /* Contender Aura */
    { AURA,     "arena_achievementC", 0, RULE_PERFECT_WINS, 10 },  /* Ringmaster Aura */
    { CREST,     "arena_achievementB", 0, RULE_KILLS, 100 },  /* Contender Crest: 100 circus enemies killed */
    { CREST,     "arena_achievementC", 0, RULE_WINS, 100 },  /* Ringmaster Crest: 100 circus fights won */
};

static const UnlockRule *piece_rule(const BannerPieceDef *d)
{
    for (int r = 0; r < (int)(sizeof(UNLOCK_RULES) / sizeof(UNLOCK_RULES[0])); r++)
        if (UNLOCK_RULES[r].section == d->section && str_equal(UNLOCK_RULES[r].set, d->set)) return &UNLOCK_RULES[r];
    return 0;
}

static const UnlockRule *g_rule[BANNER_PIECE_COUNT];   /* each piece's rule, looked up once at start */

/* The profile's achievements: progression +0x18 ("achievements") and +0x30 ("real_achievements"), each a
   std::vector of 0x10-byte {Achievement*, flags}; Achievement: name char[0x80] at +8, completed at +0x88. */
static int achievement_done(const char *name)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    if (!campaign) return 0;
    for (int list = 0x18; list <= 0x30; list += 0x18) {
        BYTE **v = (BYTE **)(campaign + CAMPAIGN_PROGRESSION + list);
        for (BYTE *e = v[0]; e && e < v[1]; e += 0x10) {
            BYTE *a = *(BYTE **)e;
            if (a && str_equal((const char *)(a + 8), name)) return a[0x88] != 0;
        }
    }
    return 0;
}

/* Won plot quests: progression +0x70 completed_plot_quests_data, std::vector of 0x20-byte entries whose
   first int is id_hash(quest id) (saver 0x56D090). */
static int quest_won(const char *id)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    if (!campaign) return 0;
    BYTE **v = (BYTE **)(campaign + CAMPAIGN_PROGRESSION + 0x70);
    UINT32 h = id_hash(id);
    for (BYTE *e = v[0]; e && e < v[1]; e += 0x20)
        if (*(UINT32 *)e == h) return 1;
    return 0;
}

/* Rules decided at a town visit. First-round kill, one hero's kills and no-trinket win are never met here: their
   own hooks unlock them when it happens. One hero's heart attacks also count when the profile already has the
   arena achievement for it. */
static int rule_met(const UnlockRule *r, int xp)
{
    if (!r) return 0;
    switch (r->kind) {
    case RULE_ACHIEVEMENT:  return achievement_done(r->achievement);
    case RULE_PRESTIGE:     return xp >= r->value;
    case RULE_QUEST:        return quest_won(r->achievement);
    case RULE_KILLS:        return g_kills >= r->value;
    case RULE_ALL_CLASSES:  return (g_killed_classes & ALL_FAMILIES) == ALL_FAMILIES;
    case RULE_PERFECT_WINS: return g_perfect_wins >= r->value;
    case RULE_HERO_HEART_ATTACKS: return achievement_done("arena_survive_multiple_heartattack");
    case RULE_WINS:         return g_wins >= r->value;
    case RULE_ANY_CIRCUS_WIN:
        for (int q = 0; q < 5; q++) if (quest_won(CIRCUS_QUESTS[q])) return 1;
        return 0;
    }
    return 0;
}

static const char *const RULE_NAME[] = { "achievement", "prestige", "quest won", "round one kill",
    "circus kills", "all classes killed", "one hero's kills", "one hero's heart attacks", "no-trinket win",
    "perfect wins", "any circus win", "circus wins" };

static void unlock_piece(int s, int i, int quiet)
{
    const UnlockRule *r = g_rule[g_first[s] + i];
    log_printf("Town menu: banner piece unlocked: %s %s (%s %s %d)%s", piece_def(s, i)->set, SECTION_NAME[s],
               r ? RULE_NAME[r->kind] : "-", r && r->achievement ? r->achievement : "", r ? r->value : 0,
               quiet ? ", known before" : "");
    piece(s, i)->unlocked = 1;
    if (!quiet) piece(s, i)->fresh = g_section_new[s] = 1;
}

/* Unlocks every piece whose rule is met; newly unlocked pieces are saved at once. */
static void check_unlocks(int quiet)                  /* quiet: no "!" (pieces known before) */
{
    int xp = circus_xp(), added = 0, classes = 0;
    for (int f = 0; f < FAMILY_COUNT; f++) if (g_killed_classes & (1 << f)) classes++;
    log_printf("Town menu: banner trackers: prestige %d, kills %d, classes %d/%d, wins %d, perfect wins %d",
               xp, g_kills, classes, FAMILY_COUNT, g_wins, g_perfect_wins);
    for (int s = 0; s < SECTIONS; s++)
        for (int i = 0; i < g_count[s]; i++) {
            if (piece_default(s, i) || piece(s, i)->unlocked) continue;
            if (!rule_met(g_rule[g_first[s] + i], xp)) continue;
            unlock_piece(s, i, quiet);
            added++;
        }
    if (!added) return;
    log_printf("Town menu: %d banner pieces unlocked (prestige %d)", added, xp);
    save_banner();
}

/* ---- circus trackers: the banner file is read, changed and written at once (the game may be quit before the
   next town visit). The copy in memory may be another profile's, so it is read again first. ---- */
#define RAID_ROUND      0x4940   /* int: battle round, 1 = first */
static int g_banner_installed;

static void tracker_load(void)
{
    if (load_banner() == BANNER_OLDER) check_unlocks(1);   /* as a town visit would: pieces known before, no "!" */
}

/* A circus enemy of class family `family` died (hero_cheer's death hook, after the game processed the death). */
void banner_enemy_killed(BYTE *raid, const char *family)
{
    if (!g_banner_installed || !g_active || !raid) return;
    tracker_load();
    g_kills++;
    for (int f = 0; f < FAMILY_COUNT; f++)
        if (str_equal(family, CIRCUS_FAMILIES[f])) g_killed_classes |= 1 << f;
    int round = *(int *)(raid + RAID_ROUND);
    int todo = 0;
    for (int s = 0; s < SECTIONS; s++)
        for (int i = 0; i < g_count[s]; i++) {
            const UnlockRule *r = g_rule[g_first[s] + i];
            if (!r || piece(s, i)->unlocked) continue;
            int met = (r->kind == RULE_ROUND_ONE_KILL && round == 1)
                   || ((r->kind == RULE_KILLS || r->kind == RULE_ALL_CLASSES) && rule_met(r, 0));
            if (!met) continue;
            unlock_piece(s, i, 0);
            todo++;
        }
    save_banner();
    if (todo) log_printf("Town menu: %d banner pieces unlocked by a circus kill (%s, round %d, %d kills)",
                         todo, family, round, g_kills);
}

/* Heart attacks. The game sends a heart attack event to each listening HeroDataAchievement through a
   std::function (_Do_call = vtable slot 2 at 0xE98E90, body 0x523CF0, called as (functor, Event **);
   functor+8 = the achievement, type at +0x270). Event: +0x14 the victim's heart attacks this raid, +0x18 the
   victim is one of the player's heroes, +0x1A meant to be set when the victim survived it. Only the call for
   the type 5 achievement is looked at, so each event is handled once. In practice +0x1A stays 0 for
   player heroes, so the survived flag is not used: the count alone decides (a hero at their Nth heart attack
   survived the ones before). */
#define RVA_SLOT_HEART_ATTACK 0xE98E90
#define RVA_FN_HEART_ATTACK   0x523CF0
typedef UINT64 (*AchievementEventFn)(BYTE *functor, BYTE **ev);
static AchievementEventFn o_heart_attack;

static UINT64 hk_heart_attack(BYTE *functor, BYTE **ev)
{
    UINT64 r = o_heart_attack(functor, ev);
    BYTE *a = *(BYTE **)(functor + 8), *e = *ev;
    if (!g_banner_installed || !g_active || !a || *(int *)(a + 0x270) != 5 || !e[0x18] || !raid_is_circus(current_raid()))
        return r;
    int count = *(int *)(e + 0x14);
    log_printf("Town menu: hero heart attack %d this raid", count);
    tracker_load();
    int todo = 0;
    for (int s = 0; s < SECTIONS; s++)
        for (int i = 0; i < g_count[s]; i++) {
            const UnlockRule *u = g_rule[g_first[s] + i];
            if (!u || u->kind != RULE_HERO_HEART_ATTACKS || count < u->value || piece(s, i)->unlocked) continue;
            unlock_piece(s, i, 0);
            todo++;
        }
    if (todo) { save_banner(); log_printf("Town menu: %d banner pieces unlocked by heart attacks", todo); }
    return r;
}

/* Circus quest end, from raid_end's SetRaidFinishResults hook (every circus quest shows the results screen; the
   game's RaidFinishResultsEvent reaches the achievements only in the arena). Raid finish results: +0x00 quest
   id, +0x2F0 won, +0x430 std::vector of 0x28-byte hero entries (+0 hero id, +5 survived). Each hero is looked up
   in the roster the way QuestCompleteAchievement (0x52A940) does it: Campaign::Current +0x20 std::vector<Hero *>
   (+0x728 further when 0x2A6D4BB is set), Hero +0 id; Hero +0x12FC = enemies killed in this raid. A hero's
   trinkets are an inventory at hero+0x1288 holding +0x24 items (Trinket::GetOwnedTrinketIdCountMap, 0x61E0D0). */
#define RESULTS_WON         0x2F0
#define RESULTS_HEROES      0x430
#define RVA_ARENA_MODE      0x2A6D4BB
#define CAMPAIGN_ROSTER     0x20
#define HERO_RAID_KILLS     0x12FC
#define HERO_HEART_ATTACKS  0x1300     /* read by the heart attack event */
#define HERO_TRINKETS       0x1288

static BYTE *roster_hero(int id)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    if (!campaign) return 0;
    if (*(BYTE *)GAME(RVA_ARENA_MODE)) campaign += 0x728;
    BYTE **v = (BYTE **)(campaign + CAMPAIGN_ROSTER);
    for (BYTE **h = (BYTE **)v[0]; h && h < (BYTE **)v[1]; h++)
        if (*h && *(int *)*h == id) return *h;
    return 0;
}

/* A circus raid starts (coin_toss's display init hook). Hero kills and heart attacks are meant per raid, but the
   game only clears them in the hero reset used by the arena, so in a campaign they add up over raids: clear them.
   Not in the arena itself, and not in a profile without the mod. */
void banner_circus_start(void)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    if (!g_banner_installed || !g_active || !campaign || *GAME(RVA_ARENA_MODE)) return;
    BYTE **v = (BYTE **)(campaign + CAMPAIGN_ROSTER);
    for (BYTE **h = (BYTE **)v[0]; h && h < (BYTE **)v[1]; h++)
        if (*h) *(int *)(*h + HERO_RAID_KILLS) = *(int *)(*h + HERO_HEART_ATTACKS) = 0;
}

void banner_circus_results(BYTE *res)
{
    if (!g_banner_installed || !g_active || !res) return;
    const char *quest = (const char *)res;
    if (!res[RESULTS_WON]) { log_printf("Town menu: circus quest lost (%s), not counted", quest); return; }
    int perfect = 1, trinkets = 0, top = 0;
    BYTE *e = *(BYTE **)(res + RESULTS_HEROES), *end = *(BYTE **)(res + RESULTS_HEROES + 8);
    for (; e && e < end; e += 0x28) {
        BYTE *hero = roster_hero(*(int *)e);
        int kills = hero ? (int)*(UINT32 *)(hero + HERO_RAID_KILLS) : -1;
        int worn = hero ? (int)*(UINT32 *)(hero + HERO_TRINKETS + 0x24) : -1;
        log_printf("Town menu: circus hero %d: %s, survived %d, kills %d, trinkets %d", *(int *)e,
                   hero ? "in roster" : "not in roster", e[5], kills, worn);
        if (!e[5]) perfect = 0;
        if (kills > top) top = kills;
        if (worn > 0) trinkets += worn;
    }
    tracker_load();
    if (perfect) g_perfect_wins++;
    g_wins++;
    int todo = 0;
    for (int s = 0; s < SECTIONS; s++)
        for (int i = 0; i < g_count[s]; i++) {
            const UnlockRule *u = g_rule[g_first[s] + i];
            if (!u || piece(s, i)->unlocked) continue;
            if (!((u->kind == RULE_NO_TRINKET_WIN && !trinkets) || u->kind == RULE_ANY_CIRCUS_WIN
                  || (u->kind == RULE_HERO_KILLS && top >= u->value)
                  || ((u->kind == RULE_PERFECT_WINS || u->kind == RULE_WINS) && rule_met(u, 0))
                  || (u->kind == RULE_QUEST && str_equal(quest, u->achievement))))
                continue;
            unlock_piece(s, i, 0);
            todo++;
        }
    save_banner();
    log_printf("Town menu: circus quest won (%s, perfect %d, %d trinkets worn, top hero %d kills), %d wins, %d perfect wins%s",
               quest, perfect, trinkets, top, g_wins, g_perfect_wins, todo ? ", banner pieces unlocked" : "");
}

static const VtableHook BANNER_EVENT_HOOKS[1] = {
    { RVA_SLOT_HEART_ATTACK, RVA_FN_HEART_ATTACK, (void *)hk_heart_attack, (void **)&o_heart_attack },
};

static void hk_create_panels(BYTE *town)
{
    o_create_panels(town);
    g_picture_added = 0;
    if (!g_active) return;                            /* mod not enabled in this profile */
    BYTE *node = map_find(*(BYTE **)GAME(RVA_LAYOUTS), type_hash(), LAYOUT_NODE_KEY);
    if (!node) { log_printf("Town menu: no circus_banner_layout"); return; }
    BYTE **slot = ((BYTE **(*)(BYTE *, BYTE *))GAME(RVA_FN_PICTURE_AT))(town + TOWN_PICTURES, g_type);
    if (!slot || *slot) { log_printf("Town menu: picture slot %s", slot ? "already used" : "missing"); return; }
    BYTE *pic = (BYTE *)game_new(PICTURE_SIZE);
    memset(pic, 0, PICTURE_SIZE);
    ((BYTE *(*)(BYTE *, BYTE *, BYTE *, int))GAME(RVA_FN_PICTURE_CTOR))(pic, g_type, node + LAYOUT_NODE_VALUE, 0);
    *(const char **)(pic + PICTURE_ENTER_SOUND) = "/ui/town/pit_banner_open";   /* the arena banner's (0x66B4B0; ui_town.bank) */
    *slot = pic;
    g_picture_added = 1;
    read_unlock_switch();
    int loaded = load_banner();
    check_unlocks(loaded == BANNER_OLDER);
    if (loaded == BANNER_FIRST) {                     /* first run in this profile: everything selectable is new, like a new building */
        for (int s = 0; s < SECTIONS; s++)
            for (int i = 0; i < g_count[s]; i++)
                if (piece_earned(s, i)) piece(s, i)->fresh = g_section_new[s] = 1;
        save_banner();
    }
    alert_create();
    for (int s = 0; s < SECTIONS; s++)                /* a saved piece this profile does not own flies the default */
        if (!piece_owned(s, g_choice[s])) g_choice[s] = 0;
    /* Load every banner image now: an image loaded on first use is blank for a few frames (flicker). */
    for (int s = 0; s < SECTIONS; s++) {
        for (int i = 0; i < g_count[s]; i++) {
            art_ready(&piece(s, i)->town);
            art_ready(&piece(s, i)->preview);
            art_ready(&piece(s, i)->card);
        }
        art_ready(&g_section_icon[s]);
    }
    art_ready(&g_section_selected);
    art_ready(&g_card_selected);
    art_ready(&g_card_lock);
    art_ready(&g_apply);
    for (int s = 0; s < SECTIONS; s++)                  /* only the rarities in use */
        for (int i = 0; i < g_count[s]; i++) art_ready(&g_rarity_frame[piece_def(s, i)->rarity]);
    for (int k = 0; k < SCROLL_ART; k++) art_ready(&g_scroll_art[k]);
    art_ready(&g_grid_v);
    art_ready(&g_grid_h);
}

/* ---- town banner: hangs from the top-left corner in place of the crest, like the arena banner ---- */

/* The estate nameplate is drawn every frame on the town screen, also while zooming and while a building
   screen is open; the banner is drawn right after it, on the same GUI layer (under building screens). */
static int g_hovered;                                  /* the town highlights our building (name pass, last frame) */

static void hk_nameplate_draw(void)
{
    ((void (*)(void))GAME(RVA_FN_NAMEPLATE_DRAW))();
    if (g_frames_closed < 2) g_frames_closed++;
    if (!g_picture_added || *GAME(RVA_IN_ARENA_LAYER)) return;   /* shown with the arena DLC too, but not on the arena layer (it has its own banner) */
    float bright = g_hovered ? g_highlight : 1.0f;     /* mouseover: brighter, like the arena banner */
    for (int s = 0; s < SECTIONS; s++) {
        const float *o = piece_def(s, g_choice[s])->town_offset;
        draw_art_bright(&piece(s, g_choice[s])->town, g_banner_pos[0] + o[0], g_banner_pos[1] + o[1], 1, 1, bright);
    }
    g_hovered = 0;                                     /* set again by this frame's name pass while hovered */
}

/* Hover test: the town builds a GUI button per building from its 3D position and box, then tests the
   mouse. Ours gets a fixed rectangle over the banner instead. */
static void *hk_hover_button(void *result, BYTE *button, void *fn, void *rect)
{
    if (*(UINT32 *)(button + HOVER_BUTTON_ID) == type_hash() + HOVER_ID_SALT) {
        *(float *)(button + HOVER_BUTTON_X) = g_hover_rect[0];
        *(float *)(button + HOVER_BUTTON_Y) = g_hover_rect[1];
        *(float *)(button + HOVER_BUTTON_W) = g_hover_rect[2];
        *(float *)(button + HOVER_BUTTON_H) = g_hover_rect[3];
    }
    return ((void *(*)(void *, BYTE *, void *, void *))GAME(RVA_FN_HOVER_BUTTON))(result, button, fn, rect);
}

/* Town "!": the game shows it while a building has an unseen page (ours: until the banner is first opened);
   ours also while a section has new pieces that were not clicked, or any new piece's card was not hovered yet. */
static char (*o_alert)(BYTE *pic);

static char banner_alert_wanted(void)
{
    for (int s = 0; s < SECTIONS; s++)
        if (g_section_new[s]) return 1;
    for (int i = 0; i < BANNER_PIECE_COUNT; i++)
        if (g_piece[i].fresh) return 1;
    return 0;
}

static char hk_alert(BYTE *pic)
{
    char wanted = o_alert(pic);
    BYTE *type = *(BYTE **)(pic + PICTURE_TYPE);
    if (!type || *(UINT32 *)(type + TYPE_HASH) != type_hash()) return wanted;
    if (!wanted) wanted = banner_alert_wanted();
    return wanted;
}

/* Building-name pass: ours is drawn at a fixed spot next to the banner (translation of the current
   transform, which the pass set to the building's projected position). */
static void hk_name_draw(BYTE *pic, char hovered)
{
    BYTE *type = *(BYTE **)(pic + PICTURE_TYPE);
    if (type && *(UINT32 *)(type + TYPE_HASH) == type_hash()) {
        g_hovered = hovered != 0;
        UINT32 index = *(UINT32 *)GAME(RVA_XFORM_INDEX);
        float *cur = (float *)GAME(RVA_XFORM_CURRENT), *top = (float *)(GAME(RVA_XFORM_STACK) + index * 0x40);
        cur[12] = top[12] = g_name_pos[0];
        cur[13] = top[13] = g_name_pos[1];
    }
    ((void (*)(BYTE *, char))GAME(RVA_FN_NAME_DRAW))(pic, hovered);
}

/* A GUI building (draw_as_gui) loads no sprite; the world draw would use it anyway. */
static void (*o_picture_draw)(BYTE *pic, char a2, void *a3);

static void hk_picture_draw(BYTE *pic, char a2, void *a3)
{
    if (*(void **)(pic + PICTURE_SPRITE)) o_picture_draw(pic, a2, a3);
}

/* ---- menu: preview, section column and piece grid inside the empty building screen ---- */

static void (*o_empty_draw)(BYTE *display);
static SHORT (WINAPI *p_key_state)(int);
static int g_was_down;

/* Grid card frame position for piece i of the current section at the scroll position; 0 if wholly outside the
   visible rows (a row sliding in or out is drawn and cut by the grid clip). */
static int card_pos(int i, float *x, float *y)
{
    float row = (float)(i / GRID_COLUMNS) - g_scroll_px / g_grid_step[1];
    if (row <= -1.0f || row >= (float)GRID_ROWS) return 0;
    *x = g_grid_pos[0] + (i % GRID_COLUMNS) * g_grid_step[0];
    *y = g_grid_pos[1] + row * g_grid_step[1];
    return 1;
}

static int inside(float mx, float my, float x, float y, float w, float h)
{
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

/* Mouse over piece i's card frame, within the grid clip (the cut-off part of a sliding row is not hit). */
static int card_hit(int i, float mx, float my, float *x, float *y)
{
    return card_pos(i, x, y) && inside(mx, my, *x, *y, g_card_size[0], g_card_size[1])
        && inside(mx, my, g_grid_clip[0], g_grid_clip[2], g_grid_clip[1] - g_grid_clip[0], g_grid_clip[3] - g_grid_clip[2]);
}

/* Scroll range of the current section in GUI pixels: rows beyond the visible 3, 0 when they all fit. */
static float scroll_range(void)
{
    int extra = (g_count[g_section] + GRID_COLUMNS - 1) / GRID_COLUMNS - GRID_ROWS;
    return extra > 0 ? extra * g_grid_step[1] : 0.0f;
}

static void scroll_to(float px)
{
    float range = scroll_range();
    g_scroll_target = px > range ? range : px < 0 ? 0 : px;
}

/* The shown scroll glides to the target, as the arena's grid and pip do (about 0.25 s, fast at first),
   frame-rate independent. */
static void scroll_glide(void)
{
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = g_scroll_tick ? (float)(now.QuadPart - g_scroll_tick) / (float)freq.QuadPart : 0.0f;
    g_scroll_tick = now.QuadPart;
    if (dt > 0.1f) dt = 0.1f;
    float k = dt * SCROLL_GLIDE_RATE;
    if (k > 1.0f) k = 1.0f;
    g_scroll_px += (g_scroll_target - g_scroll_px) * k;
    if (g_scroll_px - g_scroll_target < 0.25f && g_scroll_px - g_scroll_target > -0.25f) g_scroll_px = g_scroll_target;
}

/* Scrollbar pip (24x24): its top runs from pip_top() (scrolled to the top) to pip_top() + pip_travel(). */
static float pip_top(void) { return g_scroll_pos[1] + 24; }
static float pip_travel(void) { return (g_scroll_bottom - 26) - (g_scroll_pos[1] + 24) - 24; }
static float pip_y(void) { float r = scroll_range(); return pip_top() + (r > 0 ? g_scroll_px / r : 0) * pip_travel(); }

static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

/* ---- piece tooltip: the game's own tooltip (Gui_Tooltip), filled like the arena designer's banner piece
   tooltip (0x53F7B0) and queued with 0x27A170; the game draws the queue on top at the end of the frame. ---- */
#define RVA_FN_TT_LINES_INIT   0x398DD0    /* (lines *): 32 empty text lines */
#define RVA_FN_TT_PUSH         0x27A170    /* (tooltip *, char force): copy into the queue with the current transform */
#define RVA_TT_FONT_ID         0x262C938   /* uint: tooltip font id */
#define RVA_TT_TITLE_COLOUR    0x262CAF8   /* uint: tooltip title colour id */
#define RVA_TT_BACKGROUND      0x10AF538   /* tooltip background: float, texture at +0x18, 16 bytes at +4 (padding) */
#define RVA_TT_OFFSET          0x2C00784   /* float x, y added to the tooltip position */
#define TT_SIZE                0x558
#define TT_LINES               0x20        /* text lines, 0x28 each */
#define TT_LINE_COUNT          0x520
#define TT_TEXTURE             0x528
#define TT_EXCLUSIVE           0x550       /* byte: replaces tooltips queued earlier this frame */

static void tooltip_line_ex(BYTE *tt, const char *text, UINT32 colour_id, UINT16 flags)
{
    BYTE buffer[0x100], found = 0;
    BYTE *c = ((BYTE *(*)(BYTE *, UINT32, BYTE *))GAME(RVA_FN_COLOUR_ENTRY))(buffer, colour_id, &found);
    UINT32 n = *(UINT32 *)(tt + TT_LINE_COUNT);
    if (n >= 32) return;
    *(UINT32 *)(tt + TT_LINE_COUNT) = n + 1;
    BYTE *line = tt + TT_LINES + n * 0x28;
    *(void **)line = ((void *(*)(UINT32))GAME(RVA_FN_FONT_FIND))(*(UINT32 *)GAME(RVA_TT_FONT_ID));
    memcpy(line + 0x08, c + 0x44, 8);
    *(UINT16 *)(line + 0x10) = flags;                   /* 1: text; 0x101: separator (0x7E5100) */
    memcpy(line + 0x12, c + 0x12, 6);
    *(const char **)(line + 0x18) = text;               /* must outlive the frame: the queue keeps the pointer */
    line[0x20] = 0;
    memcpy(line + 0x21, c + 0x21, 3);
    *(UINT32 *)(line + 0x24) = (UINT32)str_len(text);
}

static void tooltip_line(BYTE *tt, const char *text, UINT32 colour_id) { tooltip_line_ex(tt, text, colour_id, 1); }

/* dst = fmt with its first %s replaced by arg */
static void format_s(char *dst, int size, const char *fmt, const char *arg)
{
    int n = 0;
    for (const char *f = fmt; *f && n < size - 1; f++) {
        if (f[0] == '%' && f[1] == 's' && arg) { for (const char *a = arg; *a && n < size - 1; a++) dst[n++] = *a; arg = NULL; f++; }
        else dst[n++] = *f;
    }
    dst[n] = 0;
}

static const char *localized_or(const char *key, const char *fallback) { const char *s = game_string(key); return s ? s : fallback; }

/* Unlock lines, like the arena's reward lines (0x7E5100): "Unlock:\n<rule>" in the locked colour, or
   "Completed:\n<rule>" in the earned colour, then a separator of underscores. Default pieces have none.
   Rule text: the piece's own string circus_banner_req_<set>_<section> (the same text locked and owned, as the
   arena shows). The arena's colours reward_locked, reward_earned and reward_separator (the arena reads their
   ids from 0x2A911A4, 0x2A91434, 0x2A912A8, which stay unset without the arena) are defined again in the mod's
   colours/circus_banner.colours.darkest. */
static void tooltip_unlock_lines(BYTE *tt, int owned, const BannerPieceDef *d)
{
    static char line[192];
    char key[96];
    str_copy(key, "circus_banner_req_", sizeof(key));
    str_cat(key, d->set, sizeof(key));
    str_cat(key, "_", sizeof(key));
    str_cat(key, SECTION_NAME[d->section], sizeof(key));
    const char *text = localized_or(key, "");
    format_s(line, sizeof(line), localized_or(owned ? "circus_banner_completed_format" : "circus_banner_unlock_format",
                                              owned ? "Completed:\n%s" : "Unlock:\n%s"), text);
    tooltip_line(tt, line, id_hash(owned ? "reward_earned" : "reward_locked"));
    tooltip_line_ex(tt, "_____________________", id_hash("reward_separator"), 0x101);
}

/* The game's OK message box, as the arena designer shows "cannot apply" (0x643448): (popups, text,
   std::function<void()> *on_close). An empty std::function is 0x40 zero bytes (impl pointer at +0x38).
   The click that closes it would also reach the designer under it, so the next click is swallowed. */
#define RVA_POPUPS        0x118E5D0   /* global: popup manager */
#define RVA_FN_POPUP_OK   0x7C6FC0
static int g_swallow_click;

static void show_popup(const char *text)
{
    BYTE *popups = *(BYTE **)GAME(RVA_POPUPS);
    if (!popups) return;
    static BYTE no_callback[0x40];
    memset(no_callback, 0, sizeof(no_callback));
    ((void (*)(BYTE *, const char *, BYTE *))GAME(RVA_FN_POPUP_OK))(popups, text, no_callback);
    g_swallow_click = 1;
}

static void draw_tooltip(float x, float y, const BannerPieceDef *d, int owned, int has_rule)
{
    static char name_buf[96];
    static BYTE tt[TT_SIZE];
    char id[96];
    str_copy(id, "circus_banner_", sizeof(id));
    str_cat(id, d->set, sizeof(id));
    str_cat(id, "_", sizeof(id));
    str_cat(id, SECTION_NAME[d->section], sizeof(id));
    const char *name = game_string(id);
    if (!name) { str_copy(name_buf, id, sizeof(name_buf)); name = name_buf; }
    str_copy(id, "circus_banner_rarity_", sizeof(id));
    str_cat(id, RARITY_NAME[d->rarity], sizeof(id));
    const char *rarity = localized_or(id, "");

    memset(tt, 0, sizeof(tt));
    *(float *)(tt + 0x0C) = 1.0f;
    ((void (*)(BYTE *))GAME(RVA_FN_TT_LINES_INIT))(tt + TT_LINES);
    *(int *)(tt + TT_TEXTURE + 4) = -1;
    BYTE *bg = GAME(RVA_TT_BACKGROUND);
    tex_assign((Texture *)(tt + TT_TEXTURE), (Texture *)(bg + 0x18));
    memcpy(tt + 0x538, bg, 4);
    memcpy(tt + 0x53C, bg + 4, 16);
    const float *offset = (const float *)GAME(RVA_TT_OFFSET);
    *(float *)(tt + 0x04) = x + offset[0];
    *(float *)(tt + 0x08) = y + offset[1];
    *(int *)(tt + 0x10) = 1;
    tt[0x18] = 1;
    if (has_rule) tooltip_unlock_lines(tt, owned, d);
    tooltip_line(tt, name, *(UINT32 *)GAME(RVA_TT_TITLE_COLOUR));
    tooltip_line(tt, rarity, id_hash(RARITY_NAME[d->rarity]));
    tt[TT_EXCLUSIVE] = 1;
    ((void (*)(BYTE *, char))GAME(RVA_FN_TT_PUSH))(tt, 1);
    Texture *t = (Texture *)(tt + TT_TEXTURE);           /* the queue took its own copy */
    if (t->a >= 0 && t->b >= 0) {
        void *resmgr = *(void **)GAME(RVA_RESMGR_PTR);
        if (resmgr) ((void (*)(void *, Texture *))GAME(RVA_FN_TEX_RELEASE))(resmgr, t);
    }
}

/* Scrollbar like the arena designer's: arrows, a stretched track and a pip at the scroll position. */
static void draw_scrollbar(void)
{
    float x = g_scroll_pos[0], top = g_scroll_pos[1] + 24, bottom = g_scroll_bottom - 26;
    draw_art(&g_scroll_art[SCROLL_UP], x, g_scroll_pos[1]);
    draw_art(&g_scroll_art[SCROLL_DOWN], x, g_scroll_bottom - 25);
    float track_x = x + 10;
    draw_art(&g_scroll_art[SCROLL_TOP], track_x, top);
    draw_art_scaled(&g_scroll_art[SCROLL_MID], track_x, top + 12, 1, (bottom - top - 24) / 29.0f);
    draw_art(&g_scroll_art[SCROLL_BOTTOM], track_x, bottom - 12);
    draw_art(&g_scroll_art[SCROLL_PIP], track_x - 1.5f, pip_y());
}

static void hk_empty_draw(BYTE *display)
{
    int ours = *(UINT32 *)(display + DISPLAY_TYPE_HASH) == type_hash();
    o_empty_draw(display);
    if (!ours) return;

    /* Menu opened (it wasn't drawn last frame): picks start from the applied banner. */
    LONG wheel = InterlockedExchange(&g_wheel, 0);
    if (g_frames_closed > 1) {
        watch_wheel();
        memcpy(g_pending, g_choice, sizeof(g_choice));
        g_scroll_px = g_scroll_target = 0;
        g_scroll_tick = 0;
        g_pip_drag = 0;
        wheel = 0;                                     /* steps from before the menu opened */
        read_unlock_switch();
        check_unlocks(0);                              /* achievements can't change while the menu is open */
        g_alert_tick = 0;
    }
    g_frames_closed = 0;
    if (g_section_new[g_section]) { g_section_new[g_section] = 0; save_banner(); }   /* the shown section is seen, like a building's tab */
    alert_update();

    float mx = *(float *)GAME(RVA_MOUSE_X), my = *(float *)GAME(RVA_MOUSE_Y);
    int down = p_key_state && (p_key_state(VK_LBUTTON) & 0x8000);
    /* wheel over the grid: a third of the range per notch; a held pip follows the mouse */
    float range = scroll_range();
    if (wheel && inside(mx, my, g_wheel_area[0], g_wheel_area[1], g_wheel_area[2] - g_wheel_area[0], g_wheel_area[3] - g_wheel_area[1]))
        scroll_to(g_scroll_target - wheel * range / SCROLL_NOTCHES);
    if (!down) g_pip_drag = 0;
    if (g_pip_drag && range > 0) scroll_to((my - g_pip_grab - pip_top()) / pip_travel() * range);
    scroll_to(g_scroll_target);                        /* section changed: keep inside its range */
    scroll_glide();
    int changed = 0;
    for (int s = 0; s < SECTIONS; s++) changed |= g_pending[s] != g_choice[s];
    int blocked = 0;                                   /* a previewed piece is not owned: Apply All refused */
    for (int s = 0; s < SECTIONS; s++) blocked |= !piece_owned(s, g_pending[s]);

    /* preview (picked pieces), section column, piece grid, Apply All */
    for (int s = 0; s < SECTIONS; s++) {
        const float *o = piece_def(s, g_pending[s])->preview_offset;
        draw_art(&piece(s, g_pending[s])->preview, g_preview_pos[0] + o[0], g_preview_pos[1] + o[1]);
    }
    float x, y;
    /* section icons and piece cards brighten under the mouse, like the arena designer's */
    for (int i = 0; i < SECTIONS; i++) {
        y = g_section_pos[1] + i * g_section_step;
        float b = inside(mx, my, g_section_pos[0], y, g_section_size, g_section_size) ? g_section_highlight : 1.0f;
        draw_art_bright(&g_section_icon[SECTION_COLUMN[i]], g_section_pos[0], y, 1, 1, b);
        if (SECTION_COLUMN[i] == g_section) draw_art_bright(&g_section_selected, g_section_pos[0], y, 1, 1, b);
        if (g_section_new[SECTION_COLUMN[i]]) draw_alert(g_section_pos[0] + g_section_alert_offset[0], y + g_section_alert_offset[1]);
    }
    int hovered = -1;
    float hover_x = 0, hover_y = 0;
    ((void (*)(float, float, float, float))GAME(RVA_FN_GUI_PUSH_CLIP))(g_grid_clip[0], g_grid_clip[1], g_grid_clip[2], g_grid_clip[3]);
    /* grid lines under the cards, empty cells included: every row in view (at least the 3 visible ones) */
    {
        int rows = (g_count[g_section] + GRID_COLUMNS - 1) / GRID_COLUMNS;
        int all = rows > GRID_ROWS ? rows : GRID_ROWS;
        for (int r = 0; r < all; r++) {
            float ry = g_grid_pos[1] + ((float)r - g_scroll_px / g_grid_step[1]) * g_grid_step[1];
            if (ry <= g_grid_pos[1] - g_grid_step[1] || ry >= g_grid_pos[1] + GRID_ROWS * g_grid_step[1]) continue;
            draw_art(&g_grid_v, g_grid_pos[0] + g_grid_v_offset[0], ry + g_grid_v_offset[1]);   /* the 6 lines between the 7 columns */
            if (r < all - 1) draw_art(&g_grid_h, g_grid_pos[0] + g_grid_h_offset[0], ry + g_grid_h_offset[1]);
        }
    }
    for (int i = 0; i < g_count[g_section]; i++)
        if (card_pos(i, &x, &y)) {
            int over = card_hit(i, mx, my, &x, &y);
            int owned = piece_owned(g_section, i);
            float b = (over ? g_card_highlight : 1.0f) * (owned ? 1.0f : g_locked_brightness);   /* locked: dimmed art, like the arena */
            /* rarity frame (opaque) under the card, like trinkets */
            draw_art_bright(&g_rarity_frame[piece_def(g_section, i)->rarity], x + g_card_inset, y + g_card_inset, 1, 1, b);
            draw_art_bright(&piece(g_section, i)->card, x + g_card_inset, y + g_card_inset, 1, 1, b);
            if (!owned) draw_art(&g_card_lock, x + g_card_inset, y + g_card_inset + CARD_LOCK_Y);
            if (i == g_pending[g_section]) draw_art_bright(&g_card_selected, x, y, 1, 1, over ? g_card_highlight : 1.0f);
            if (over) { hovered = i; hover_x = x; hover_y = y; }
            if (over && piece(g_section, i)->fresh) { piece(g_section, i)->fresh = 0; save_banner(); }   /* seen on mouseover */
            if (piece(g_section, i)->fresh) draw_alert(x + g_card_alert_offset[0], y + g_card_alert_offset[1]);
        }
    ((void (*)(void))GAME(RVA_FN_GUI_POP_CLIP))();
    draw_scrollbar();                                  /* always shown, like the arena's (pip at the top when nothing scrolls) */
    /* Apply All: button art and label brighten under the mouse, like the arena designer's. The label is "notable"
       (the building titles' colour, town_name), or grey (reward_locked) while a previewed piece is locked, as in the arena. */
    float apply_bright = inside(mx, my, g_apply_pos[0], g_apply_pos[1], 200, 64) ? g_highlight : 1.0f;
    draw_art_bright(&g_apply, g_apply_pos[0], g_apply_pos[1], 1, 1, apply_bright);
    draw_text_centred(localized_or("str_banner_customization_save", ""), g_apply_pos[0] + g_apply_text_offset[0],
                      g_apply_pos[1] + g_apply_text_offset[1], "town_estate_title", blocked ? "reward_locked" : "notable", apply_bright);
    if (hovered >= 0 && !g_swallow_click)                /* no tooltip over the popup */
        draw_tooltip(hover_x + g_card_size[0], hover_y, piece_def(g_section, hovered),   /* at the card frame's top-right */
                     piece_earned(g_section, hovered), !piece_default(g_section, hovered));   /* the rule's real state, also when [banner_unlock] is off */

    if (down && !g_was_down && g_swallow_click) { g_swallow_click = 0; g_was_down = down; return; }   /* the popup's OK */
    if (down && !g_was_down) {
        for (int i = 0; i < SECTIONS; i++)
            if (inside(mx, my, g_section_pos[0], g_section_pos[1] + i * g_section_step, g_section_size, g_section_size)) {
                if (SECTION_COLUMN[i] != g_section) g_scroll_px = g_scroll_target = 0;   /* new section starts at the top */
                g_section = SECTION_COLUMN[i];
                play_sound("/ui/town/page_open");      /* every click; the game's page/tab sound (stage coach, hero sheet, nomad wagon switch) */
                break;
            }
        for (int i = 0; i < g_count[g_section]; i++) {
            if (card_hit(i, mx, my, &x, &y)) {           /* sound on every click */
                g_pending[g_section] = i;
                play_sound(piece_def(g_section, i)->empty ? "/ui/town/circus_banner_remove" : CHANGE_SOUND[g_section]);
            }
        }
        if (range > 0 && g_scroll_target > 0 && inside(mx, my, g_scroll_pos[0], g_scroll_pos[1], 41, 25)) {
            scroll_to(g_scroll_target - range / SCROLL_NOTCHES);
            play_sound("/ui/town/page_open");
        }
        if (range > 0 && g_scroll_target < range && inside(mx, my, g_scroll_pos[0], g_scroll_bottom - 25, 41, 25)) {
            scroll_to(g_scroll_target + range / SCROLL_NOTCHES);
            play_sound("/ui/town/page_open");
        }
        /* pip: only the pip itself is grabbed (as the arena's; a click on the bare track does nothing) */
        if (range > 0 && inside(mx, my, g_scroll_pos[0] + 8.5f, pip_y(), 24, 24)) {
            g_pip_grab = my - pip_y();
            g_pip_drag = 1;
        }
        if (changed && blocked && inside(mx, my, g_apply_pos[0], g_apply_pos[1], 200, 64)) {
            show_popup(localized_or("str_banner_customization_cannot_save",
                "You cannot apply changes because you are previewing a banner piece that you have not yet unlocked."));
        }
        else if (changed && inside(mx, my, g_apply_pos[0], g_apply_pos[1], 200, 64)) {
            memcpy(g_choice, g_pending, sizeof(g_choice));
            play_sound("/ui/town/circus_banner_save");
            queue_narration("enter_building", "circus_banner_save");   /* audio/circus_banner.narration.json: first save only */
            save_banner();
        }
    }
    g_was_down = down;
}

static const VtableHook MENU_HOOKS[] = {
    { RVA_SLOT_CREATE_PANELS, RVA_FN_CREATE_PANELS, (void *)hk_create_panels, (void **)&o_create_panels },
    { RVA_SLOT_EMPTY_DRAW,    RVA_FN_EMPTY_DRAW,    (void *)hk_empty_draw,    (void **)&o_empty_draw },
    { RVA_SLOT_PICTURE_DRAW,  RVA_FN_PICTURE_DRAW,  (void *)hk_picture_draw,  (void **)&o_picture_draw },
    { RVA_SLOT_ALERT,         RVA_FN_ALERT,         (void *)hk_alert,         (void **)&o_alert },
};

PatchResult town_menu_install(void)
{
    init_type();
    init_pieces();
    for (int i = 0; i < BANNER_PIECE_COUNT; i++) g_rule[i] = piece_rule(&BANNER_PIECES[i]);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) p_key_state = (SHORT (WINAPI *)(int))GetProcAddress(user32, "GetAsyncKeyState");

    const DWORD defs_site[] = { RVA_BUILD_DEFS_CALL };
    const DWORD name_site[] = { RVA_NAME_DRAW_CALL };
    PatchResult a = redirect_calls(defs_site, 1, RVA_FN_BUILD_DEFS, RVA_CAVE_BUILD_DEFS, (const void *)hk_build_defs);
    const DWORD plate_site[] = { RVA_NAMEPLATE_CALL };
    const DWORD hover_site[] = { RVA_HOVER_BUTTON_CALL };
    PatchResult b = redirect_calls(name_site, 1, RVA_FN_NAME_DRAW, RVA_CAVE_NAME_DRAW, (const void *)hk_name_draw);
    PatchResult c = hook_vtable(MENU_HOOKS, sizeof(MENU_HOOKS) / sizeof(MENU_HOOKS[0]));
    PatchResult d = redirect_calls(plate_site, 1, RVA_FN_NAMEPLATE_DRAW, RVA_CAVE_NAMEPLATE, (const void *)hk_nameplate_draw);
    PatchResult e = redirect_calls(hover_site, 1, RVA_FN_HOVER_BUTTON, RVA_CAVE_HOVER, (const void *)hk_hover_button);
    o_heart_attack = (AchievementEventFn)GAME(RVA_FN_HEART_ATTACK);
    PatchResult h = hook_vtable(BANNER_EVENT_HOOKS, 1);
    const DWORD unload_site[] = { RVA_UNLOAD_MODS_CALL };
    PatchResult u = redirect_calls(unload_site, 1, RVA_FN_UNLOAD_MODS, RVA_CAVE_UNLOAD_MODS, (const void *)hk_unload_mods);
    PatchResult r[] = { a, b, c, d, e, h, u };
    int present = 1;
    for (int i = 0; i < 7; i++) {
        if (r[i] == PATCH_FAILED) return PATCH_FAILED;
        if (r[i] != PATCH_PRESENT) present = 0;
    }
    g_banner_installed = 1;
    return present ? PATCH_PRESENT : PATCH_APPLIED;
}
