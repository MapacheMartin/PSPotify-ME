# PSPotify ME · build personal

> **Este es un build personal**, basado en [PSPotify ME](https://github.com/Luxotick/PSPotify-ME) de Luxotick. Lo uso en un PSP Go con firmware 6.61 y ARK. No es la versión oficial: si algo falla en este build, repórtalo aquí, no en el repo original.

Todo lo que hace la app de base es trabajo de Luxotick y sus colaboradores; este build agrega cambios encima de la versión 0.3.2. Más abajo está el README original (en inglés), ya actualizado con estos cambios.

## Capturas

En un PSP Go (480×272), con el tema Flat.

<table>
<tr>
<td align="center"><img src="docs/screenshots/personal/now-playing-flat.png" width="384" alt="Now Playing con el tema Flat"><br><sub>Now Playing con el tema Flat</sub></td>
<td align="center"><img src="docs/screenshots/personal/compact.png" width="384" alt="El modo compacto, con el slide cerrado"><br><sub>El modo compacto, con el slide cerrado</sub></td>
</tr>
<tr>
<td align="center"><img src="docs/screenshots/personal/connect-remote.png" width="384" alt="Spotify Connect: el PSP controla la música de la PC"><br><sub>Spotify Connect: el PSP controla la música de la PC</sub></td>
<td align="center"><img src="docs/screenshots/personal/devices.png" width="384" alt="SELECT elige dónde suena"><br><sub>SELECT elige dónde suena</sub></td>
</tr>
<tr>
<td align="center"><img src="docs/screenshots/personal/queue.png" width="384" alt="La fila de reproducción del PSP"><br><sub>La fila de reproducción del PSP</sub></td>
<td align="center"><img src="docs/screenshots/personal/queue-remote.png" width="384" alt="La fila de la PC, vista desde el PSP"><br><sub>La fila de la PC, vista desde el PSP</sub></td>
</tr>
<tr>
<td align="center"><img src="docs/screenshots/personal/search.png" width="384" alt="Search"><br><sub>Search</sub></td>
<td align="center"><img src="docs/screenshots/personal/wifi-reconnecting.png" width="384" alt="El Wi-Fi se reconecta solo tras un corte"><br><sub>El Wi-Fi se reconecta solo tras un corte</sub></td>
</tr>
</table>

## Qué cambia en este build

**Spotify Connect** (experimental; se activa en **Settings → Playback → Spotify Connect**)
- Si otro dispositivo ya está sonando, el PSP se vuelve su control remoto: muestra su canción y su fila de reproducción.
- Saltas directo a cualquier canción de la fila, sin pasar una por una.
- **SELECT** en Now Playing elige dónde suena la música: el PSP, la PC o el celular.
- La música pasa del PSP a otro dispositivo y de regreso **conservando el punto de la canción y la fila**. Las recomendaciones de Spotify siguen llegando como recomendaciones, no como canciones agregadas a mano.

**Reposo**
- El PSP no se duerme mientras suena música, ni en el PSP ni en otro dispositivo que controle.
- **Settings → Playback → Sleep when nothing plays**: lo duerme tras 5 a 30 minutos sin música.

**Wi-Fi**
- Si se cae la conexión, se reconecta solo.
- Prueba cada conexión guardada, empezando por la última que funcionó, y espera si el interruptor WLAN está apagado.

**Modo compacto y botones**
- **Modo compacto:** solo Now Playing en pantalla, en grande, con reloj si lo activas (**Settings → Appearance → Clock on compact Now Playing**).
  - En el **PSP Go** aparece al cerrar el slide.
  - En los modelos **sin slide** (PSP-1000, 2000, 3000 y Street) aparece al poner el interruptor de encendido en **HOLD**, si activas **Settings → Controls → HOLD: compact Now Playing**. HOLD bloquea los botones como siempre, así que el PSP puede ir en el bolsillo sin cambiar de canción por accidente.
- En el PSP Go, **Settings → Controls → Closed slide: turn off L and R** evita que L y R cambien de canción en el bolsillo con el slide cerrado.
- **START** abre un menú (seguir escuchando, ver los controles o salir) y **♪** cambia el preset del ecualizador.

**Canciones parecidas**
- Al poner una canción desde Search, después siguen canciones parecidas de Spotify. Se apaga en **Settings → Playback → Autoplay similar songs**.

**Tema Flat**
- Un tema oscuro con estilo plano: íconos rellenos, botón de play blanco e íconos de Settings sin recuadros de color.
- Viene incluido; elígelo en **Settings → Themes**. Para usar el estilo en otro tema, agrega `style = flat` a su `theme.ini`.

## Instalar

1. Descarga `PSPotify-ME-TEST-<número>.zip` de los [Releases de este fork](https://github.com/MapacheMartin/PSPotify-ME/releases).
2. Copia su carpeta `PSP` a la raíz de la Memory Stick, reemplazando los archivos. Tu vinculación con Spotify y tus ajustes se conservan.
3. Abre **PSPotify ME** desde *Game → Memory Stick*. La primera vez se vincula con un código en **spotify.com/pair**, igual que el original.

> **Ojo con las actualizaciones:** la app busca versiones nuevas en la página de Luxotick. Si te ofrece una, es la **oficial**, e instalarla reemplaza este build. Para quedarte con este, elige no actualizar, o apaga la búsqueda en **Settings → About**.

## Ramas

| Rama | Qué es |
|---|---|
| `personal/build-47` | Este build (la rama principal de este fork) |
| `personal/build-46` | El build anterior |
| `master` | Igual al repo original |
| `pr/network-recovery` | Solo la reconexión del Wi-Fi, enviada al repo original |

## Aviso

Proyecto no oficial, sin relación con Spotify ni con Sony. Usa los servicios privados de Spotify, que pueden cambiar o bloquearlo en cualquier momento. Requiere Spotify Premium.

---

# PSPotify ME

> **Work in progress.** It plays full Spotify tracks on real hardware, but expect rough edges and missing features. See [Status](#status).

A native Spotify client for the PlayStation Portable. Everything runs on the PSP itself — no PC, phone app or proxy in the loop. The second CPU, the **Media Engine**, decodes the music while the main CPU handles the network and the interface.

- **XMB-style interface** drawn by the PSP's graphics chip at 60 fps: categories across the top, smooth lists, album covers everywhere.
- **Search**, **Recently played**, **Liked Songs** and your **playlists**.
- A **queue**: add songs with △, reorder them with SELECT; save and remove **Liked Songs** from the same menu.
- **Full tracks** (Ogg Vorbis 160 kbps), streamed: long tracks play through a small buffer instead of filling the RAM.
- **Seek** (hold L/R), **shuffle**, **repeat**, and an **equalizer that runs on the Media Engine**.
- **Themes** you can write in a text file, and **Cover colors**: the theme takes its color from the album art. Make one in the **[theme editor](https://luxotick.github.io/PSPotify-ME/)** in your browser.
- **Make it yours** in Settings: a wallpaper or the blurred album cover behind everything, round or circular covers, compact or text-only lists, three Now Playing layouts, a visualizer, your own equalizer curve, the same loudness for every song, a sleep timer, ○ as confirm, and more.
- Signs in once by pairing at **spotify.com/pair** (like a smart TV), then refreshes silently.
- **TLS 1.2** on the PSP through a bundled BearSSL: the firmware's SSL stops at TLS 1.0, and every Spotify endpoint requires TLS 1.2.

Requires **Spotify Premium**.

<p align="center">
  <a href="https://youtu.be/5UoCwZZf08E">
    <img src="https://img.youtube.com/vi/5UoCwZZf08E/hqdefault.jpg" width="480" alt="PSPotify ME showcase video">
  </a>
  <br>
  <sub>▶ <a href="https://youtu.be/5UoCwZZf08E">Showcase video</a> of the new interface · <a href="https://youtu.be/Er0A1bQupJ0">first version</a></sub>
</p>

<p align="center">
  <img src="docs/screenshots/psp-now-playing.png" width="384" alt="Now Playing on a PSP-3000">
  <img src="docs/screenshots/psp-search.png" width="384" alt="Search results with Cover colors on a PSP-3000">
</p>

<sub>Screenshots from a PSP-3000 (480×272).</sub>

## Requirements

| | |
|---|---|
| Tested consoles | PSP-1000, PSP-2000, PSP-3000 and PSP Go. The PSP-3000 is mine; the others were confirmed by volunteers. |
| Untested | PSP-E1000 (Street) and anything else. Unknown models and Media Engine images refuse safely. Hardware feedback wanted. |
| Firmware | 6.61 with ARK CFW. 6.60 is also accepted on the PSP-1000 (tested) and the PSP Go. The Media Engine bring-up refuses any other firmware. |
| Memory | Works with the default memory layout; ARK's extra-memory (highmem) option is not needed. |
| Network | A Wi-Fi connection saved in the PSP's network settings. The app tries each saved connection in turn, starting with the one that worked last time, and, if none works, opens the PSP's own connection dialog. With the WLAN switch off it waits for it |
| Account | Spotify Premium |

## Install

1. Download `PSPotify-ME.zip` from [Releases](https://github.com/Luxotick/PSPotify-ME/releases) and copy its `PSP` folder to the root of the Memory Stick. You should end up with `ms0:/PSP/GAME/PSPOTIFY/EBOOT.PBP` and the `THEMES` folder next to it.
2. Launch **PSPotify ME** from *Game → Memory Stick*.
3. On the first start the PSP shows a six-letter code. Open **spotify.com/pair** on a phone or computer, sign in and enter the code. The approval page names the client "Spotify for Desktop"; that is expected.
4. Your library appears. Later starts skip pairing.

Updating from an older version keeps your pairing. More detail, plus troubleshooting, is in [docs/SETUP.md](docs/SETUP.md).

## Controls

| Button | In a list | On Now Playing |
|---|---|---|
| ← / → | Change category | Change category |
| ↑ / ↓ | Move (hold to scroll) | The app's volume |
| ✕ | Open / play | Repeat: off, queue, track |
| ○ | Back | — |
| □ | Pause / resume (in Search: type a search) | Pause / resume |
| △ | Song menu: add to queue, save to / remove from Liked Songs. On a playlist: pin it to the top | Shuffle |
| SELECT | In Queue and Settings → Categories: pick a row up, then ↑/↓ to move it | With Spotify Connect on: choose the device that plays; the PSP becomes its remote |
| L / R | Tap: previous (restarts after 3 s) / next song. Hold: seek back / forward | Same |
| START | Menu: keep listening, see the controls, or quit | Same |
| VOL − / + | The PSP's volume | Same |
| ♪ | Next equalizer preset | Same |
| Close the slide (PSP Go) | Now Playing on its own (with the clock if **Settings → Appearance → Clock on compact Now Playing** is on), until the slide opens again. **Settings → Controls → Closed slide: turn off L and R** (PSP Go only) stops the shoulders from skipping songs in a pocket | Same |
| HOLD | Locks the buttons. With **Settings → Controls → HOLD: compact Now Playing**, also shows Now Playing on its own, as the closed slide does | Same |

In Settings, ✕ or ← / → changes the selected option. **Settings → Controls** can swap ✕ and ○, make L/R only seek or only skip, and change the volume step. The headphone remote's play/pause and next/previous buttons work too (PSP-2000 and later).

## Settings

| Group | What you can change |
|---|---|
| Themes | The color theme (see below) |
| Theme gallery | Download a theme from the [theme site](https://luxotick.github.io/PSPotify-ME/) and switch to it |
| Appearance | Cover colors; background: plain, a blurred copy of the album cover, or the theme's wallpaper; cover shape (square, rounded, circle); text size; list style (comfortable, compact, text only); animations (smooth, fast, off); 12/24-hour clock; button hints; a visualizer on Now Playing |
| Layout | Start screen; Now Playing layout (classic, centered, text only); playlist order (Spotify's, by name, by size) |
| Categories | Reorder (SELECT, ↑/↓) or hide (✕) the categories across the top |
| Sound | Equalizer presets or your own five bands; same loudness for every song (Spotify's normalization values) |
| Playback | Sleep timer, which pauses or turns the PSP off when it ends; battery saver (fewer frames while idle); CPU speed |
| Controls | Confirm button, L/R behavior, volume step, headphone remote, compact Now Playing on HOLD; on the PSP Go, L and R with the slide closed |
| About | The version, and updates: the app checks at start (you can turn that off) and asks before installing a new release in place, keeping the old EBOOT as `EBOOT.OLD`; it runs the next time you start the app |
| Quit | Back to the PSP menu (also in the START menu) |

Everything is saved to `settings.ini` next to the EBOOT, which you can also edit by hand.

## Themes

Each folder in `PSP/GAME/PSPOTIFY/THEMES/` is a theme. Pick one under **Settings**. A theme is one text file, `theme.ini`:

```ini
name = Midnight
background = #0E0F13
surface = #1B1D24
text = #F2F2F2
text_dim = #9EA3AE
accent = #1ED760
```

Copy a folder, change the colors in Notepad and it shows up in Settings. A missing or malformed line keeps the default color.

Optional lines go further:

```ini
highlight = #FFFFFF      # title of the selected row (default: text)
progress = #1ED760       # filled part of the progress bars (default: accent)
player_bar = #1B1D24     # the mini player at the bottom (default: surface)
icons = #F2F2F2          # the category icons (default: text)
style = flat             # filled icons, a white play button, plain Settings icons (default: classic)
wallpaper = wall.jpg     # a JPEG or PNG in the theme's folder
wallpaper_dim = 40       # 0-100: how much of the background color lies over it
```

A wallpaper shows when **Settings → Appearance → Background** is set to *Theme wallpaper*. Any size works (it is cropped to the screen's shape); 480×272 looks sharpest and loads fastest.

**Cover colors** (Settings, on by default) tints the theme with the dominant color of the playing track's album art. A dark theme stays dark and a light one light; only the hue changes, so text stays readable.

To try themes without the PSP, the [PC preview](docs/PREVIEW.md) reloads `theme.ini` the moment you save it.

### Theme editor and gallery

The [theme site](https://luxotick.github.io/PSPotify-ME/) runs this interface in the browser (WebAssembly, the same theme parser as the PSP): pick colors and a wallpaper, watch the screen change, and download the theme as a zip ready for `PSP/GAME/PSPOTIFY/`. Its gallery is this repository's `themes/` folder.

**Share your theme** with a pull request:

1. Make it in the editor and download it.
2. Fork this repository and add the folder from inside the zip's `THEMES` as `themes/<Your theme>/`: `theme.ini`, plus the wallpaper if it has one (GitHub's *Add file → Upload files* works).
3. Open a pull request. The check builds the site with your theme, and once it is merged the gallery shows it with a preview picture.

One folder per theme, a folder name in plain letters and numbers (up to 31), and a wallpaper you made or may share, under 2 MB (480×272 is best). The site is built from `site/` by `scripts/build_site.py` (see [docs/PREVIEW.md](docs/PREVIEW.md#theme-site)).

## How it works

```
                        main CPU (Allegrex, 333 MHz)                         Media Engine
 ┌────────────────────────────────────────────────────────────────────┐   ┌───────────────┐
 │ UI thread       XMB interface ── sceGu (graphics chip), 60 fps     │   │               │
 │ loaders         lists, search, covers ── spclient / i.scdn.co      │   │  stb_vorbis   │
 │ player thread   metadata → audio key (AP) → storage-resolve        │   │  frame decode │
 │ fetch thread    CDN download → AES-128-CTR decrypt → stream ring ──┼──►│  + equalizer  │
 │ keepalive       AP pings, next-track prefetch                      │   │  → s16 PCM    │
 │ audio out       PCM ring ◄─────────────────────────────────────────┼───┤               │
 └────────────────────────────────────────────────────────────────────┘   └───────────────┘
```

1. **Sign-in.** The PSP pairs once through Spotify's OAuth device flow and keeps the refresh token. The access token logs in to Spotify's access point (Shannon-encrypted, Diffie-Hellman handshake). The access point returns reusable credentials. Those credentials get a login5 Bearer token for Spotify's internal services.
2. **Library.** Playlists come from the rootlist service, Liked Songs from the collection service, recently played from the recently-played service, and search results from context-resolve. Names, artists, durations and covers come from batched extended-metadata requests. Lists load on a background thread, so the interface never waits for the network.
3. **Playback.** For each track the player:
   - picks the Ogg Vorbis 160 kbps file,
   - requests its AES key over the access point,
   - resolves a CDN URL,
   - downloads the file on a background thread, decrypting each chunk as it arrives.

   A file that does not fit in memory streams through a 3 MB ring. Seeking jumps inside the buffer, or restarts the download at the right byte with an HTTP range request. The next track is resolved ahead of time.
4. **Decoding.** Each Vorbis frame is handed to the Media Engine through mcidclan's safe-task dispatcher. A small assembly trampoline gives the task its own stack and enables the FPU. The Media Engine decodes the frame, runs the equalizer (five peaking filters) and writes s16 PCM back to shared memory; the main CPU queues it to the audio hardware. A build check fails if any code that runs on the Media Engine uses `syscall` or `$gp`.
5. **Interface.** The XMB-style interface in `ui/` does not depend on the PSP: it draws through a small set of primitives, implemented with sceGu on the PSP and with SDL in the PC preview. Text is rendered from the M PLUS Rounded 1c font with stb_truetype; the fonts are cut down to the characters the app uses at build time.

[docs/IMPLEMENTATION.md](docs/IMPLEMENTATION.md) covers the Media Engine protocol and its cache rules.

## Status

Works on hardware: pairing, the XMB interface, Liked Songs, playlists, search, recently played, covers, Cover colors and themes, full-track playback with Media Engine decoding, seeking, shuffle, repeat, the equalizer, pause, next/previous and volume, the queue and Liked Songs editing. Of the new settings, the blurred cover background, cover shapes, the visualizer, the 12-hour clock, CPU speed and the volume step have been tried on a PSP-3000.

Confirmed on the PSP-1000, PSP-2000, PSP-3000 and PSP Go, thanks to volunteers with hardware I don't have.
The app logs device, firmware and Media Engine image information before it starts the Media Engine.
BL, SD, unknown images, partial inspection failures and unsupported firmware refuse before any Media Engine patching or AVCODEC loading.

### Known issues

- **New settings not tried on hardware yet:** theme wallpapers, the same loudness for every song, ○ as confirm, hiding and reordering categories, pinned playlists, the battery saver and the headphone remote. Reports welcome.
- **New interface on other models:** the new interface has been tested on a PSP-3000 only. It uses a little more memory, which matters most on the 32 MB PSP-1000. Logs from other models are welcome.
- **Liked Songs:** a large Liked Songs list can take a while to load completely when Spotify's servers are slow. It fills in 120 songs at a time, and opening a playlist or searching does not wait for it.
- **"Spotify refused this track for this account":** since October 2026 Spotify refuses the audio key (error `0x0001`) to some accounts, even with Premium, in every third-party player that plays the way this app does (see [librespot #1649](https://github.com/librespot-org/librespot/issues/1649)). It mostly hits newer accounts; older ones keep working. There is no known fix for an affected account. The app waits a little longer after each refusal, since asking again at once makes Spotify refuse more often.
- **Region-restricted tracks:** when Spotify replaces a track with an alternative version, the key is still requested with the original track's ID. Those tracks may fail even on Premium.
- **PSP Go internal storage:** the PSP Go was tested from a Memory Stick Micro. Running from internal storage should work but has not been tested.

### TODO

- **Spotify Connect** (control the PSP from the Spotify apps; **Settings → Playback → Spotify Connect**): experimental. When another device is already playing, the PSP becomes its remote by itself: Now Playing and Queue show that device's song and queue, and songs picked on the PSP play there. SELECT on Now Playing moves the music to another device or to the PSP. Moving or removing songs in another device's queue is not supported yet.
- Add songs to playlists.
- Keep queued songs when you start another list.
- Search for artists, albums and playlists, not only songs.
- Request keys for alternative tracks with the alternative's ID.

### Limitations

- **Library limits:** up to 100 playlists and 500 songs per list; search shows up to 50 songs.
- **Sleep:** the power switch puts the PSP to sleep: the music stops, and on waking the song is back, paused where it was (Wi-Fi reconnects on its own). **Settings → Playback → Sleep when nothing plays** (5 to 30 minutes, off by default) also puts it to sleep after that long with nothing playing and no button pressed. The XMB's own Auto Sleep does not apply: its idle timer is not available to the app.
- **Autoplay:** a song played from Search is followed by similar songs from its Spotify radio, loaded in the background (Queue says so while they load). **Settings → Playback → Autoplay similar songs** turns it off: the search results follow instead.
- **Text:** Latin letters, including Turkish and most European accents, display properly. Other scripts (Cyrillic, Greek, Japanese, …) show `?`.
- **Errors:** a track that fails to play is skipped, and the screen says why (no Premium, not enough memory, no playable file). After three failures in a row playback stops.
- **Long sessions:** sign-in tokens renew in the background every 50 minutes; a 4-hour session has been reported to play through.

The app keeps quiet by default and writes no log. To get one for a bug report, set `debug = on` in `settings.ini` (next to the EBOOT) and start the app again; it then writes `spotify.log` next to the EBOOT. Bug reports with that file attached are very welcome.

## Contributing

Contributions of any size are welcome: bug reports, fixes, features, themes, testing on other models.

There is one rule for pull requests: **write the description yourself.** Using AI tools while coding is fine. But the PR text must be your own words, explaining what you changed and why. You should be able to answer questions about your change. I want to talk to the person behind the code. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Building

The build needs PSPDEV, Python 3.8+ with `fontTools`, CMake and Git. With `PSPDEV` set:

```sh
python3 scripts/build.py
```

The build script:
- fetches the pinned dependencies into `.deps/` (Media Engine custom core and safe task, BearSSL, stb, the fonts and icons),
- cuts the fonts down to the characters the app uses,
- builds the EBOOT,
- runs the static checks in `scripts/verify_artifacts.py`,
- puts the installable layout in `dist/`.

GitHub Actions does the same on every push, using the `pspdev/pspdev` container.

The interface also builds as a PC program with mock data, for working on layout and themes without the PSP: `python scripts/build_preview.py` (Windows with Visual Studio, or Linux with SDL2). See [docs/PREVIEW.md](docs/PREVIEW.md).

## Layout

| Path | Contents |
|---|---|
| `main.c`, `me_loop.c` | Media Engine bring-up, network start, teardown |
| `ui/` | The XMB interface: screens and animation, fonts, themes, Cover colors (platform-independent) |
| `spotify/ui.c`, `render_gu.c` | The interface on the PSP: library loading, covers, settings, sceGu drawing |
| `spotify/session.c` | Sign-in, tokens, access point keepalive, track resolution and prefetch |
| `spotify/player.c`, `me_vorbis.c`, `me_trampoline.S` | Download, decryption, seeking and the Media Engine decode and equalizer |
| `spotify/webapi.c` | clienttoken, login5, OAuth, metadata, storage-resolve, library, search, recently played |
| `spotify/handshake.c`, `login.c`, `shannon.c`, `dh.c`, `audiokey.c` | Access point protocol |
| `spotify/http.c`, `tls.c`, `trust_anchors.h` | HTTP/1.1 client (with keep-alive) and TLS 1.2 (BearSSL) |
| `spotify/connect.c` | Spotify Connect (experimental) |
| `tools/preview/` | The PC preview (SDL2) |
| `themes/` | The bundled themes |
| `certs/`, `scripts/gen_trust_anchors.py` | Bundled root certificates and the generator |

## Security notes

- `spotify.cfg` holds a refresh token and reusable credentials in plain text. Anyone with the Memory Stick can use your account. To revoke access, remove "Spotify for Desktop" under *Account → Apps* on spotify.com.
- Server certificates are verified against the bundled roots. The PSP clock must be roughly correct.

## Credits

- [mcidclan](https://github.com/mcidclan): [psp-media-engine-custom-core](https://github.com/mcidclan/psp-media-engine-custom-core) and [psp-media-engine-safe-task](https://github.com/mcidclan/psp-media-engine-safe-task) (MIT). They make running code on the Media Engine possible.
- [BearSSL](https://www.bearssl.org/) by Thomas Pornin (MIT).
- [stb_vorbis, stb_image and stb_truetype](https://github.com/nothings/stb) by Sean Barrett (public domain / MIT).
- [M PLUS Rounded 1c](https://github.com/coz-m/MPLUS_FONTS) by the M+ Project Authors (SIL Open Font License), the [Lucide](https://lucide.dev) icons (ISC) and the filled [Phosphor](https://phosphoricons.com) icons (MIT).
- [librespot](https://github.com/librespot-org/librespot): the reference for Spotify's protocols.
- [Sonora](https://github.com/sonorahq/sonora): the idea for Cover colors and the context-resolve approach to search (ideas only; no code was taken).
- [SDL2](https://www.libsdl.org/) (zlib license), for the PC preview only.
- The first interface and its layout came from my earlier [PSPotify](https://github.com/Agalar-Development/PSPotify) MP3 player.

Third-party license texts are in [`licenses/`](licenses).

## Disclaimer

This is an unofficial hobby project. It is not affiliated with, endorsed by or supported by Spotify. It talks to Spotify's private services, which can change or block it at any time. It does not save or export audio. Use it at your own risk and in line with Spotify's terms.
