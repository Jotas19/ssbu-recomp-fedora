# SSBU-Recomp → Fedora / Linux — Plan de Port Hipotético

> Estado upstream (oct 2026): Windows 10/11 x64 only. Linux / Steam Deck = "not started".
> Este plan describe cómo llevarlo a Fedora 43 Workstation nativo.
> Repo base: `https://github.com/Denkishi/ssbu-recomp` @ `ef71ec6`.
> PC referencia: Ryzen 5 5500, 31.9 GB RAM, RX 9060 XT (amdgpu + radv Vulkan 1.4.341), Btrfs, Wayland, PipeWire, SELinux Enforcing.
> Carpeta del proyecto: `SSBU-Recomp/` (junto a `dump/`, `recomp-os/`, `userdata/`).
> Prohibido Flatpak en este sistema. Todo vía RPM (`dnf5`), RPM Fusion, Copr.

---

## 0. REPLANEO (15 oct 2026) — lo que se hizo de verdad

**Cambio de estrategia vs §4-§5:** en vez de reescribir el runtime con una OSAL nueva (`os_mem.c`, `os_thread.c`, ...),
se usa una **capa de compatibilidad Win32 sobre POSIX** en `recomp/runtime/linux/` que va primera en el include path:
`#include <windows.h>` cae en `linux/windows.h`. El runtime queda casi intacto (cambios puntuales con `#ifdef __linux__`).
Más rápido, menos riesgo, y Windows sigue compilando igual.

| Pieza | Implementación Linux |
|---|---|
| Threads, eventos, CS/SRW/CV, VirtualAlloc fijo, archivos, módulos | `linux/win_compat.c` (pthreads, futex, `mmap MAP_FIXED_NOREPLACE`, `dlopen`) |
| Ventana + teclado + foco | SDL3 (`display.c` hilo ventana, `linux/win_gui.c` tabla VK) — Wayland nativo |
| Vulkan surface | `SDL_Vulkan_CreateSurface` (`nvn_vk.c`); OpenGL vía WGL emulado sobre SDL_GL (backend GL requiere extensiones NVIDIA → en AMD usar Vulkan, que es el default) |
| Audio waveOut | `linux/win_audio.c` sobre SDL3 audio (PipeWire) |
| Vídeo (Media Foundation) | `linux/ff_reader.c` FFmpeg: VP9/H.264→NV12, Vorbis/Opus/AAC→PCM16 |
| Grabación vídeo (MF SinkWriter) | `linux/ff_writer.c` FFmpeg libx264 + AAC → MP4 |
| Fuentes (GDI glyph outlines) | FreeType `FT_LOAD_NO_SCALE` (`nnfontll.c`) |
| Zona horaria (registro Windows) | libc/tzdata (`nntime.c`) |
| Teclado en pantalla (diálogo Win32) | `zenity --entry` (`nnapplet.c`) |
| Sockets Winsock | `linux/winsock2.h` POSIX |
| Unwind diagnóstico (RtlVirtualUnwind) | `backtrace()` DWARF |
| glslang shim DLL | `libssbu_glslang.so` con glslang/SPIRV-Tools del sistema |
| Toolchain | clang 21 + lld del sistema; `setup.py` detecta Linux solo |

**Versión 13.0.2 (dump del usuario) — R9 resuelto sin conseguir 13.0.4:**
- El lifter ya lee el layout del ELF (recomp.py); `setup.py convert` acepta 13.0.2 y 13.0.4.
- El runtime nombraba ~45 direcciones de 13.0.4. `runtime/game_addr.h`: macro `GA()` que las traduce a 13.0.2
  (offsets por tramos: 0 / +0x20 / -0x250 / +0x400 en .text, +0x1000 en .data/.bss). Cada entrada verificada contra
  el código 13.0.2: `python3 recomp/tools/port/ga_check.py build/binaries/game/main.elf build/work/gen_eh_o2` → 45/45.
- `setup.py` pasa `RECOMP_GAME_VERSION` → `-DSSBU_GAME_VERSION=1302`.

### 0.1 Estado (15 oct 2026, fin de sesión)

