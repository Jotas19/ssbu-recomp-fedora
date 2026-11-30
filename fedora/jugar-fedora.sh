#!/bin/bash
# SSBU-Recomp en Fedora: build Linux nativo de recomp-os/ (upstream OpenSmash-Ultimate + 13.0.2, rama fedora-1302).
# Saves en userdata/ (enlace a ~/.local/share/ssbu-recomp/userdata).
#
# Log de cada partida: ~/.local/state/ssbu-recomp/<fecha-hora>.log (se guardan los 10 últimos)
# y ~/.local/share/ssbu-recomp/last_run.log (lo que usa scripts/linux/collect_logs_linux.sh).
#
# Variables SSBU_* del entorno se pasan al juego (run.py las borra del entorno):
#   SSBU_SKIP_MOVIES=1 ./jugar-fedora.sh    sin vídeos de intro
#   SSBU_HITCH=20 ./jugar-fedora.sh          registra cada frame de más de 20 ms con su causa
#   SSBU_VOLUME=60 ./jugar-fedora.sh
#   SSBU_VK_WATCHDOG=5 ./jugar-fedora.sh     informe de threads tras 5 s sin frame (0 = off)
#   SSBU_VK_DEPTHCOPY=0 ./jugar-fedora.sh    desactiva el arreglo AMD de escenarios oscuros (solo comparar)
#   SSBU_VK_PREP=2 ./jugar-fedora.sh         rehace la preparación de shaders (tras cambio raro de driver)
# Propias del lanzador:
#   SSBU_PREFETCH=0    no precargar en RAM caché de shaders y binarios
#   SSBU_GAMEMODE=0    sin gamemoderun
# Gráficos: recomp-os/build-linux/config/graphics.ini (shader_prepare = first_run, shader_load = start = óptimo).
cd "$(dirname "$(readlink -f "$0")")" || exit 1

BUILD=recomp-os/build-linux
U="${SSBU_USERDATA:-userdata}"

# caché de shaders de Mesa grande: que no expulse los pipelines del juego
export MESA_SHADER_CACHE_MAX_SIZE=${MESA_SHADER_CACHE_MAX_SIZE:-8G}
export MESA_SHADER_CACHE_DIR=${MESA_SHADER_CACHE_DIR:-$HOME/.cache/mesa_shader_cache}
command -v powerprofilesctl >/dev/null && powerprofilesctl set performance 2>/dev/null

# Precarga paralela en page cache (no mueve nada): ~75k archivos pequeños de caché de shaders en NTFS.
# Medido en frío: lectura secuencial 17.8 s, paralela x8 4.4 s. Corre mientras arranca el juego, que luego
# encuentra todo en RAM al cargar shaders ("LOADING SHADERS") y al mapear ssbu_game_eh_o1.so + scripts NRO.
if [ "${SSBU_PREFETCH:-1}" = "1" ]; then
    ( cd "$BUILD" && find cache/vk cache/vk_containers2 work/ssbu_game_eh_o1.so work/ssbu_glslang.so work/nro_bin_eh_o2 \
          -type f -print0 2>/dev/null | nice -n 5 xargs -0 -P8 -n1000 cat >/dev/null 2>&1 ) &
fi

# pasar al juego las variables SSBU_* del entorno
ENVS=()
for v in $(env | sed -n 's/^\(SSBU_[A-Z0-9_]*\)=.*/\1/p'); do
    case "$v" in SSBU_PREFETCH|SSBU_GAMEMODE|SSBU_USERDATA) continue ;; esac
    ENVS+=(--env "$v=${!v}")
done

LOGDIR="$HOME/.local/state/ssbu-recomp"
mkdir -p "$LOGDIR"
LOG="$LOGDIR/$(date +%Y%m%d-%H%M%S).log"
# rotación: conservar los 10 logs más recientes (y sus informes de freeze)
ls -1t "$LOGDIR"/*.log 2>/dev/null | tail -n +10 | while read -r old; do rm -f "$old" "${old%.log}"-*.txt; done

# restos de una partida cerrada a la fuerza: el juego escribe en <carpeta>.work.<pid> y renombra al terminar
find "$U"/ -maxdepth 1 -name "*.work.*" -mmin +60 -exec rm -rf {} + 2>/dev/null

RUN=(recomp-os/deps/venv/bin/python recomp-os/scripts/run.py --linux --userdata "$U" "${ENVS[@]}" "$@")
# gamemode: renice y gobernador performance mientras dura la partida
# (con nice negativo el runtime sí puede subir la prioridad de los hilos del juego)
if [ "${SSBU_GAMEMODE:-1}" = "1" ] && command -v gamemoderun >/dev/null 2>&1; then
    RUN=(gamemoderun "${RUN[@]}")
fi

# el watchdog añade su informe aquí; quitar el de la partida anterior para no copiarlo de nuevo
W="$PWD/$BUILD/work"
rm -f "$W/ssbu_native_freeze.txt" "$W/ssbu_native_freeze_gdb.txt"

echo "log de la partida: $LOG"
"${RUN[@]}" 2>&1 | tee "$LOG"
rc=${PIPESTATUS[0]}

SHARE="${XDG_DATA_HOME:-$HOME/.local/share}/ssbu-recomp"
mkdir -p "$SHARE" && ln -sfn "$LOG" "$SHARE/last_run.log"

for f in ssbu_native_freeze.txt ssbu_native_freeze_gdb.txt; do
    if [ -f "$W/$f" ]; then
        cp "$W/$f" "$LOGDIR/$(basename "$LOG" .log)-$f"
        echo "informe de freeze: $LOGDIR/$(basename "$LOG" .log)-$f"
    fi
done
exit $rc
