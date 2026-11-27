"""
nso.py — leitura do formato NSO (Nintendo Shared Object) do Switch.

Este módulo é código PRÓPRIO do projeto (não deriva do dump). Ele só sabe
*interpretar* um arquivo NSO que o usuário já tem em disco.

Um NSO é o "executável" do Switch. Ele NÃO é criptografado: os segmentos são
apenas comprimidos com LZ4 (formato "block", sem cabeçalho de frame).

Layout do cabeçalho (0x100 bytes), segundo switchbrew.org/wiki/NSO:

    0x00  u32  magic "NSO0"
    0x04  u32  versão
    0x0C  u32  flags  (bit0..2 = text/ro/data comprimidos, bit3..5 = checar hash)
    0x10  SegmentHeader text  (file_offset, mem_offset, size)   — 3 x u32
    0x1C  u32  module_name_offset
    0x20  SegmentHeader ro
    0x2C  u32  module_name_size
    0x30  SegmentHeader data
    0x3C  u32  bss_size
    0x40  u8[0x20] module_id   ("build ID" — identifica univocamente a build)
    0x60  u32  text_file_size  (tamanho comprimido)
    0x64  u32  ro_file_size
    0x68  u32  data_file_size
    0x88  u32,u32  api_info  (offset/size relativo ao segmento ro)
    0x90  u32,u32  dynstr
    0x98  u32,u32  dynsym
    0xA0  u8[0x20] x3  SHA-256 dos segmentos DEScomprimidos (text, ro, data)
"""

from __future__ import annotations

import hashlib
import struct
from dataclasses import dataclass, field
from pathlib import Path


def lz4_block_decompress(src: bytes, out_size: int) -> bytes:
    """Descompressor LZ4 'block' em Python puro.

    O formato é uma sequência de "sequências": cada uma tem
      - um token (4 bits = qtd. de literais, 4 bits = tamanho do match - 4)
      - os literais (bytes copiados como estão)
      - um offset de 2 bytes para trás no que já foi escrito
      - e o match (cópia de bytes anteriores, pode se sobrepor).
    É lento comparado a C, mas é claro e não precisa de dependências.
    """
    dst = bytearray()
    i = 0
    n = len(src)
    while i < n:
        token = src[i]
        i += 1
        # --- literais ---
        lit_len = token >> 4
        if lit_len == 15:
            while True:
                b = src[i]
                i += 1
                lit_len += b
                if b != 255:
                    break
        dst += src[i : i + lit_len]
        i += lit_len
        if i >= n:  # a última sequência só tem literais
            break
        # --- match ---
        offset = src[i] | (src[i + 1] << 8)
        i += 2
        match_len = token & 0xF
        if match_len == 15:
            while True:
                b = src[i]
                i += 1
                match_len += b
                if b != 255:
                    break
        match_len += 4
        start = len(dst) - offset
        if offset >= match_len:
            dst += dst[start : start + match_len]
        else:  # cópia sobreposta: precisa ser byte a byte
            for k in range(match_len):
                dst.append(dst[start + k])
    if len(dst) != out_size:
        raise ValueError(f"LZ4: esperava {out_size} bytes, obtive {len(dst)}")
    return bytes(dst)


@dataclass
class Segment:
    name: str
    file_offset: int
    mem_offset: int
    size: int          # tamanho descomprimido (na memória)
    file_size: int     # tamanho no arquivo (comprimido ou não)
    compressed: bool
    check_hash: bool
    sha256: bytes      # hash esperado do segmento descomprimido
    data: bytes = field(default=b"", repr=False)


@dataclass
class Nso:
    path: Path
    version: int
    flags: int
    module_id: bytes
    bss_size: int
    segments: dict[str, Segment]
    module_name: str = ""

    @property
    def build_id(self) -> str:
        # O campo tem 0x20 bytes, mas o GNU build-id gravado pelo linker costuma
        # ter 16 ou 20; o resto é preenchido com zeros. Mostramos sem os zeros
        # finais, como fazem Atmosphère/Ryujinx nos nomes de patches (.ips).
        return self.module_id.rstrip(b"\0").hex()


def load(path: str | Path, decompress: bool = True) -> Nso:
    path = Path(path)
    raw = path.read_bytes()
    if raw[:4] != b"NSO0":
        raise ValueError(f"{path}: não é um NSO (magic={raw[:4]!r})")

    version, _res, flags = struct.unpack_from("<III", raw, 0x04)
    names = ("text", "ro", "data")
    seg_hdr_offs = (0x10, 0x20, 0x30)
    file_sizes = struct.unpack_from("<III", raw, 0x60)
    segments: dict[str, Segment] = {}
    for idx, (name, off) in enumerate(zip(names, seg_hdr_offs)):
        f_off, m_off, size = struct.unpack_from("<III", raw, off)
        seg = Segment(
            name=name,
            file_offset=f_off,
            mem_offset=m_off,
            size=size,
            file_size=file_sizes[idx],
            compressed=bool(flags & (1 << idx)),
            check_hash=bool(flags & (1 << (idx + 3))),
            sha256=raw[0xA0 + 0x20 * idx : 0xC0 + 0x20 * idx],
        )
        if decompress:
            blob = raw[f_off : f_off + seg.file_size]
            seg.data = lz4_block_decompress(blob, size) if seg.compressed else blob[:size]
        segments[name] = seg

    nso = Nso(
        path=path,
        version=version,
        flags=flags,
        module_id=raw[0x40:0x60],
        bss_size=struct.unpack_from("<I", raw, 0x3C)[0],
        segments=segments,
    )

    # O nome do módulo (caminho do .nss no PC do desenvolvedor) fica no início
    # do segmento ro: um u32 zero, um u32 com o tamanho e a string.
    if decompress:
        ro = segments["ro"].data
        zero, ln = struct.unpack_from("<II", ro, 0)
        if zero == 0 and 0 < ln < 0x200:
            nso.module_name = ro[8 : 8 + ln].split(b"\0")[0].decode("utf-8", "replace")
    return nso


def verify_segment_hashes(nso: Nso) -> dict[str, bool]:
    """Confere o SHA-256 de cada segmento descomprimido contra o cabeçalho.

    Isso prova que a descompressão está correta e que o arquivo está íntegro.
    """
    return {n: hashlib.sha256(s.data).digest() == s.sha256 for n, s in nso.segments.items()}