| Criterio (§7) | Resultado |
|---|---|
| Build Linux (`setup.py` deps→link) | OK, clang 21 + lld, 7.6 GB, ~1.5 h (compile 77 min + nro 12 min) |
| SDK self-test | **0 fallos** |
| Pad self-test | **49/49** |
| Mapa 13.0.2 (`ga_check.py`) | 47/47 |
| Boot → intro (VP9/Vorbis FFmpeg) → título → menús | OK (español, fuentes del firmware 22.5.0) |
| Combate 1v1 vs CPU | OK, 1200 frames de pelea, cierre limpio |
| FPS pelea (60 Hz real) | mediana 16.67 ms, 59-60 fps; bajones mientras la caché de shaders se llena (1ª partida) |
| Vulkan | 0 fallos de llamadas, swapchain SDL3/Wayland |
| Audio | SDL3 → PipeWire |
| Difftest lifter vs Unicorn (`check`) | **32043/32043 idénticos** (clang 21: R1 descartado) |
| Pendiente | soak 26 min, determinismo 2 runs, RPM/Copr (F6), backend GL en AMD (no viable: extensiones NV) |

Secuencia de test para save nuevo: `tests/seq_battle_play_fast_newsave.txt` (la original asume save existente: el popup
"Proezas" / novedades de la actualización esperan A).
Lanzador: `./jugar-fedora.sh` + entrada GNOME `~/.local/share/applications/ssbu-recomp.desktop`.

---

## 1. Objetivo y no-objetivos

### Objetivo

- Compilar y correr `ssbu-recomp` 100% nativo en Fedora 43 x86_64, sin Wine, sin VM Windows.
- `python recomp/scripts/setup.py --dump dump --host linux` construye `ssbu_native` ELF + `ssbu_game.so` + NRO `.so`.
- `python recomp/scripts/run.py --userdata userdata` corre 1v1 vs CPU de inicio a resultados a 59-60 fps en RX 9060 XT.
- Paridad funcional Windows: menús, Smash, Classic, Training, Home-Run, Vault, Mii, opciones. Online sigue offline-stub.
- Empaquetado RPM + Copr, desktop entry GNOME, SELinux limpio (0 AVC).

### No-objetivos

- No incluir juego, keys, firmware, `dump/`, `build/` en git ni en RPM.
- No online / rollback netcode (upstream: planned, not started).
- No resolución interna escalable ni low-end profile (upstream roadmap, fuera de port).
- No matching decomp, no new-fighter-files (in progress upstream, heredar).
- No soportar otra versión que 13.0.4 en este plan.

---

## 2. Inventario de bloqueos Windows (verificado por grep en `runtime/`)

