# Singleplayer Butcher's Circus: Overtime

Engine extension for the Singleplayer Butcher's Circus mod (Darkest Dungeon, Steam build). It adds what
the mod's data files can't do on their own. It ships as `winmm.dll`, a proxy DLL that Windows loads next
to `Darkest.exe`. It patches the game in memory at start-up and forwards every real winmm call to the
system DLL. The exe on disk is never changed.

Supported game build: Steam, game build 28385, `_windows\win64\Darkest.exe` SHA256
`F9D914CA1D7D9AD3FF4F151A46E4853E532CE1F5F109F700B0C1381A3F7E0D12`. Every address in the source is for this
exe only. On any other build (including the GOG release of the same version), each patch finds unexpected
bytes, writes nothing, and reports it in `overtime.log`.

## Features

| Feature | What it does |
|---|---|
| Last Hero | Only the last living circus enemy gets the last-hero buffs (`circus_lasthero_*`) and the `tray_last_hero` icon. Corpses never count. |
| Prestige shop | A third Nomad Wagon store, `circus_trinket_supply`, sells every `circus_ringmaster` trinket for prestige. The trinket's `"shard"` value is its prestige price. A trinket unlocks when circus dungeon XP reaches its prestige price (`[unlock]`); locked ones show a lock icon and can't be bought. The stock is one scrolling row where the trinkets of one price share a card (red when unlocked, grey when locked) headed "Prestige Level N", and a rank that is sold out has no card (`[cards]`). |
| Death's door | Circus enemies use the hero rules of Butcher's Circus opponents: death's door, deathblow rolls, stress, afflictions and virtues, plus the death's door, mortality and heart attack debuffs. |
| Damage and crit sound fixes | Hero-mode enemies have no weapon, so they use the monster skill damage and their own monster crit sound. |
| Quest end | Circus quests give no quest-end quirks or diseases. |
| Week | A circus quest doesn't advance the week. Heroes stay in their town activities and the quest board is kept. |
| Bank | No weekly gold interest after a circus quest. |
| Provision skip | A circus quest goes straight from quest select to embark; the forward button reads "Embark" (`[provision]`). |
| Coin toss | Each circus battle starts with a coin toss (arena coin on the Color of Madness transition system). Heads gives the enemies -25% virtue chance; tails gives the heroes -25% virtue chance (`[coin_toss]`). |
| Hero crowd cheers | In circus raids, a hero crit (damage or heal, once per skill) plays `/char/enemy/<class>_vo_crit` and a hero death plays `/char/enemy/<class>_vo_death`: the crowd sounds of circus enemies of the same class. Enemy heal crits play the enemy's own `_vo_crit` too (`[hero_cheer]`). |
| Raid end | A circus win plays a crowd clap (small, medium or large by quest) with the return-to-town popup instead of its jingle; the results play their own music (`[raid_end]`). |
| Trinket return | A ringmaster trinket bought in the prestige shop comes back to the stash at the next town visit when nobody owns it any more, e.g. after a party wipe, the way the game returns plot quest trophies. The purchase is kept in the campaign save (the estate's `darkest_dungeon_trinket_unlocks` list) (`[trinket_return]`). |
| Banner Designer | A banner hangs over the estate crest in town; clicking it opens the Butcher's Circus banner designer (preview, six sections, piece cards, Apply All). The town shows the chosen banner. Pieces unlock by playing the circus: wins, kills, enemy classes killed, heart attacks, prestige and some profile achievements; new pieces get a "!" (`[banner_unlock]`). |

The DLL looks these ids up in the mod, so they must not be renamed:
- quest ids `plot_circus{novice,apprentice,veteran,champion,ringmaster}_dungeon`;
- buffs `circus_lasthero_*`;
- store `circus_trinket_supply`;
- rarity `circus_ringmaster`;
- currency `prestige`;
- town building `circus_banner` and the `circus_banner_*` strings.

## Files in the game folder

`_windows\win64\` holds:
- `winmm.dll`: the extension;
- `overtime.ini`: player settings (prestige unlock, death's door, provision skip, coin toss, hero cheers, trinket return, banner unlock); every line is optional;
- `overtime.log`: written fresh at every start; the first lines show which features were installed.

To uninstall, delete these three files.

## What is saved

The DLL never writes `Darkest.exe`; all patches live in memory. Save data goes through the game's own save
code, into the profile's save folder:
- `persist.circus_banner.json` (new file): the Banner Designer state of the profile: the chosen piece of each
  section, unlocked pieces, pieces not seen yet, and the circus records used by the unlock rules (kills,
  enemy classes killed, wins, perfect wins).
- `persist.estate.json`: prestige-shop purchases are added to the estate's existing
  `darkest_dungeon_trinket_unlocks` list (only with `[trinket_return]` on). The game keeps these ids and
  otherwise ignores them.

Prestige, circus XP, won circus quests and the prestige store's stock are the game's own campaign data.
Without the DLL, a save still loads: the banner file is ignored and the extra trinket ids are unused.

## Advanced settings (for modders)

These keys are not in the shipped `overtime.ini`; add them to change ids the mod data uses. The defaults
match the mod.

| Section | Key | Default |
|---|---|---|
| `[cards]` | `header_key`, `header` | `str_circus_prestige_level`, `Prestige Level %d` (used when the key has no text) |
| `[cards]` | `header_font`, `header_colour`, `header_colour_locked` | `town_roster_number`, `notable`, `neutral` |
| `[sound]` | `buy` | `/town/booth_door` (`none` = silent) |
| `[last_hero]` | `buffs` | `circus_lasthero_DMGlo circus_lasthero_DMGhi circus_lasthero_ACC circus_lasthero_DB` |
| `[deaths_door]` | `buffs`, `recovery_buffs`, `heart_attack_buffs` | the base hero death's door, mortality and heart attack debuffs |
| `[overstressed_modifier]` | `<enemy family>` = `trait chance ...` | `flagellant = berserk 1.0` |
| `[raid_end]` | `clap_small`, `clap_medium`, `clap_large`, `music` | `/ui/crowd_clap_small`, `/ui/crowd_clap_med`, `/ui/crowd_clap_lrg`, `/music/circus_raidresult` |
| `[coin_toss]` | `positive`, `negative` | `circus_coin_heads`, `circus_coin_tails` (torch settings in `scripts/circus.raid_settings.json`) |
| `[coin_toss]` | `timescript`, `flip_sound`, `dim_sound` | `scripts/timescript/circus_coin_toss.times`, `/ui/coinflip_flip`, `/ui/coinflip_lightsdim` |
| `[coin_toss]` | `torch_slot` | `2` (1 or 2; slot 3 belongs to the monsters) |
| `[hero_cheer]` | `<hero class>` | the class itself; `duelist` and `runaway` = `none` (no enemy sounds) |

## Project layout

```
src\main.c           DllMain, feature list, install summary
src\last_hero.c      Last Hero
src\prestige_shop.c  prestige shop
src\deaths_door.c    hero-style death's door, damage and crit sound fixes
src\quest_rules.c    quest-end roll, week skip, bank interest
src\provision_skip.c circus quests skip the provision screen
src\raid_end.c       circus raid end: crowd clap with the return popup, results music
src\trinket_return.c ringmaster trinkets return to the stash after a party wipe
src\coin_toss.c      circus battle-start coin toss (torch-settings transition)
src\hero_cheer.c     hero crit and death crowd sounds in the circus
src\town_menu.c      Banner Designer: town building, designer screen, unlock rules and trackers, banner save
src\banner_pieces.h  banner piece list (sets, sections, rarities, art)
src\stubs.asm        register-exact stubs for the week, interest and crit sound patches
src\game.c           engine helpers (id hash, buff library, raid, vectors)
src\patch.c          patching helpers (code caves, call redirects, vtable hooks)
src\log.c, config.c  overtime.log and overtime.ini
src\runtime.c        memset/memcpy (no C runtime is linked)
src\winmm_exports.h  forwards to System32\winmm.dll
src\version.rc       file version info
tests\selftest.c     offline test: maps the original exe, installs, checks every patch site
config\overtime.ini  default settings
```

## Build and install

1. Run `build.bat`. It needs Visual Studio 2017 or later (any edition, or Build Tools) with the x64 C++
   tools. It produces `build\winmm.dll` (release) and, for the self-test, `build\test\winmm.dll` (adds a
   test-only export) and `build\selftest.exe`.
2. Run `powershell -ExecutionPolicy Bypass -File deploy.ps1 -GameDir "<Darkest Dungeon folder>"`. It runs the
   self-test against the installed `Darkest.exe` and installs the DLL only when the test prints
   `RESULT: ALL OK`. An existing `overtime.ini` is kept unless `-ResetConfig` is passed.

Engine notes (addresses, structures, what each patch changes and why) are in the comments at the top of
each source file.
