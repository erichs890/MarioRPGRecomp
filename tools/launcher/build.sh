#!/usr/bin/env bash
# tools/launcher/build.sh — compila o launcher para a raiz do projeto (mario-rpg-launcher.exe).
# Estático: continua funcionando depois que o compilador for desinstalado.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
source "$HERE/../env.sh"
cd "$HERE"
x86_64-w64-mingw32-windres launcher.rc -O coff -o launcher.res
clang -O2 -Wall -municode -mwindows -static launcher.c launcher.res -o ../../mario-rpg-launcher.exe -lgdiplus -lole32 -luuid -luxtheme -ldwmapi -lshell32
rm -f launcher.res
echo "ok: mario-rpg-launcher.exe"