| # | Archivo(s) | Uso Windows | Reemplazo Linux |
|---|-----------|-------------|-----------------|
| W1 | `scripts/setup.py:140-178`, `runtime/build_glslang.bat` | `C:\llvm-9.0.0/bin/clang.exe`, `vswhere.exe`, `vcvars64.bat`, `cl /MD /LD`, link `-luser32`, `ssbu_glslang.dll` | `scripts/setup.py --host linux`, `build_glslang.py`, `clang` sistema + `pkg-config`, `libssbu_glslang.so` |
| W2 | `sdklift_rt.c`, `nnro.c`, `nnsdk2.c`, `nnmisc.c`, `nnlibc2_c5b.inc`, `cxxrt_selftest.h` | `VirtualAlloc(MEM_RESERVE\|MEM_COMMIT, PAGE_READWRITE)` con bases fijas `SDK_BASE`, `NRO_BASE`; `_aligned_malloc` | `os_mem.c`: `mmap(MAP_FIXED\|MAP_ANONYMOUS)` + `posix_memalign`, `PROT_READ\|WRITE`, `mprotect` |
| W3 | `os_threads.c` (+ `display.c`, `nvn_gl.c`, `debug_mode.c`) | `CreateThread`, `CRITICAL_SECTION`, `CONDITION_VARIABLE`, `SRWLOCK`, fibras, `SetThreadPriority`, `THREAD_PRIORITY_*` | `os_thread.c`: pthreads, `pthread_mutex/cond`, `rwlock`, fibras via `boost.context` o `ucontext`, `sched_setscheduler` / nice |
| W4 | `nnunwind.c`, `nncxxrt.c`, `game_shim_eh.c`, `tools/lifter/recomp_eh.py` | SEH Windows x64, `game_eh_bind` vía `GetProcAddress`, `__declspec(thread)` epoch | EH Itanium/ELF: `.eh_frame`, `__gxx_personality_v0`, libunwind; `__thread` / `_Thread_local` |
| W5 | `game_shim.c`, `nro_shim.c`, `gamedll.c`, `nnhid.c:445-449`, `nncxxrt.c:345` | `__declspec(dllexport/dllimport)`, `LoadLibraryA/GetProcAddress`, `HMODULE` | `-fPIC -fvisibility=hidden` + exports marcados, `dlopen/dlsym`, `.so` |
| W6 | `nnaudio.c` | `waveOut` (`mmsystem.h`, `WAVEHDR`), `libopus-0.dll` | `nnaudio_pw.c`: PipeWire nativo + `libopus` sistema |
| W7 | `nnmovie_mf.c`, `nnalbum.c` | `mfapi.h`, `MFCreateMFByteStreamOnStream`, `MFCreateSourceReaderFromByteStream`, COM | `nnmovie_ffmpeg.c`: libavcodec VP9 + libswscale NV12 + libavformat |
| W8 | `nnhid.c` | XInput (`XInputGetState/SetState/Capabilities`, `LoadLibraryA xinput*.dll`), límite 4 pads, sin motion | Solo SDL3 (`nnpad_sdl.c` ya existe): evdev, hot-plug 8 pads, gyro, rumble; `SSBU_PAD_BACKEND=sdl` default |
| W9 | `display.c`, `nvn_gl.c`, `nvn_front.h` | HWND, `window_thread/vsync_thread`, `wglGetProcAddress`, `opengl32.lib`, `wglSwapIntervalEXT`, `NvOptimusEnablement`, `AmdPowerXpressRequestHighPerformance` | SDL3 ventana (Wayland), `VK_KHR_wayland_surface`, `glX/EGL`, `DRI_PRIME`, `powerprofilesctl` |
| W10 | `nvn_vk*.c`, `mx_translate.c`, `vk_glslang_shim.c` | Mayormente portable (Vulkan-Headers + glslang), pero shim es DLL + `windows.h` | Recompilar shim como `.so`, superficies Wayland, cache en `build/cache` (XDG) |
| W11 | `nnfs.c`, `nnfsdir.c`, `nniostream.c`, `loose_files.c`, `loose_host.c` | `CreateFileW`, handles Win32, `\` separadores, case-insensitive asumido | POSIX `open/fopen`, `/` separadores, `XDG_DATA_HOME`, journaling two-phase intacto, sanitizar `windows_names` NTFS |
| W12 | `nnnet.c`, `nnnet_c4a.inc` | `windows.h`, `#pragma comment(lib,"ws2_32.lib")`, `WSAStartup`, `__declspec(thread)` h_errno | POSIX sockets, `getaddrinfo`, `errno`/`h_errno` mapping; stub offline igual |
| W13 | `nnapplet.c` | Diálogo Win32 (edit box, OK/Cancel) en hilo guest | `SDL_TEXTINPUT` / `SDL_ShowTextInput`, fallback `zenity` |
| W14 | `nntime.c`, `nnmisc.c`, `nnaudio.c`, `nnro.c` | `QueryPerformanceCounter/Frequency` (tick 19200000 Hz) | `clock_gettime(CLOCK_MONOTONIC_RAW)`, preservar seed fijo modo determinista |
| W15 | `nnlibc2.c`, `libcxx.c`, `nncxxlib.c`, `clib.c`, `hostrt.c`, `host.c`, `hitch.c`, `boot.c` | `windows.h` transversal, `LONG`, `DWORD`, `WORD`, TLS MSVC | Tipos `<stdint.h>`, `_Thread_local`, `os_*.h` abstracta |

Conteo: `windows.h` en ~40 archivos. `build_glslang.bat` + `vcvars64.bat` + `vswhere` = cadena 100% MSVC.

