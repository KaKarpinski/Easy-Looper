#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/build/EasyLooper_artefacts/Release"
DST="$HOME/Library/Audio/Plug-Ins"
installed=0

install_bundle() { # źródło, folder docelowy
  [[ -d "$1" ]] || return 0
  mkdir -p "$2"
  rm -rf "$2/$(basename "$1")"
  cp -R "$1" "$2/"
  echo "Zainstalowano: $2/$(basename "$1")"
  installed=1
}

install_bundle "$SRC/VST3/Easy Looper.vst3" "$DST/VST3"
install_bundle "$SRC/AU/Easy Looper.component" "$DST/Components"

if [[ $installed -eq 0 ]]; then
  echo "Brak zbudowanego pluginu. Najpierw:"
  echo "  cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --target EasyLooper_VST3 -j 6"
  exit 1
fi

echo "Teraz w FL Studio: Options → Manage plugins → Find installed plugins"
