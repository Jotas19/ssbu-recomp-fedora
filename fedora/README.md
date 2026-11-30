# SSBU-Recomp en Fedora / Linux — guía rápida

Este repositorio es un fork de [OpenSmash-Ultimate/ssbu-recomp](https://github.com/OpenSmash-Ultimate/ssbu-recomp)
(el proyecto sigue en [OpenSmash-Ultimate](https://github.com/OpenSmash-Ultimate/OpenSmash-Ultimate)). Super Smash Bros.
Ultimate se recompila a un programa nativo de PC: no es un emulador. Este fork añade:

- **Soporte del dump 13.0.2**, además de las versiones 13.0.4 y 13.0.5 de upstream (`scripts/setup.py`, `runtime/hostrt.c`,
  `tools/port/verify_13_0_2.py`).
- **Un arreglo de compilación en Fedora 43 / clang 21**: más pila para clang en los archivos gigantes (`tools/lifter/build_opt.py`).
- **Un lanzador `jugar-fedora.sh`**. Precarga en paralelo la caché de shaders, así que la pantalla "LOADING SHADERS" dura
  menos (en frío: unos 18 s de lectura bajan a unos 4 s). También usa gamemode, guarda logs con rotación y deja informes
  de freeze.
- **Un acceso en el menú del escritorio** (`install-desktop.sh`).
- **Investigación de co-op online en Classic** (`plan/COOP_CLASSIC_ONLINE.md`). Es experimental y no cambia nada si no se activa.

> [!IMPORTANT]
> **Aquí NO está el juego.** Este repositorio solo contiene herramientas y código: ni código, ni gráficos, ni sonido, ni
> claves de Nintendo. **Cada persona debe aportar SU PROPIA copia legal de Super Smash Bros. Ultimate**, volcada de una
> consola y un cartucho o compra digital que sean suyos, junto con las claves (`prod.keys`) de **su** consola. Todo
> lo que se genera (build, caché, saves) sale de tu copia, se queda en tu PC y **no se debe compartir**. No pidas ni
> compartas ROMs, keys ni builds en los issues.

## 1. Qué necesitas

| | |
|---|---|
| Sistema | Fedora 43 (probado). Otras distros: `scripts/linux/install_deps.sh` soporta apt y pacman |
| CPU / RAM | x86-64 con 8 hilos o más recomendado; **16 GB de RAM** o más para compilar |
| GPU | Vulkan 1.3 con `VK_EXT_graphics_pipeline_library` (AMD con Mesa RADV, NVIDIA o Intel recientes) |
| Disco | ~20 GB para el dump + ~12 GB para el build + ~4 GB de caché de shaders |
| Tu juego | Juego base (`.xci` o `.nsp`) + **update 13.0.2, 13.0.4 o 13.0.5** (`.nsp`), volcados de tu consola |
| Tus claves | `prod.keys` de tu consola, en `~/.switch/prod.keys` |
| Opcional | Volcado del firmware de tu consola, para usar las fuentes oficiales (sin él se usan fuentes libres) |

Para volcar tu cartucho o tu juego digital, el update, las claves y el firmware de tu propia Switch se usan herramientas
de homebrew como nxdumptool y Lockpick_RCM. No se explican aquí: busca sus guías oficiales.

## 2. Descargar y preparar dependencias

```bash
git clone https://github.com/Jotas19/ssbu-recomp-fedora.git SSBU-Recomp/recomp-os
cd SSBU-Recomp/recomp-os
scripts/linux/install_deps.sh        # paquetes del sistema (dnf, pide sudo) + deps/venv, Vulkan-Headers
sudo dnf install gamemode            # opcional: el lanzador lo usa si está
```

## 3. Crear la carpeta del dump (desde TUS archivos)

```bash
mkdir -p ~/.switch && cp /ruta/a/tu/prod.keys ~/.switch/prod.keys
deps/venv/bin/python tools/extract/dump_folder.py \
    "/ruta/a/tu/Super Smash Bros. Ultimate.xci" \
    "/ruta/a/tu/update v13.0.2.nsp" \
    ../dump  [--firmware /ruta/a/tu/firmware]
```

Esto crea `../dump/exefs/` y `../dump/romfs/` (el `data.arc` con el update aplicado, unos 17 GB).

## 4. Compilar (una vez, ~1.5 h, se puede reanudar)

```bash
deps/venv/bin/python scripts/setup.py --target linux --dump ../dump
```

Si el escritorio se congela o algo muere por falta de memoria, vuelve a lanzarlo con menos trabajos (`--jobs 6`): lo ya
compilado se conserva. `--status` muestra el progreso. Si solo tocaste el runtime, `--from link` tarda segundos.

## 5. Jugar

```bash
fedora/jugar-fedora.sh               # o cópialo junto a recomp-os/ y ejecútalo desde ahí
fedora/install-desktop.sh            # opcional: acceso "Super Smash Bros. Ultimate (recomp)" en el menú
```

- **La primera vez** el juego prepara todos los shaders para tu GPU detrás de una pantalla de progreso. Tarda varios
  minutos y solo pasa una vez; también se repite tras actualizar el driver. Después, cada arranque los carga en unos segundos
  y las peleas van sin tirones.
- Saves: `~/.local/share/ssbu-recomp/userdata`, o `./userdata` junto al lanzador si existe.
- Ajustes: **F1** dentro del juego, o `build-linux/config/graphics.ini` y `controllers.ini`. F11 = pantalla completa.
- Mandos: cualquiera que reconozca SDL3 (Xbox, DualSense, Pro Controller, 8BitDo, GameCube...). El teclado es un jugador más.
- Variables útiles: `SSBU_SKIP_MOVIES=1` (sin intro), `SSBU_VOLUME=60`, `SSBU_HITCH=20` (registra los tirones),
  `SSBU_VK_PREP=2` (rehace la preparación de shaders). Las demás están en la cabecera de `jugar-fedora.sh`.

## Actualizar (sin volver a descargar nada)

- **Windows:** doble clic en **`Update SSBU.bat`**, o en el acceso **"SSBU native - Update"** (escritorio / Inicio).
  Además, `Play SSBU.bat` avisa al arrancar cuando hay versión nueva y pregunta si actualizar (S/N; sin respuesta en
  20 s, juega sin actualizar).
- **Linux:** `fedora/actualizar.sh`, o **"SSBU-Recomp: actualizar"** en el menú (`install-desktop.sh` lo crea).
  `jugar-fedora.sh` avisa con una notificación cuando hay versión nueva.

Se descarga solo lo que cambió y se recompila solo lo necesario: segundos si cambió el lanzador, unos minutos si cambió
el runtime. Saves, configuración, dump y caché de shaders no se tocan. Para saltar el aviso: `SSBU_NO_UPDATE_CHECK=1`.

## 6. Problemas

- Logs: `~/.local/state/ssbu-recomp/` (las 10 últimas partidas) y `~/.local/share/ssbu-recomp/last_run.log`.
- Para reportar un problema, `scripts/linux/collect_logs_linux.sh` crea un zip **sin** archivos del juego.
- El juego se cierra al momento con código 7: faltan fuentes (ver "Fonts" en `BUILDING_LINUX.md`).
- Ventana negra: busca líneas `nvn_vk:` en el log; `vulkaninfo --summary` tiene que mostrar tu GPU.

## Online

Es el modo **Local Wireless** del juego, jugado por internet (ver `docs/ONLINE.md`). Viene **activado**: al arrancar, el
juego entra al lobby público del proyecto. Entre Linux y Windows se puede jugar sin problema.

1. Todos con **la misma versión** del juego (por ejemplo, 13.0.2 con este fork) y los mismos mods. Las salas de otra
   versión se ven en la lista, pero no se puede entrar.
2. Para jugar solo entre amigos, poned todos el mismo código de lobby: F1 → Experimental, o `online_code = <código>`
   en `graphics.ini`.
3. El anfitrión: Local Wireless → Crear sala. Los demás: Local Wireless → Lista de salas → entrar. El anfitrión acepta.

En Linux (este fork):
- Se conecta al lobby, la red virtual funciona y aparecen las salas: está probado.
- Falta probar una partida completa entre dos PCs.
- No hay UPnP: para usar el modo "Host a room" sin lobby hay que abrir el puerto UDP a mano. El lobby, que es lo
  recomendado, no necesita abrir puertos.
- El rollback netcode (experimental en upstream) solo está en Windows; en Linux se juega con el netcode del propio juego.

Para desactivar el online: F1 → Experimental → Online play: OFF.

## Windows

El mismo código compila en Windows con el instalador de un clic de upstream:

1. En GitHub: **Code > Download ZIP** de **este** repositorio, y descomprímelo en una carpeta con unos 40 GB libres.
2. Doble clic en **`Install SSBU.bat`**. Te pide tu juego (base + update) y tus `prod.keys`, y crea el dump por sí mismo.
3. El instalador descarga el **runtime precompilado de este fork** (Releases de este repositorio, SHA-256 comprobado), así
   que **no hacen falta las Build Tools de Microsoft**. En tu PC solo se genera el código del juego desde tu propio
   dump, con LLVM 9, que se descarga solo; la primera vez tarda entre 45 min y 1.5 h según la CPU. El instalador
   reconoce el update 13.0.2 (v1835008) y se actualiza desde este fork.
   El runtime lo compila GitHub Actions (`.github/workflows/windows-runtime.yml`) con cada cambio de código. Solo
   contiene código del proyecto: el juego compilado nunca se publica, porque es de Nintendo.
4. Para jugar: `Play SSBU.bat`, o el acceso directo que crea el instalador.

- **Si tu dump es 13.0.4 o 13.0.5** y no necesitas el co-op, el
  [repositorio original](https://github.com/OpenSmash-Ultimate/OpenSmash-Ultimate) también sirve (con su propio
  runtime precompilado).
- **Si tu dump es 13.0.2**, necesitas este fork.
- Estado: el build de 13.0.2 está probado en Linux (Fedora 43). En Windows usa el mismo código, pero **todavía no se ha probado**.
  Si falla, `build\logs\` tiene el detalle.

## Licencia y aviso legal

El código es GPLv3 (ver `LICENSE`), igual que upstream. Proyecto de fans sin relación con Nintendo ni con Bandai Namco.
Super Smash Bros. es una marca de Nintendo. Este repositorio no distribuye ningún archivo del juego ni de la consola.