---

## 3. Requisitos Fedora 43 (solo RPM, nada Flatpak)

```bash
# Toolchain + libs (Fedora + RPM Fusion free para ffmpeg-devel)
sudo dnf5 install -y \
  clang llvm lld make cmake pkg-config git python3 python3-pip \
  SDL3-devel vulkan-headers vulkan-loader-devel glslang-devel \
  spirv-tools-devel opus-devel ffmpeg-devel libunwind-devel \
  boost-context python3-numpy python3-pillow python3-lz4 python3-zstandard \
  python3-unicorn python3-capstone python3-pycryptodome \
  vulkan-tools mesa-vulkan-drivers veleidades
# Nota: nombres exactos pueden variar (dnf5 provides si falla alguno):
#   dnf5 provides '*/glslang_c_interface.h'
#   dnf5 provides '*/libSDL3.so'

# Verificación GPU (RX 9060 XT / radv)
vulkaninfo --summary | head -n 20
ls /dev/dri/
powerprofilesctl get
```

> Aviso `radv is not a conformant Vulkan implementation` = benigno (ya visto con Spotify/CEF). No bloquea.
> Clang sistema = 21.x. Upstream solo probó 8/9. Ver §7-R1.

Estructura de trabajo (ya creada):

```
SSBU-Recomp/
  juego/          symlinks: base.xci, update_*.nsp, DLCs/, prod.keys (no copiar 19 GB)
  recomp/         git clone (solo tools+runtime)
  dump/           exefs/ romfs/ sysdata/  (13.0.4 con update aplicado, vía nxdumptool)
  build/          generado 7 GB (gitignored)
  userdata/       saves (--userdata)
  LEEME.txt
  a-windows.bat   (fallback hasta completar port)
  PORT-FEDORA-PLAN.md  (este archivo)
```

Dump requerido (BUILDING.md):

```
dump/exefs/   main, sdk, rtld, subsdk0, main.npdm (update aplicado)
dump/romfs/   RomFS con update aplicado (data.arc)
dump/sysdata/ opcional: fonts/*.ttf + zoneinfo
```

---

## 4. Diseño: capa OSAL + backends

Nuevo layout (sin romper build Windows; todo tras `#ifdef __linux__` o archivos `*_lin.c`):

```
runtime/
  os_mem.h/.c       reservar/conectar/proteger (mmap) + alineado
  os_thread.h/.c    thread, mutex, cond, rwlock, fiber, prioridad, afinidad
  os_time.h/.c      monotonic ns, tick 19.2 MHz virtual, seed fijo
  os_dynlib.h/.c    dlopen/dlsym/close + errores texto
  os_window.h/.c    ventana SDL3 + superficie Vulkan + vsync + fullscreen
  nnaudio_pw.c      backend PipeWire (reemplaza waveOut)
  nnmovie_ffmpeg.c  backend VP9/NV12/Opus-PCM (reemplaza Media Foundation)
  nnpad_sdl.c       backend único Linux (extender gyro/rumble/evdev)
  display_sdl.c     reemplazo display.c Win32
  nvn_vk_wayland.c  superficie Wayland + present modes
  nvn_gl_egl.c      fallback OpenGL vía EGL (reemplaza wgl*)
```

Reglas:

1. Ningún `nn*.c` incluye `windows.h` en build Linux. Chequeo CI: `grep -r windows.h runtime/ --include='*.c' | grep -v _win` debe dar 0 en target linux.
2. Todo `#ifdef _WIN32` existente se mantiene; código nuevo en archivos `_lin` / `_sdl` / `_pw` / `_ffmpeg`.
3. `Ctx*` (registros guest `x[0..]`) no cambia. Trampolines `game_bind/nro_bind/game_eh_bind` se recompilan SysV.
4. Env vars `SSBU_*` se conservan (`SSBU_RENDERER=vk|gl`, `SSBU_AUDIO_MUTE`, `SSBU_SPEED`, `SSBU_SKIP_MOVIES`, `SSBU_VK_PREP`, `SSBU_DEBUG_END`, `SSBU_FIXED_SEED`, `SSBU_PAD_BACKEND`, `SSBU_STRICT`, `SSBU_TRACE`, `SSBU_SHOW`, `SSBU_SEQ`, `SSBU_XINPUT_SYNTH` solo Windows).
5. Nuevas: `SSBU_AUDIO_BACKEND=pw`, `SSBU_WINDOW=sdl`, `SSBU_VK_WSI=wayland|xlib`, `SSBU_FFMPEG_LOG=1`.

