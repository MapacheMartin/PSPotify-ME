# PSPotify ME · build personal

**Español** · [English](README.md)

> **Este es un build personal**, basado en [PSPotify ME](https://github.com/Luxotick/PSPotify-ME) de Luxotick. Lo uso en un PSP Go con firmware 6.61 y ARK. No es la versión oficial: si algo falla en este build, repórtalo aquí, no en el repo original.

Todo lo que hace la app de base es trabajo de Luxotick y sus colaboradores; este build agrega cambios encima de la versión 0.3.3. El resto de la documentación (controles, ajustes, temas, cómo compilar) está en el [README en inglés](README.md#pspotify-me), ya actualizado con estos cambios.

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

**Wi-Fi** (también en la versión oficial desde la 0.3.3)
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
| `personal/build-48` | Este build (la rama principal de este fork) |
| `personal/build-47`, `personal/build-46` | Builds anteriores |
| `master` | Igual al repo original |
| `pr/network-recovery` | Solo la reconexión del Wi-Fi; ya integrada en el original desde la versión 0.3.3 |

## Aviso

Proyecto no oficial, sin relación con Spotify ni con Sony. Usa los servicios privados de Spotify, que pueden cambiar o bloquearlo en cualquier momento. Requiere Spotify Premium.

