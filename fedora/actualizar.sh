#!/bin/bash
# Actualiza SSBU-Recomp desde GitHub (Jotas19/ssbu-recomp-fedora, rama fedora-1302) y recompila SOLO lo que cambió.
# Clon git: fetch + fast-forward (nunca pisa tus cambios sin commit). Copia de ZIP: baja el ZIP y reemplaza solo lo distinto.
# build-linux/, deps/, config y saves no se tocan. Uso: fedora/actualizar.sh   (o el acceso "SSBU-Recomp: actualizar")
HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
if   [ -f "$HERE/../scripts/update.py" ];        then REPO="$(cd "$HERE/.." && pwd)"
elif [ -f "$HERE/recomp-os/scripts/update.py" ]; then REPO="$HERE/recomp-os"
else echo "no encuentro el repositorio (scripts/update.py)"; exit 1; fi
cd "$REPO" || exit 1
PY=deps/venv/bin/python
[ -x "$PY" ] || PY=python3

fin() { [ "${SSBU_PAUSE:-0}" = "1" ] && read -r -p "Enter para cerrar"; exit "$1"; }

echo "=== Actualizando SSBU-Recomp desde GitHub ==="
OUT="$("$PY" scripts/update.py 2>&1)"; rc=$?
echo "$OUT"
[ $rc -eq 0 ] || { echo; echo "La actualización no se hizo (ver arriba). Tu versión actual sigue intacta."; fin 1; }
grep -q -E "^Updated " <<<"$OUT" || { echo; echo "Ya estás en la última versión."; fin 0; }

STEP="$(grep -o -E -- '--from [a-z]+' <<<"$OUT" | head -1 | cut -d' ' -f2)"
if [ -n "$STEP" ]; then
    DUMP="$("$PY" -c 'import json,os,sys; d=json.load(open("build-linux/state.json")).get("dump") or {}; print(os.path.dirname(d.get("exefs","")))' 2>/dev/null)"
    if [ ! -d "$DUMP/exefs" ]; then
        echo "No encuentro tu dump en build-linux/state.json. Recompila a mano:"
        echo "  $PY scripts/setup.py --target linux --dump <tu dump> --from $STEP"
        fin 1
    fi
    echo; echo "=== Recompilando desde el paso '$STEP' (solo lo que cambió) ==="
    "$PY" scripts/setup.py --target linux --dump "$DUMP" --from "$STEP" || { echo; echo "La recompilación falló: el log está en build-linux/logs/. Ejecuta esto otra vez para seguir donde quedó."; fin 1; }
fi
# el lanzador copiado junto a recomp-os/ (instalación tipo SSBU-Recomp/jugar-fedora.sh): traer la versión nueva
OUTER="$(cd "$REPO/.." && pwd)/jugar-fedora.sh"
if [ -f "$OUTER" ] && ! cmp -s "$OUTER" "$REPO/fedora/jugar-fedora.sh"; then cp "$REPO/fedora/jugar-fedora.sh" "$OUTER" && echo "lanzador actualizado: $OUTER"; fi
echo; echo "Listo: SSBU-Recomp está actualizado."
fin 0
