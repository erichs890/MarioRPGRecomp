"""
Teste do `convert`: relê os ELFs gerados SEM usar o código do conversor
(um leitor de ELF independente, mínimo) e confere contra o NSO original.

Rode com:  python tests/test_convert.py
Precisa do dump e de `python tools/stella.py convert` já executado.
"""

import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import nso  # noqa: E402

DUMP = ROOT / "0100BC0018138000" / "exefs"
ELF = ROOT / "analysis" / "elf"


def read_elf(path: Path):
    b = path.read_bytes()
    assert b[:4] == b"\x7fELF" and b[4] == 2 and b[5] == 1, "não é ELF64 LE"
    (etype, machine, _v, _entry, phoff, shoff, _fl, _eh, phentsize, phnum,
     shentsize, shnum, shstrndx) = struct.unpack_from("<HHIQQQIHHHHHH", b, 16)
    assert machine == 183, "não é AArch64"
    phdrs = [struct.unpack_from("<IIQQQQQQ", b, phoff + i * phentsize) for i in range(phnum)]
    raw = [struct.unpack_from("<IIQQQQIIQQ", b, shoff + i * shentsize) for i in range(shnum)]
    stroff = raw[shstrndx][4]
    secs = {}
    for s in raw:
        name = b[stroff + s[0] : b.index(b"\0", stroff + s[0])].decode()
        secs[name] = dict(type=s[1], addr=s[3], off=s[4], size=s[5], link=s[6], ent=s[9])
    return b, phdrs, secs


def check(name: str) -> None:
    n = nso.load(DUMP / name)
    b, phdrs, secs = read_elf(ELF / f"{name}.elf")

    # 1) Os bytes de cada segmento no ELF são idênticos aos do NSO.
    loads = [p for p in phdrs if p[0] == 1]
    assert len(loads) == 3
    for seg, p in zip(n.segments.values(), loads):
        _t, _f, off, vaddr, _pa, filesz, memsz, align = p
        assert vaddr == seg.mem_offset and filesz == seg.size
        assert off % align == vaddr % align, "offset e vaddr precisam ser congruentes"
        assert b[off : off + filesz] == seg.data, f"{name}:{seg.name} difere"
    # o último PT_LOAD cobre data + bss
    assert loads[2][6] >= n.segments["data"].size + n.bss_size

    # 2) As seções não ultrapassam os segmentos e não têm tamanho absurdo.
    end = loads[2][3] + loads[2][6]
    for sname, s in secs.items():
        if sname and s["addr"]:
            assert s["addr"] + s["size"] <= end, f"seção {sname} fora da imagem"

    # 3) .dynsym/.dynstr legíveis: todo nome é uma string válida dentro da .dynstr.
    ds, st = secs[".dynsym"], secs[".dynstr"]
    names = {}
    for i in range(ds["size"] // 24):
        noff, _info, _o, shndx, value, _sz = struct.unpack_from("<IBBHQQ", b, ds["off"] + 24 * i)
        assert noff < st["size"]
        s = st["off"] + noff
        names[b[s : b.index(b"\0", s)].decode()] = (shndx, value)

    # 4) Toda relocação aponta para dentro da imagem e para um símbolo existente.
    nrel = 0
    for rn in (".rela.dyn", ".rela.plt"):
        if rn in secs:
            r = secs[rn]
            for i in range(r["size"] // 24):
                r_off, r_info, _add = struct.unpack_from("<QQq", b, r["off"] + 24 * i)
                assert r_off < end and (r_info >> 32) < ds["size"] // 24
                nrel += 1

    extra = ""
    if name == "main":
        shndx, value = names["nnMain"]
        assert shndx != 0 and value < n.segments["text"].size, "nnMain deve estar no .text"
        extra = f"  nnMain @ {value:#x}"
    print(f"  OK  {name:8s} {len(names)} símbolos, {nrel} relocações, {len(secs) - 1} seções{extra}")


if __name__ == "__main__":
    for f in ("rtld", "subsdk0", "sdk", "main"):
        check(f)
    print("convert: OK")