---

## 5. Fases y tareas (DoD por fase)

### F0 — Auditoría y harness (0.5 sem)

- [ ] F0.1 Inventario `windows.h` / `VirtualAlloc` / `CreateThread` / `XInput` / `MF*` / `wgl*` / `ws2_32` (base: §2).
- [ ] F0.2 `python scripts/setup.py --dump dump --status` en Fedora documenta fallo `deps` (LLVM exe). Guardar log `build/logs/f0_deps.log`.
- [ ] F0.3 Harness determinista Windows (si hay acceso) o CI: correr `tests/seq_battle_play_fast.txt` 20s fight, guardar `match.ref.log` + hashes por frame. Sin esto no hay port medible.
- DoD: tabla §2 firmada + log ref guardado en `tests/ref/`.

### F1 — Toolchain Linux en `setup.py` (1 sem)

- [ ] F1.1 Flag `--host linux|windows` (default autodetect `sys.platform`). Rutas `C:\...` solo Windows.
- [ ] F1.2 Detección Linux: `clang --version`, test compile+link ELF (`-o p` sin `-luser32`), `pkg-config sdl3 vulkan glslang opus libavcodec`.
- [ ] F1.3 `deps/` acepta `deps/SDL3`, `deps/Vulkan-Headers`, `deps/glslang`, `deps/suyu` o vars `SDL3_ROOT/VULKAN_HEADERS/GLSLANG_ROOT/SUYU_ROOT` con layout Linux (`include/`, `lib/`).
- [ ] F1.4 `build_glslang.py` reemplaza `.bat`: compila `vk_glslang_shim.c` → `libssbu_glslang.so` con `clang -fPIC -shared`.
- [ ] F1.5 Pasos `deps/stage/convert/modules/tables` en verde en Fedora sin dump 13.0.4 (fallo esperado después en `convert` por versión, no por toolchain).
- DoD: `setup.py --dump dump --only deps|stage` OK en Fedora limpio.

### F2 — OSAL memoria/threads/tiempo/dynlib (1.5 sem, en paralelo F3)

- [ ] F2.1 `os_mem`: `reserve(base,len)` con `MAP_FIXED_NOREPLACE` si disponible, fallback `MAP_FIXED` + chequeo; `commit`, `protect(RW/RX/NOACCESS)`, `aligned_alloc`. Test reserva `SDK_BASE`, `NRO_BASE` sin colisión ASLR (`/proc/self/maps`).
- [ ] F2.2 `os_thread`: buffer `Obj` de `os_threads.c` migrado a `pthread_mutex/cond/rwlock`, `pthread_create` stack 8 MB, `pthread_setname_np`, afinidad `pthread_setaffinity_np`, prioridad `SCHED_FIFO` opcional con fallback nice. Fibras: portar a `boost::context` (`libboost_context`) o `swapcontext` + stack `mmap`.
- [ ] F2.3 `os_time`: `CLOCK_MONOTONIC_RAW` → ns; emular `QueryPerformanceCounter` (tick 19.2 MHz) para no tocar callers; modo `SSBU_FIXED_SEED` congela reloj virtual.
- [ ] F2.4 `os_dynlib`: wrapper `dlopen(RTLD_NOW|RTLD_LOCAL)`, `dlsym`, mensajes `dlerror`. Migrar `nnhid.c:445`, `nncxxrt.c:345`.
- [ ] F2.5 SELinux: `sestatus`, `audit2allow` si `mmap RWX` denegado. Preferir `W^X`: páginas lifted `RX` tras `compile`, datos `RW` sin `X`. Documentar boolean si hace falta, 0 AVC objetivo.
- DoD: tests `os_mem_test`, `os_thread_test` (stress 64 hilos), `os_time_test` (deriva <1ms/s) en verde.

