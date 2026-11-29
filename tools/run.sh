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
# WT_SHOW=0: janela OCULTA nos testes. Com a janela visível e em foco o jogo lê o teclado de verdade, e uma tecla
# apertada por acaso muda o resultado do teste (aconteceu: o título "avançava sozinho"). Para ver a janela, passe
# WT_SHOW=1; para apertar botões num teste, use WT_PRESS=Z,10,4 (A a cada 4 s a partir do segundo 10). Para jogar: jogar.bat.
env WT_SHOW=0 WT_STRICT=report WT_ROMFS="$(cygpath -m "$ROOT/targets/romfs")" "$@" \
    timeout $((SECS + 30)) ../mario-rpg-recomp.exe ../../targets/exefs/main.elf "$SECS" > ../run.log 2>&1
echo "exit=$?" >> ../run.log
