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

# Bibliotecas de desenvolvimento do runtime (SDL3, FFmpeg, Vulkan-Headers, glslang),
# baixadas/compiladas em ~/.stella-deps (caminho SEM espaços, de propósito).
# No Windows o clang separa CPATH/LIBRARY_PATH com ';'.
_D="C:/Users/$(basename "$USERPROFILE")/.stella-deps"
if [ -d "$_D" ]; then
    _SDL="$(ls -d "$_D"/sdl3-x/SDL3-*/x86_64-w64-mingw32 2>/dev/null | head -1)"
    _FF="$(ls -d "$_D"/ffmpeg-x/ffmpeg-* 2>/dev/null | head -1)"
    export CPATH="$_SDL/include;$_FF/include;$_D/vulkan-headers/include;$_D/glslang/include"
    export LIBRARY_PATH="$_SDL/lib;$_FF/lib;$_D/glslang/lib"
    export WTBUILD_GLSLANG_LIBS="$(echo "$_D"/glslang/lib/*.a) -static -lc++"
    PATH="$(cygpath -u "$_SDL/bin"):$(cygpath -u "$_FF/bin"):$PATH"
fi
unset _D _SDL _FF