### F3 — Excepciones ELF + modelo `.so` (2 sem, ruta crítica)

- [ ] F3.1 Auditar `tools/lifter/recomp_eh.py` + `game_shim_eh.c` + `nnunwind.c`: tablas SEH generadas, `nro_catch_call`, `NroResume`.
- [ ] F3.2 Emitir `.eh_frame` + `personality __gxx_personality_v0` + `LSDA` en código lifted ELF. Reutilizar `libunwind` sistema.
- [ ] F3.3 `game_bind/nro_bind/game_eh_bind` como símbolos default-visibility en `.so`; test `cxxrt_selftest` (ya existe `cxxrt_selftest.h`) en Linux.
- [ ] F3.4 Flags: `-fPIC -fno-omit-frame-pointer -fasynchronous-unwind-tables -fno-strict-aliasing`.
- [ ] F3.5 Hook table mods: spec `.so` (`__attribute__((visibility("default")))`), ejemplo `mods/` recompilado como `.so`, test sustitución sin rebuild game.
- DoD: `SSBU_SDK_SELFTEST` 0 fallos + `difftest` 32 043/32 043 idéntico en build Linux.

### F4 — Backends Fedora: audio / vídeo / input / ventana (1.5 sem)

- [ ] F4.1 Audio PipeWire (`nnaudio_pw.c`): stream 48 kHz estéreo (6ch opcional `SSBU_AUDIO_CHANNELS=6`), quantum 512 frames, `SSBU_AUDIO_MUTE=1` clock-driven, `SSBU_WAV` dump 30s, tono `SSBU_AUDIO_TONE`. Mix-down 6ch→st igual que waveOut.
- [ ] F4.2 Vídeo ffmpeg (`nnmovie_ffmpeg.c`): `mp4/mkv/webm` VP9 → NV12, Opus → PCM vía `libopus`, hilos misma prioridad que MF, `SSBU_SKIP_MOVIES=1` respetado.
- [ ] F4.3 Input SDL3 único: `controllers.ini`, remap, hot-plug, 8 jugadores, rumble, gyro (evdev `hidraw`). `--pad-test`, `--pad-map`. Cerrar gap upstream "not yet confirmed with physical pads": probar 2 pads físicos distintos + teclado.
- [ ] F4.4 Ventana SDL3 + Vulkan Wayland: `display_sdl.c`, fullscreen/borderless, tamaño, `SSBU_SHOW`, GPU pick (`DRI_PRIME`), vsync modes, `aniso`, frame-time line. Fallback EGL (`nvn_gl_egl.c`).
- [ ] F4.5 `nnapplet.c`: `SDL_TEXTINPUT`, `nnnet.c`: sockets POSIX, `nnfs.c`: POSIX + XDG.
- DoD: `SSBU_PAD_SELFTEST` 49/49, movie sample decodifica, audio sin xruns (`pw-top`), ventana Wayland redimensiona sin freeze.

### F5 — Compilación completa + validación determinista (1.5 sem)

- [ ] F5.1 `setup.py --dump dump --host linux --jobs $(nproc)` end-to-end. Esperado en Ryzen 5500: 90-120 min, `build/` ~7 GB (C 3.8 GB, objetos 1.6 GB, libs 1.2 GB).
- [ ] F5.2 `check`: SDK selftest + pad selftest + difftest.
- [ ] F5.3 Match scripteado `tests/seq_battle_play.txt` 242 s: 12 613 frames, 0 fallos Vulkan, shutdown limpio. Comparar `match.log` vs `match.ref.log` frame a frame (`--seed 1`, `--exe ssbu_match`).
- [ ] F5.4 Fast run `tests/seq_battle_play_fast.txt` con `SSBU_SPEED=0 SSBU_SKIP_MOVIES=1 SSBU_AUDIO_MUTE=1 SSBU_VK_PREP=0 SSBU_DEBUG_END=20s`.
- [ ] F5.5 Perf: fight 59-60 fps sin preparación pendiente; barrera loading 0.2-0.3 s segunda run; watchdog 5 s sin report (`*_freeze.txt` ausente); `RADV` 0 holds en fight frames (medir `SSBU_TRACE`).
- [ ] F5.6 Btrfs: `sudo btrfs filesystem usage /`, `compression`, primera run genera `build/cache` ~2.5 GB shaders + 0.9 GB pipeline cache. Documentar limpieza `build/cache`.
- DoD: los 5 runs repiten hashes; 26-27 min soak sin freeze (criterio README).

