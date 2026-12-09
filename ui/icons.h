#ifndef UI_ICONS_H
#define UI_ICONS_H
/* Lucide icon font codepoints (lucide-static 1.48.0, font/codepoints.json). */
#define ICON_SEARCH         0xe151u
#define ICON_HEART          0xe0f2u
#define ICON_LIST_MUSIC     0xe2e0u
#define ICON_MUSIC          0xe122u
#define ICON_SLIDERS        0xe29au
#define ICON_PLAY           0xe13cu
#define ICON_PAUSE          0xe12eu
#define ICON_SKIP_BACK      0xe15fu
#define ICON_SKIP_FORWARD   0xe160u
#define ICON_VOLUME         0xe1abu
#define ICON_VOLUME_MUTE    0xe1acu
#define ICON_CROSS          0xe1b2u
#define ICON_CIRCLE         0xe076u
#define ICON_TRIANGLE       0xe192u
#define ICON_SQUARE         0xe167u
#define ICON_USER           0xe19fu
#define ICON_LOADER         0xe10au
#define ICON_SHUFFLE        0xe15eu
#define ICON_REPEAT         0xe146u
#define ICON_REPEAT_ONE     0xe1fdu
#define ICON_HISTORY        0xe1f5u
#define ICON_DEVICES        0xe210u   /* monitor-speaker: Spotify Connect */
#define ICON_QUEUE          0xe1d1u
#define ICON_PALETTE        0xe1ddu
#define ICON_SPARKLES       0xe412u
#define ICON_LAYOUT         0xe1c1u
#define ICON_REORDER        0xe37du
#define ICON_HEADPHONES     0xe0f1u
#define ICON_GAMEPAD        0xe0dfu
#define ICON_PIN            0xe259u
#define ICON_INFO           0xe0f9u
#define ICON_IMAGES         0xe5c4u
#define ICON_DOWNLOAD       0xe0b2u
#define ICON_POWER          0xe140u
#define ICON_LOCK           0xe10bu

/* The same icons filled (Phosphor Fill, @phosphor-icons/web 2.1.2,
 * src/fill/selection.json), for flat themes (style = flat). Same order
 * as ICON_LIST. FILLED_NONE keeps the outline icon: the PSP's button symbols
 * stay as they are printed on the console. Several fills (pause, info,
 * sparkle...) make stb_truetype divide 0 by 0 at some sizes, in a value it
 * then does not use (an edge two pixels wide); harmless with the UI thread's
 * FPU traps off (fpu_no_traps in spotify/ui.c). */
#define FILLED_NONE         0u
#define FILLED_SEARCH       0xe30cu   /* magnifying-glass */
#define FILLED_HEART        0xe2a8u
#define FILLED_LIST_MUSIC   0xe758u   /* books: the library */
#define FILLED_MUSIC        0xe340u   /* music-notes */
#define FILLED_SLIDERS      0xe434u   /* sliders-horizontal */
#define FILLED_PLAY         0xe3d0u
#define FILLED_PAUSE        0xe39eu
#define FILLED_SKIP_BACK    0xe5a4u
#define FILLED_SKIP_FORWARD 0xe5a6u
#define FILLED_VOLUME       0xe44au   /* speaker-high */
#define FILLED_VOLUME_MUTE  0xe45cu   /* speaker-x */
#define FILLED_USER         0xe4c2u
#define FILLED_SHUFFLE      0xe422u
#define FILLED_REPEAT       0xe3f6u
#define FILLED_REPEAT_ONE   0xe3f8u
#define FILLED_HISTORY      0xe1a0u   /* clock-counter-clockwise */
#define FILLED_DEVICES      0xeba4u
#define FILLED_QUEUE        0xe6acu
#define FILLED_PALETTE      0xe6c8u
#define FILLED_SPARKLES     0xe6a2u
#define FILLED_LAYOUT       0xe6d6u
#define FILLED_REORDER      0xe098u   /* arrows-down-up */
#define FILLED_HEADPHONES   0xe2a6u
#define FILLED_GAMEPAD      0xe26eu
#define FILLED_PIN          0xe3e2u
#define FILLED_INFO         0xe2ceu
#define FILLED_IMAGES       0xe836u
#define FILLED_DOWNLOAD     0xe20cu
#define FILLED_POWER        0xe3dau
#define FILLED_LOCK         0xe2d6u   /* key, as in the PSP's own menu */

/* Every icon the UI bakes; keep in sync with the defines above. Before adding
 * one, check that stb_truetype rasterizes it at 12, 16, 24 and 36 px without
 * a floating-point exception: disc-3 (0xe494) raised one at 16 px, which
 * brought the PSP down before the UI thread stopped trapping them. */
#define ICON_LIST ICON_SEARCH, ICON_HEART, ICON_LIST_MUSIC, ICON_MUSIC, ICON_SLIDERS, \
    ICON_PLAY, ICON_PAUSE, ICON_SKIP_BACK, ICON_SKIP_FORWARD, ICON_VOLUME,           \
    ICON_VOLUME_MUTE, ICON_CROSS, ICON_CIRCLE, ICON_TRIANGLE, ICON_SQUARE, ICON_USER, \
    ICON_LOADER, ICON_SHUFFLE, ICON_REPEAT, ICON_REPEAT_ONE, ICON_HISTORY, ICON_DEVICES, \
    ICON_QUEUE, ICON_PALETTE, ICON_SPARKLES, ICON_LAYOUT, ICON_REORDER, ICON_HEADPHONES,     \
    ICON_GAMEPAD, ICON_PIN, ICON_INFO, ICON_IMAGES, ICON_DOWNLOAD, ICON_POWER, ICON_LOCK
#define ICON_FILLED_LIST FILLED_SEARCH, FILLED_HEART, FILLED_LIST_MUSIC, FILLED_MUSIC,   \
    FILLED_SLIDERS, FILLED_PLAY, FILLED_PAUSE, FILLED_SKIP_BACK, FILLED_SKIP_FORWARD,     \
    FILLED_VOLUME, FILLED_VOLUME_MUTE, FILLED_NONE, FILLED_NONE, FILLED_NONE, FILLED_NONE, \
    FILLED_USER, FILLED_NONE, FILLED_SHUFFLE, FILLED_REPEAT, FILLED_REPEAT_ONE,           \
    FILLED_HISTORY, FILLED_DEVICES, FILLED_QUEUE, FILLED_PALETTE, FILLED_SPARKLES,           \
    FILLED_LAYOUT, FILLED_REORDER, FILLED_HEADPHONES, FILLED_GAMEPAD, FILLED_PIN,         \
    FILLED_INFO, FILLED_IMAGES, FILLED_DOWNLOAD, FILLED_POWER, FILLED_LOCK

#endif
