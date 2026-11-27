"""
nso2elf.py — converte um NSO (já descomprimido por nso.py) num ELF64 AArch64.

Por que converter? Ferramentas de análise (Ghidra, Rizin, objdump, o REA, o
lifter) entendem ELF; NSO é um formato próprio. A conversão NÃO muda o código:
só reempacota os mesmos bytes com os cabeçalhos que o mundo ELF espera.

O que um NSO tem e onde isso vai parar no ELF:

    NSO                               ELF
    ---------------------------       -----------------------------------
    segmento text (r-x)        --->   PT_LOAD R+X   + seção .text
    segmento ro   (r--)        --->   PT_LOAD R     + seção .rodata
    segmento data (rw-) + bss  --->   PT_LOAD R+W   + seções .data/.bss
    cabeçalho MOD0             --->   localiza .dynamic, .bss, .eh_frame_hdr
    .dynamic (dentro de data)  --->   PT_DYNAMIC    + seções .dynsym, .dynstr,
                                                       .rela.dyn, .rela.plt ...

O MOD0
------
Os primeiros 8 bytes do .text de todo módulo Switch são:
    +0: instrução (normalmente um branch)
    +4: u32 = offset do cabeçalho MOD0 a partir do início do módulo
O MOD0 contém offsets (relativos ao próprio MOD0) para:
    dynamic, bss_start, bss_end, eh_frame_hdr_start, eh_frame_hdr_end,
    module_object.
É assim que o rtld do Switch encontra a tabela .dynamic, e é assim que nós
encontramos também.

Endereços: usamos o endereço *relativo ao módulo* (text começa em 0), igual ao
NSO. Ghidra/REA podem rebasear depois (o Switch costuma carregar o main em
0x7100000000 — veja docs).
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field

import nso as nso_mod

# --- constantes ELF (só as que usamos) ------------------------------------
ET_DYN = 3
EM_AARCH64 = 183
PT_LOAD, PT_DYNAMIC, PT_GNU_EH_FRAME = 1, 2, 0x6474E550
PF_X, PF_W, PF_R = 1, 2, 4
SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA = 1, 2, 3, 4
SHT_HASH, SHT_DYNAMIC, SHT_NOBITS, SHT_DYNSYM = 5, 6, 8, 11
SHT_INIT_ARRAY, SHT_FINI_ARRAY, SHT_GNU_HASH = 14, 15, 0x6FFFFFF6
SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR = 1, 2, 4

DT = {  # d_tag -> nome (subconjunto)
    1: "NEEDED", 2: "PLTRELSZ", 3: "PLTGOT", 4: "HASH", 5: "STRTAB",
    6: "SYMTAB", 7: "RELA", 8: "RELASZ", 9: "RELAENT", 10: "STRSZ",
    11: "SYMENT", 12: "INIT", 13: "FINI", 14: "SONAME", 20: "PLTREL",
    23: "JMPREL", 25: "INIT_ARRAY", 26: "FINI_ARRAY", 27: "INIT_ARRAYSZ",
    28: "FINI_ARRAYSZ", 0x6FFFFEF5: "GNU_HASH", 0x6FFFFFF9: "RELACOUNT",
}

FILE_BASE = 0x10000  # offset no arquivo onde começa o endereço virtual 0
PAGE = 0x1000


@dataclass
class DynInfo:
    tags: dict[str, int] = field(default_factory=dict)
    needed: list[int] = field(default_factory=list)
    dyn_off: int = 0
    dyn_size: int = 0
    bss_start: int = 0
    bss_end: int = 0
    eh_hdr: tuple[int, int] = (0, 0)
    nsyms: int = 0


def flat_image(n: nso_mod.Nso) -> bytearray:
    """Monta a imagem do módulo como ela fica na memória (sem o .bss)."""
    d = n.segments["data"]
    img = bytearray(d.mem_offset + d.size)
    for s in n.segments.values():
        img[s.mem_offset : s.mem_offset + s.size] = s.data
    return img


def parse_mod0(img: bytes) -> DynInfo:
    mod0 = struct.unpack_from("<I", img, 4)[0]
    if img[mod0 : mod0 + 4] != b"MOD0":
        raise ValueError(f"MOD0 não encontrado em {mod0:#x}")
    dyn, bss_s, bss_e, eh_s, eh_e, _modobj = struct.unpack_from("<6i", img, mod0 + 4)
    info = DynInfo(dyn_off=mod0 + dyn, bss_start=mod0 + bss_s, bss_end=mod0 + bss_e,
                   eh_hdr=(mod0 + eh_s, mod0 + eh_e))

    # Percorre a tabela .dynamic: pares (d_tag, d_val) de 64 bits até DT_NULL.
    off = info.dyn_off
    while True:
        tag, val = struct.unpack_from("<qQ", img, off)
        off += 16
        if tag == 0:
            break
        if tag == 1:
            info.needed.append(val)
        elif tag in DT:
            info.tags[DT[tag]] = val
    info.dyn_size = off - info.dyn_off

    # Quantos símbolos tem a .dynsym? O ELF não guarda isso diretamente.
    t = info.tags
    if "HASH" in t:  # DT_HASH: [nbucket, nchain, ...]; nchain == nº de símbolos
        info.nsyms = struct.unpack_from("<I", img, t["HASH"] + 4)[0]
    elif "GNU_HASH" in t:
        info.nsyms = _gnu_hash_nsyms(img, t["GNU_HASH"])
    else:  # fallback: .dynsym costuma vir logo antes da .dynstr
        info.nsyms = (t["STRTAB"] - t["SYMTAB"]) // 24
    return info


def _gnu_hash_nsyms(img: bytes, off: int) -> int:
    """No GNU hash o nº de símbolos é: maior índice de bucket, seguido na
    cadeia até achar o valor com bit 0 ligado (fim da cadeia)."""
    nbuckets, symoffset, bloom_size, _shift = struct.unpack_from("<4I", img, off)
    buckets_off = off + 16 + bloom_size * 8
    buckets = struct.unpack_from(f"<{nbuckets}I", img, buckets_off)
    last = max(buckets)
    if last < symoffset:
        return symoffset
    chain_off = buckets_off + nbuckets * 4
    while not (struct.unpack_from("<I", img, chain_off + (last - symoffset) * 4)[0] & 1):
        last += 1
    return last + 1


def read_symbols(img: bytes, info: DynInfo) -> list[dict]:
    """Lê a .dynsym (Elf64_Sym = 24 bytes) e resolve os nomes na .dynstr."""
    t = info.tags
    syms = []
    for i in range(info.nsyms):
        name_off, st_info, _other, shndx, value, size = struct.unpack_from(
            "<IBBHQQ", img, t["SYMTAB"] + 24 * i)
        s = t["STRTAB"] + name_off
        name = img[s : img.index(b"\0", s)].decode("utf-8", "replace")
        syms.append({"index": i, "name": name, "value": value, "size": size,
                     "bind": st_info >> 4, "type": st_info & 0xF, "shndx": shndx})
    return syms


def convert(n: nso_mod.Nso) -> tuple[bytes, DynInfo, list[dict]]:
    img = flat_image(n)
    info = parse_mod0(img)
    syms = read_symbols(img, info)
    text, ro, data = (n.segments[k] for k in ("text", "ro", "data"))
    bss_end = max(info.bss_end, data.mem_offset + data.size + n.bss_size)

    # ---------------- seções ----------------
    # Cada entrada: (nome, tipo, flags, addr, size, link, info, align, entsize)
    # sh_link usa NOMES aqui e é resolvido para índices depois.
    t = info.tags
    secs: list[tuple] = [("", 0, 0, 0, 0, None, 0, 0, 0)]  # seção 0 é sempre nula

    def add(name, typ, flags, addr, size, link=None, inf=0, align=8, ent=0):
        if size:
            secs.append((name, typ, flags, addr, size, link, inf, align, ent))

    add(".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, text.mem_offset, text.size, align=0x10)
    add(".rodata", SHT_PROGBITS, SHF_ALLOC, ro.mem_offset, ro.size, align=0x10)
    add(".dynsym", SHT_DYNSYM, SHF_ALLOC, t["SYMTAB"], info.nsyms * 24, ".dynstr", 1, 8, 24)
    add(".dynstr", SHT_STRTAB, SHF_ALLOC, t["STRTAB"], t.get("STRSZ", 0), align=1)
    if "HASH" in t:
        add(".hash", SHT_HASH, SHF_ALLOC, t["HASH"], (2 + 2 * info.nsyms) * 4, ".dynsym", 0, 4, 4)
    if "GNU_HASH" in t:
        add(".gnu.hash", SHT_GNU_HASH, SHF_ALLOC, t["GNU_HASH"], 16, ".dynsym")  # tamanho mínimo
    if "RELA" in t:
        add(".rela.dyn", SHT_RELA, SHF_ALLOC, t["RELA"], t.get("RELASZ", 0), ".dynsym", 0, 8, 24)
    if "JMPREL" in t:
        add(".rela.plt", SHT_RELA, SHF_ALLOC, t["JMPREL"], t.get("PLTRELSZ", 0), ".dynsym", 0, 8, 24)
    if info.eh_hdr[1] > info.eh_hdr[0]:
        add(".eh_frame_hdr", SHT_PROGBITS, SHF_ALLOC, info.eh_hdr[0],
            info.eh_hdr[1] - info.eh_hdr[0], align=4)
    add(".data", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, data.mem_offset, data.size, align=0x10)
    add(".dynamic", SHT_DYNAMIC, SHF_ALLOC | SHF_WRITE, info.dyn_off, info.dyn_size, ".dynstr", 0, 8, 16)
    if "INIT_ARRAY" in t:
        add(".init_array", SHT_INIT_ARRAY, SHF_ALLOC | SHF_WRITE, t["INIT_ARRAY"], t.get("INIT_ARRAYSZ", 0), ent=8)
    if "FINI_ARRAY" in t:
        add(".fini_array", SHT_FINI_ARRAY, SHF_ALLOC | SHF_WRITE, t["FINI_ARRAY"], t.get("FINI_ARRAYSZ", 0), ent=8)
    bss_start = data.mem_offset + data.size
    add(".bss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE, bss_start, bss_end - bss_start, align=0x10)

    shstrtab = bytearray(b"\0")
    name_off = {}
    for s in secs[1:] + [(".shstrtab",)]:
        name_off[s[0]] = len(shstrtab)
        shstrtab += s[0].encode() + b"\0"

    # ---------------- layout do arquivo ----------------
    # [ELF header][program headers] ... FILE_BASE: imagem (vaddr 0..) ... [.shstrtab][section headers]
    phdrs = [
        (PT_LOAD, PF_R | PF_X, text.mem_offset, text.size, text.size),
        (PT_LOAD, PF_R, ro.mem_offset, ro.size, ro.size),
        (PT_LOAD, PF_R | PF_W, data.mem_offset, data.size, bss_end - data.mem_offset),
        (PT_DYNAMIC, PF_R | PF_W, info.dyn_off, info.dyn_size, info.dyn_size),
    ]
    if info.eh_hdr[1] > info.eh_hdr[0]:
        sz = info.eh_hdr[1] - info.eh_hdr[0]
        phdrs.append((PT_GNU_EH_FRAME, PF_R, info.eh_hdr[0], sz, sz))

    image_end = FILE_BASE + len(img)
    shstr_off = image_end
    shdr_off = (shstr_off + len(shstrtab) + 7) & ~7
    shstrndx = len(secs)

    out = bytearray(shdr_off + 64 * (len(secs) + 1))
    # ELF header (Elf64_Ehdr)
    out[0:16] = b"\x7fELF" + bytes([2, 1, 1, 0]) + bytes(8)  # 64-bit, little-endian, SysV
    struct.pack_into("<HHIQQQIHHHHHH", out, 16,
                     ET_DYN, EM_AARCH64, 1,
                     0,                  # e_entry: o módulo começa no início do .text
                     64,                 # e_phoff
                     shdr_off,           # e_shoff
                     0, 64, 56, len(phdrs), 64, len(secs) + 1, shstrndx)
    for i, (typ, flags, vaddr, filesz, memsz) in enumerate(phdrs):
        align = PAGE if typ == PT_LOAD else 8
        struct.pack_into("<IIQQQQQQ", out, 64 + 56 * i,
                         typ, flags, FILE_BASE + vaddr, vaddr, vaddr, filesz, memsz, align)

    out[FILE_BASE:image_end] = img
    out[shstr_off : shstr_off + len(shstrtab)] = shstrtab

    index_of = {s[0]: i for i, s in enumerate(secs)}
    for i, (name, typ, flags, addr, size, link, inf, align, ent) in enumerate(secs):
        if i == 0:
            continue
        off = FILE_BASE + addr if typ != SHT_NOBITS else FILE_BASE + min(addr, len(img))
        struct.pack_into("<IIQQQQIIQQ", out, shdr_off + 64 * i,
                         name_off[name], typ, flags, addr, off, size,
                         index_of.get(link, 0), inf, align, ent)
    struct.pack_into("<IIQQQQIIQQ", out, shdr_off + 64 * shstrndx,
                     name_off[".shstrtab"], SHT_STRTAB, 0, 0, shstr_off, len(shstrtab), 0, 0, 1, 0)
    return bytes(out), info, syms