### F6 — Integración Fedora + packaging (0.5-1 sem)

- [ ] F6.1 Spec RPM `ssbu-recomp.spec`: `BuildRequires` §3, `%build` = `setup.py`, `%install` solo runtime+tools (juego NUNCA en RPM), `%files` bin + `.so` + ini + docs.
- [ ] F6.2 Copr `pc/ssbu-recomp`, build x86_64 F43. Test `sudo dnf5 copr enable pc/ssbu-recomp && sudo dnf5 install ssbu-recomp`.
- [ ] F6.3 SELinux: `restorecon`, sin AVC; si denegaciones, módulo `.te` mínimo documentado.
- [ ] F6.4 Desktop: `ssbu-recomp.desktop`, icono, `MimeType`, `powerprofilesctl performance` + `gnome-gaming-mode on` recomendado (ventiladores 100% PWM, `amdgpu` high). Modo silencio incompatible con 60 fps estables (documentar).
- [ ] F6.5 Docs: `README-FEDORA.md` (instalación, dump 13.0.4, controles, troubleshooting), `man ssbu-recomp` mínimo.
- DoD: instalación Copr en VM Fedora limpia + run fast 20 s OK.

---

## 6. Riesgos y mitigaciones

| ID | Riesgo | Impacto | Mitigación |
|----|--------|---------|------------|
| R1 | Clang 21 vs 9: optimizador rompe lifted exacto / determinismo | Alto | Pinear flags FP, revalidar 32k difftest + 2010 frames/logs idénticos por fighter; si falla, `LLVM 9` en `deps/llvm` o toolchain pinned en Copr |
| R2 | SEH→DWARF mal: crashes en `catch` guest | Alto | F3 primero con `cxxrt_selftest`; fuzz `recomp_eh.py` vs Unicorn |
| R3 | `MAP_FIXED` colisiona con ASLR/libs | Medio | `MAP_FIXED_NOREPLACE` + reserva temprana en `boot.c`, `cat /proc/self/maps` en log, `personality(ADDR_NO_RANDOMIZE)` solo test |
| R4 | SELinux deniega `execmem` / `mmap WX` | Medio | Diseño W^X, páginas RX tras compilar; policy mínima + `sealert`; test Enforcing desde F2 |
| R5 | radv no conformant / pipeline holds | Medio | Medir holds, barrera loading, cache disco; fallback OpenGL EGL; comparar pixel vk vs gl |
| R6 | PipeWire xruns BT/USB (autosuspend Realtek ya visto) | Medio | Quantum 4096-16384, rate 48000, `power/control=on` udev ya documentado; test HDMI + BT SBC-XQ |
| R7 | Wayland vs X11 (SDL3, superficies) | Medio | `SSBU_VK_WSI=wayland|xlib`, test GNOME Wayland + XWayland; `SDL_VIDEODRIVER` override documentado |
| R8 | `data.arc` cambiado / mods rompen shaders | Bajo | Invalidar `build/cache` por hash `data.arc`, test `SSBU_VK_PREP=0/1` |
| R9 | 13.0.2 vs 13.0.4 (tu caso actual) | Bloqueo hoy | `convert` rechaza; conseguir dump 13.0.4 propio vía nxdumptool antes de F5 |
| R10 | Tiempo build 90-120 min en 6c/12t, 7 GB disco | Bajo | `--jobs`, ccache, Btrfs compresión, `balance/scrub` post-build |

---

## 7. Criterios de aceptación finales

