#!/usr/bin/env bash
# tools/run.sh — religa (link) e roda o jogo por N segundos, guardando o log.
# Uso:  tools/run.sh [segundos=30] [VAR=valor ...]
# O ciclo de depuração do boot é: rodar -> ver onde parou -> corrigir -> rodar.
# Log completo em build/run.log; o fim dele é mostrado na tela.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/tools/env.sh"
SECS="${1:-30}"; shift || true
cd "$ROOT"
tools/wtbuild/target/release/wtbuild.exe setup --only link > build/link_run.log 2>&1 \
    || { grep -v "compiler (" build/link_run.log | tail -30; echo "LINK FALHOU"; exit 1; }
mkdir -p build/run && cd build/run
# WT_STRICT=report: lista imports sem handler em vez de parar no primeiro.
env WT_STRICT=report WT_ROMFS="$(cygpath -m "$ROOT/targets/romfs")" "$@" \
    timeout $((SECS + 30)) ../mario-rpg-recomp.exe ../../targets/exefs/main.elf "$SECS" > ../run.log 2>&1
echo "exit=$?" >> ../run.log
