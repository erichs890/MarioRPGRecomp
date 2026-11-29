#!/usr/bin/env python3
"""tools/mxdis.py — lista as instruções de um shader Maxwell (GPU do Switch) despejado pelo runtime.

Uso:
    tools/run.sh 12 WT_RENDERER=gl WT_SHADERDUMP=<pasta>      # o runtime grava <pasta>/bNNNNN_<estágio>.bin
    python tools/mxdis.py <pasta>/b00012_fragment.bin [--all]

Sem --all, mostra só as instruções de textura e as que escrevem os registradores que elas usam como "handle"
(é o que interessa para entender de onde vem a textura). Com --all, mostra tudo.

Formato do arquivo (o mesmo que runtime/mx_translate.c recebe): 0x50 bytes de cabeçalho do programa e depois
palavras de 64 bits. Uma a cada quatro palavras (as de índice múltiplo de 4, contando do início das instruções)
não é instrução: é uma palavra de "scheduling" do hardware. Um estágio de compute não tem cabeçalho.

A tabela de opcodes (máscara, valor, nome) é lida de runtime/mx_ops.h, a mesma que o tradutor usa; este script não
tem tabela própria. Só os campos que nos interessam são decodificados: registrador de destino (bits 0..7), fonte A
(8..15), fonte B (20..27), e para acessos a constant buffer o índice do buffer (34..38) e o deslocamento em
bytes (20..33, em palavras de 4 bytes).

Nada do que este script imprime deve ir para o repositório (é código do jogo): use só para análise.
"""
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load_ops():
    src = open(os.path.join(ROOT, "runtime", "mx_ops.h"), encoding="utf-8", errors="replace").read()
    enum = re.search(r"enum\s*\{(.*?)\}", src, re.S).group(1)
    ids = [t.strip() for t in re.sub(r"/\*.*?\*/", "", enum, flags=re.S).split(",") if t.strip()]
    ids = [t.split("=")[0].strip() for t in ids]
    names_blk = re.search(r"mx_op_name\[\w*\]\s*=\s*\{(.*?)\};", src, re.S).group(1)
    names = re.findall(r'"([^"]*)"', names_blk)
    table = [(int(m, 16), int(v, 16), ids.index(o)) for m, v, o in
             re.findall(r"\{0x([0-9a-f]+)ull,\s*0x([0-9a-f]+)ull,\s*(MXOP_\w+)\}", src)]
    return names, table


def bits(w, lo, n):
    return (w >> lo) & ((1 << n) - 1)


def main():
    path = sys.argv[1]
    show_all = "--all" in sys.argv
    names, table = load_ops()
    d = open(path, "rb").read()
    base = 0 if "compute" in os.path.basename(path) else 0x50
    words = struct.unpack_from(f"<{(len(d) - base) // 8}Q", d, base)
    lines = []
    for k, w in enumerate(words):
        if k % 4 == 0:
            continue
        name = "?"
        for mask, val, op in table:
            if w & mask == val:
                name = names[op]
                break
        rd, ra, rb = bits(w, 0, 8), bits(w, 8, 8), bits(w, 20, 8)
        extra = ""
        if "cbuf" in name or name.endswith("(c)") or name.startswith("LDC"):
            extra = f"  c{bits(w, 34, 5)}[word {bits(w, 20, 14)}]"
        if name.startswith(("TEX", "TXQ", "TLD", "TXD", "TMML")):
            extra = (f"  type={bits(w, 28, 3)} mask={bits(w, 31, 4):x} handle_off={bits(w, 36, 13)}"
                     f" (reg handle em r{rb} nas formas (b))")
        lines.append((k, w, name, rd, ra, rb, extra))
    handle_regs = {rb for _, _, n, _, _, rb, _ in lines if n.endswith("(b)")}
    for k, w, name, rd, ra, rb, extra in lines:
        tex = name.startswith(("TEX", "TXQ", "TLD", "TXD", "TMML"))
        if show_all or tex or rd in handle_regs:
            print(f"{k:5d}  {w:016x}  {name:16s} rd=r{rd:<3d} ra=r{ra:<3d} rb=r{rb:<3d}{extra}")


if __name__ == "__main__":
    main()