1. `setup.py --host linux` verde + `check` (SDK 0 fallos, pad 49/49, difftest 32 043/32 043).
2. Boot → opening → title → menús OK en Wayland.
3. Smash 1v1 vs CPU completo hasta resultados, 59-60 fps, 0 holds fight, 0 `*_freeze.txt`.
4. Determinismo: 2 runs `--seed 1` hashes idénticos.
5. Audio PipeWire sin cortes 10 min, movies VP9 con sonido, pads SDL3 + teclado.
6. Saves journalled OK tras kill -9 (two-phase commit).
7. Mod ejemplo rebuild 1 s + hook sin rebuild game.
8. RPM Copr instala en Fedora limpia, 0 AVC, desktop entry, desinstalación limpia (`dnf5 history undo`).
9. Docs: `README-FEDORA.md` + troubleshooting + `LEEME.txt` actualizado.
10. Legal: repo sin juego/keys/firmware; `dump/` y `build/` nunca salen del PC.

---

## 8. Comandos de referencia (Fedora)

```bash
# Estado
python3 recomp/scripts/setup.py --dump dump --status
python3 recomp/scripts/setup.py --steps

# Build Linux (tras F1-F4)
python3 recomp/scripts/setup.py --dump dump --host linux --jobs $(nproc)

# Run normal
python3 recomp/scripts/run.py --userdata userdata

# Match verificación (242 s)
python3 recomp/scripts/run.py --userdata userdata_copy --seq tests/seq_battle_play.txt --seconds 240 --seed 1 --exe ssbu_match --log match.log

# Fast 20 s fight
python3 recomp/scripts/run.py --userdata userdata_copy --seq tests/seq_battle_play_fast.txt --seconds 240 --exe ssbu_fast --log fast.log --env SSBU_SPEED=0 --env SSBU_SKIP_MOVIES=1 --env SSBU_AUDIO_MUTE=1 --env SSBU_VK_PREP=0 --env SSBU_DEBUG_END=20s

# Renderer / ventana / audio
python3 recomp/scripts/run.py --userdata userdata --env SSBU_RENDERER=vk --env SSBU_VK_WSI=wayland --env SSBU_AUDIO_BACKEND=pw
ssbu_native --pad-test
ssbu_native --pad-map 0

# Perf / salud (tu stack)
powerprofilesctl set performance
gnome-gaming-mode on
vulkaninfo --summary | head
pw-top
journalctl -p 3 -xb
sudo btrfs filesystem usage /
getenforce; sealert -a /var/log/audit/audit.log
```

---

## 9. Estimación hipotética

| Fase | Duración | Notas |
|------|----------|-------|
| F0 auditoría | 2-3 días | Ya parcial en §2 |
| F1 toolchain | 1 sem | Python puro, bajo riesgo |
| F2 OSAL | 1.5 sem | pthreads/mmap, SELinux |
| F3 EH + `.so` | 2 sem | Ruta crítica, especialista EH |
| F4 backends | 1.5 sem | PipeWire/ffmpeg/SDL3 |
| F5 validación | 1.5 sem | Soaks 26-27 min ×3 |
| F6 RPM/Copr | 0.5-1 sem | Spec + docs |
| **Total** | **8-10 sem (1 dev + IA)** | 3-6 sem si EH sale a la primera |

Coste máquina: ~7 GB `build/` + ~3.4 GB `build/cache`, ~2 h build en tu Ryzen 5500.

---

## 10. Legal

Proyecto no afiliado a Nintendo / Bandai Namco / Sora. Marcas de sus dueños, solo para decir con qué funciona.
Repo sin juego, assets, keys, firmware. Todo derivado se genera en tu PC desde tu dump y no sale de él.
Necesitas copia propia 13.0.4 + `prod.keys` propias. No compartir `dump/`, `build/`, `userdata/`.

---

## 11. Siguiente paso concreto en tu PC hoy

1. Sin 13.0.4 no hay F5. Conseguir update 13.0.4 propio → `dump/` según §3.
2. Mientras: implementar F0+F1 (auditoría + `setup.py --host linux` hasta `stage`) — no necesita dump válido.
3. Cuando F1 verde: F2 OSAL con tests unitarios, sin juego.
4. Reserva Windows (`a-windows.bat`) como fallback hasta F5 verde en Fedora.
