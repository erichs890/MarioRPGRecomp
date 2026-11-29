#!/usr/bin/env python3
"""tools/disasm.py — desmonta um trecho do `main` do jogo com os nomes dos imports nas chamadas.

Uso (depois de `source tools/env.sh`, que põe o llvm-objdump no PATH):
    python tools/disasm.py 0x62ceb0 0x62cf30            # intervalo [início, fim), endereços relativos ao módulo
    python tools/disasm.py --callers nn2os13SuspendThread   # quem chama um import (parte do nome)
    python tools/disasm.py --plt                          # lista stub da PLT -> nome
    python tools/disasm.py --elf subsdk0 0x124070 0x124100  # outro módulo do jogo (sdk, subsdk0); o padrão é main

Por que existe: o llvm-objdump recusa os ELFs gerados a partir do NSO ("invalid section index"), então extraímos o
.text cru e o embrulhamos num objeto novo. E as chamadas a funções do SDK passam por "stubs" da PLT
(`bl 0x153a770`), que sozinhos não dizem nada; aqui cada stub é resolvido para o nome do símbolo importado.

Como um stub da PLT é resolvido (AArch64):
    adrp x16, PAGINA          ; x16 = página da entrada na GOT
    ldr  x17, [x16, #OFF]     ; x17 = endereço da função (preenchido pelo carregador)
    add  x16, x16, #OFF
    br   x17
A entrada PAGINA+OFF da GOT aparece numa relocação R_AARCH64_JUMP_SLOT da tabela DT_JMPREL, que aponta para o
símbolo. Lemos DT_JMPREL / DT_PLTRELSZ / DT_SYMTAB / DT_STRTAB do segmento DYNAMIC.

Nada do que este script imprime deve ir para o repositório (é código do jogo): use só para análise.
"""
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ELF = os.path.join(ROOT, "targets", "exefs", "main.elf")
FILE_OFF = 0x1000  # o wtbuild grava a imagem do módulo a partir do offset 0x1000 do arquivo


def load():
    d = open(ELF, "rb").read()
    phoff, phentsize, phnum = struct.unpack_from("<Q", d, 0x20)[0], *struct.unpack_from("<HH", d, 0x36)
    text_size = dyn_off = None
    for i in range(phnum):
        p = phoff + i * phentsize
        p_type, _flags, off, vaddr, _pa, filesz = struct.unpack_from("<IIQQQQ", d, p)
        if p_type == 1 and vaddr == 0:
            text_size = filesz
        if p_type == 2:
            dyn_off = off
    tags = {}
    o = dyn_off
    while True:
        tag, val = struct.unpack_from("<qQ", d, o)
        o += 16
        if tag == 0:
            break
        tags.setdefault(tag, val)
    return d, text_size, tags


def plt_map(d, text_size, tags):
    """endereço do stub -> nome do import"""
    jmprel, pltrelsz, symtab, strtab = tags[23], tags[2], tags[6], tags[5]
    slot_name = {}
    for i in range(pltrelsz // 24):
        r_off, r_info, _addend = struct.unpack_from("<QQq", d, FILE_OFF + jmprel + i * 24)
        name_off = struct.unpack_from("<I", d, FILE_OFF + symtab + (r_info >> 32) * 24)[0]
        s = FILE_OFF + strtab + name_off
        slot_name[r_off] = d[s:d.index(b"\0", s)].decode()
    out = {}
    # os stubs têm 16 bytes e são alinhados em 16; a seção .plt pode estar em qualquer ponto do .text, então
    # testamos o padrão em cada posição alinhada (o `br x17` na 4ª palavra filtra quase tudo de cara)
    for a in range(0, (text_size & ~15) - 16, 16):
        w0, w1, _w2, w3 = struct.unpack_from("<4I", d, FILE_OFF + a)
        if w3 == 0xD61F0220 and w0 & 0x9F00001F == 0x90000010 and w1 & 0xFFC003FF == 0xF9400211:
            immlo, immhi = (w0 >> 29) & 3, (w0 >> 5) & 0x7FFFF
            imm = (immhi << 2) | immlo
            if imm & (1 << 20):
                imm -= 1 << 21
            slot = (a & ~0xFFF) + (imm << 12) + ((w1 >> 10) & 0xFFF) * 8
            if slot in slot_name:
                out[a] = slot_name[slot]
    return out


def objdump(d, text_size, start, stop):
    tmp = tempfile.mkdtemp(prefix="stella-disasm-")
    raw, obj = os.path.join(tmp, "text.bin"), os.path.join(tmp, "text.o")
    open(raw, "wb").write(d[FILE_OFF:FILE_OFF + text_size])
    subprocess.check_call(["llvm-objcopy", "-I", "binary", "-O", "elf64-littleaarch64",
                           "--rename-section", ".data=.text,code", raw, obj])
    txt = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", f"--start-address={start:#x}",
                          f"--stop-address={stop:#x}", obj], capture_output=True, text=True).stdout
    os.remove(raw)
    os.remove(obj)
    os.rmdir(tmp)
    return [l for l in txt.split("\n") if l[:1] == " " and ":" in l]


def main():
    global ELF
    if "--elf" in sys.argv:                      # --elf <módulo>: sdk, subsdk0... (arquivo targets/exefs/<módulo>.elf)
        k = sys.argv.index("--elf")
        ELF = os.path.join(ROOT, "targets", "exefs", sys.argv[k + 1] + ".elf")
        del sys.argv[k:k + 2]
    d, text_size, tags = load()
    plt = plt_map(d, text_size, tags)
    if sys.argv[1:2] == ["--plt"]:
        for a in sorted(plt):
            print(f"{a:#x} {plt[a]}")
        return
    if sys.argv[1:2] == ["--callers"]:
        want = [a for a, n in plt.items() if sys.argv[2] in n]
        for a in want:
            print(f"# {plt[a]} = stub {a:#x}")
        # procura `bl stub` / `b stub` em todo o .text, direto nos bytes (rápido)
        for pc in range(0, text_size & ~3, 4):
            w = struct.unpack_from("<I", d, FILE_OFF + pc)[0]
            if w & 0x7C000000 == 0x14000000:
                off = w & 0x3FFFFFF
                if off & (1 << 25):
                    off -= 1 << 26
                if pc + off * 4 in want:
                    print(f"{pc:#x}: {'bl' if w >> 31 else 'b'} {plt[pc + off * 4]}")
        return
    start, stop = int(sys.argv[1], 16), int(sys.argv[2], 16)
    for line in objdump(d, text_size, start, stop):
        line = line.split("<_binary")[0].rstrip()
        parts = line.split()
        if len(parts) >= 3 and parts[1] in ("bl", "b") and parts[2].startswith("0x"):
            name = plt.get(int(parts[2], 16))
            if name:
                line += f"   ; {name}"
        print(line)


if __name__ == "__main__":
    main()
