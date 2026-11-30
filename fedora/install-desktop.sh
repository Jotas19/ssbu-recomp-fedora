#!/bin/bash
# Añade "Super Smash Bros. Ultimate (recomp)" al menú de aplicaciones, apuntando a jugar-fedora.sh.
# Uso: fedora/install-desktop.sh [ruta a jugar-fedora.sh]     --remove lo quita.
F="${XDG_DATA_HOME:-$HOME/.local/share}/applications/ssbu-recomp.desktop"
if [ "$1" = "--remove" ]; then rm -f "$F" && echo "quitado: $F"; exit 0; fi
HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
LAUNCH="$(readlink -f "${1:-$HERE/jugar-fedora.sh}")"
[ -x "$LAUNCH" ] || { echo "no encuentro un jugar-fedora.sh ejecutable: $LAUNCH"; exit 1; }
REPO="$(cd "$HERE/.." && pwd)"
mkdir -p "$(dirname "$F")"
cat > "$F" <<DESK
[Desktop Entry]
Type=Application
Name=Super Smash Bros. Ultimate (recomp)
Comment=SSBU-Recomp nativo en Linux (Vulkan)
Exec="$LAUNCH"
Path=$(dirname "$LAUNCH")
Icon=$REPO/media/opensmash_icon_512.png
Terminal=false
Categories=Game;
StartupNotify=true
DESK
command -v update-desktop-database >/dev/null && update-desktop-database "$(dirname "$F")" 2>/dev/null
echo "añadido al menú: $F -> $LAUNCH"
