# tools/env.sh — põe o toolchain no PATH de um shell bash (Git Bash / MSYS2).
# Uso:  source tools/env.sh
# O winget já grava esses caminhos no PATH do usuário; este script só serve para
# shells abertos ANTES da instalação (ou para scripts que querem ser explícitos).
_P="$LOCALAPPDATA/Microsoft/WinGet/Packages"
for d in \
    "$(ls -d "$_P"/MartinStorsjo.LLVM-MinGW.UCRT*/llvm-mingw-*/bin 2>/dev/null | head -1)" \
    "$(ls -d "$_P"/Kitware.CMake*/cmake-*/bin 2>/dev/null | head -1)" \
    "$(ls -d "$_P"/Ninja-build.Ninja* 2>/dev/null | head -1)" \
    "$USERPROFILE/.cargo/bin"; do
    [ -d "$d" ] && PATH="$(cygpath -u "$d"):$PATH"
done
export PATH
unset _P d
