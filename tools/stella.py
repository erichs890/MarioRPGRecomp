#!/usr/bin/env python3
"""
stella.py — ferramenta de linha de comando do pipeline stella-recomp.

Por enquanto implementa as duas primeiras etapas do pipeline
(inspirado no `wtbuild` do Witch-Time: deps → verify → convert → ...):

    python tools/stella.py inventory   # lê o dump e GERA config/target.toml
    python tools/stella.py verify      # confere o dump contra config/target.toml

`inventory` só deve ser rodado UMA vez, para travar a build escolhida.
Depois disso, `verify` recusa qualquer dump cujos hashes não batam — assim
todo o resto do pipeline (endereços, patches, tabelas) vale para exatamente
uma versão do jogo.

Nada que este script gera a partir do dump vai para o git: o target.toml
contém só hashes e metadados (números), não conteúdo do jogo.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import tomllib
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import nso  # noqa: E402

CONFIG = ROOT / "config" / "target.toml"
DEFAULT_DUMP = ROOT / "0100BC0018138000"
EXEFS_FILES = ["main", "sdk", "subsdk0", "rtld", "main.npdm"]
NSO_FILES = ["main", "sdk", "subsdk0", "rtld"]
# Arquivos do romfs que fixam a versão do código C#/IL2CPP e do player Unity.
ROMFS_KEY_FILES = [
    "Data/Managed/Metadata/global-metadata.dat",
    "Data/globalgamemanagers",
    "Data/ScriptingAssemblies.json",
    "Data/boot.config",
]


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_cstr(blob: bytes, prefix: bytes) -> str:
    """Devolve a primeira string C que começa com `prefix` (ou "")."""
    i = blob.find(prefix)
    if i < 0:
        return ""
    return blob[i : blob.find(b"\0", i)].decode("utf-8", "replace")


def read_npdm(p: Path) -> dict:
    d = p.read_bytes()
    if d[:4] != b"META":
        raise ValueError("main.npdm sem magic META")
    aci_off = struct.unpack_from("<I", d, 0x70)[0]
    return {
        "name": d[0x20:0x30].split(b"\0")[0].decode(),
        "program_id": f"{struct.unpack_from('<Q', d, aci_off + 0x10)[0]:016x}",
        "is_64bit": bool(d[0x0C] & 1),
        "main_thread_priority": d[0x0E],
        "main_thread_core": d[0x0F],
        "main_thread_stack_size": f"{struct.unpack_from('<I', d, 0x1C)[0]:#x}",
    }


def unity_bundle_version(ggm: Path) -> str:
    """PlayerSettings.bundleVersion fica serializado no globalgamemanagers.

    Procuramos uma string "X.Y.Z" prefixada pelo tamanho (u32), que é como a
    Unity serializa strings. Isto é uma HEURÍSTICA: confirme com UnityPy/AssetStudio.
    """
    import re

    blob = ggm.read_bytes()[:0x100000]
    for m in re.finditer(rb"(\d+\.\d+\.\d+)\0", blob):
        s = m.group(1)
        start = m.start(1)
        if start >= 4 and struct.unpack_from("<I", blob, start - 4)[0] == len(s) and not s.startswith(b"20"):
            return s.decode()
    return ""


def cmd_inventory(args) -> int:
    dump = Path(args.dump).resolve()
    exefs, romfs = dump / "exefs", dump / "romfs"
    for f in EXEFS_FILES:
        if not (exefs / f).is_file():
            print(f"ERRO: falta {exefs / f}")
            return 1
    if CONFIG.exists() and not args.force:
        print(f"{CONFIG} já existe. A build já está travada; use `verify`."
              " (Use --force só se quiser trocar de versão de propósito.)")
        return 1

    lines = [
        "# config/target.toml — GERADO por `tools/stella.py inventory`.",
        "# Trava UMA build do jogo. `verify` recusa qualquer outra.",
        "# Contém só hashes e metadados; nenhum conteúdo do jogo.",
        "",
        "[target]",
        'codename = "Stella"',
        'title = "Super Mario RPG (Nintendo Switch, 2023)"',
        f'locked_on = "{date.today().isoformat()}"',
        f'dump_dir = "{dump.relative_to(ROOT).as_posix() if dump.is_relative_to(ROOT) else dump.as_posix()}"',
    ]

    npdm = read_npdm(exefs / "main.npdm")
    ggm = romfs / "Data/globalgamemanagers"
    meta = (romfs / ROMFS_KEY_FILES[0]).read_bytes()[:8]
    meta_magic, meta_ver = struct.unpack("<II", meta)
    main = nso.load(exefs / "main")
    sdk = nso.load(exefs / "sdk")

    lines += [
        f'program_id = "{npdm["program_id"]}"',
        f'game_version = "{unity_bundle_version(ggm)}"  # PlayerSettings.bundleVersion (heurística)',
        f'unity_version = "{ggm.read_bytes()[0x30:0x40].split(bytes(1))[0].decode()}"',
        f'nintendo_sdk = "{find_cstr(sdk.segments["ro"].data, b"NintendoSdk_nnSdk-")}"',
        f"il2cpp_metadata_version = {meta_ver}  # magic {meta_magic:#x}",
        "",
        "[npdm]",
    ]
    for k, v in npdm.items():
        lines.append(f"{k} = {json.dumps(v)}")

    for name in NSO_FILES:
        n = main if name == "main" else sdk if name == "sdk" else nso.load(exefs / name)
        ok = nso.verify_segment_hashes(n)
        if not all(ok.values()):
            print(f"ERRO: hash de segmento inválido em {name}: {ok}")
            return 1
        lines += ["", f"[exefs.{name}]",
                  f'sha256 = "{sha256_file(exefs / name)}"',
                  f'build_id = "{n.build_id}"',
                  # module_name (caminho do .nss) NÃO é gravado: é texto copiado
                  # do binário, e o repositório só guarda hashes e números.
                  f"bss_size = {n.bss_size:#x}"]
        for s in n.segments.values():
            lines.append(f"{s.name} = {{ mem_offset = {s.mem_offset:#x}, size = {s.size:#x} }}")

    lines += ["", "[exefs.\"main.npdm\"]", f'sha256 = "{sha256_file(exefs / "main.npdm")}"', "", "[romfs]"]
    for rel in ROMFS_KEY_FILES:
        lines.append(f'"{rel}" = "{sha256_file(romfs / rel)}"')
    files = [p for p in romfs.rglob("*") if p.is_file()]
    lines += [f"file_count = {len(files)}", f"total_bytes = {sum(p.stat().st_size for p in files)}", ""]

    CONFIG.parent.mkdir(exist_ok=True)
    CONFIG.write_text("\n".join(lines), encoding="utf-8")
    print(CONFIG.read_text(encoding="utf-8"))
    return 0


def cmd_verify(args) -> int:
    if not CONFIG.exists():
        print("ERRO: config/target.toml não existe. Rode `inventory` primeiro.")
        return 1
    cfg = tomllib.loads(CONFIG.read_text(encoding="utf-8"))
    dump = (ROOT / cfg["target"]["dump_dir"]) if not args.dump else Path(args.dump)
    exefs, romfs = dump / "exefs", dump / "romfs"
    bad = 0
    for name, entry in cfg["exefs"].items():
        p = exefs / name
        got = sha256_file(p) if p.is_file() else "(ausente)"
        ok = got == entry["sha256"]
        bad += not ok
        print(f"  {'OK ' if ok else 'ERR'} exefs/{name}")
    for rel, want in cfg["romfs"].items():
        if rel in ("file_count", "total_bytes"):
            continue
        p = romfs / rel
        ok = p.is_file() and sha256_file(p) == want
        bad += not ok
        print(f"  {'OK ' if ok else 'ERR'} romfs/{rel}")
    if bad:
        print(f"\nverify: RECUSADO — {bad} arquivo(s) não batem com a build travada "
              f"({cfg['target']['game_version']}, main {cfg['exefs']['main']['build_id']}).")
        return 1
    print(f"\nverify: OK — build {cfg['target']['game_version']} / main {cfg['exefs']['main']['build_id']}")
    return 0


def cmd_convert(args) -> int:
    """NSO → ELF. Saída em analysis/elf/ (ignorada pelo git: é derivada do dump)."""
    import nso2elf

    if cmd_verify(argparse.Namespace(dump=None)) != 0:
        return 1  # nunca converte uma build que não seja a travada
    cfg = tomllib.loads(CONFIG.read_text(encoding="utf-8"))
    exefs = ROOT / cfg["target"]["dump_dir"] / "exefs"
    out_dir = ROOT / "analysis" / "elf"
    out_dir.mkdir(parents=True, exist_ok=True)
    print()
    for name in NSO_FILES:
        n = nso.load(exefs / name)
        elf, info, syms = nso2elf.convert(n)
        (out_dir / f"{name}.elf").write_bytes(elf)
        # shndx == 0 (SHN_UNDEF) => símbolo IMPORTADO de outro módulo.
        imports = [s for s in syms if s["shndx"] == 0 and s["name"]]
        exports = [s for s in syms if s["shndx"] != 0 and s["name"]]
        (out_dir / f"{name}.symbols.json").write_text(
            json.dumps({"imports": [s["name"] for s in imports],
                        "exports": {s["name"]: s["value"] for s in exports}}, indent=1),
            encoding="utf-8")
        print(f"  {name:8s} -> analysis/elf/{name}.elf  ({len(elf) / 2**20:6.1f} MiB)  "
              f"dynsym={info.nsyms}  imports={len(imports)}  exports={len(exports)}  "
              f"rela={info.tags.get('RELASZ', 0) // 24}  plt={info.tags.get('PLTRELSZ', 0) // 24}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("inventory", help="gera config/target.toml a partir do dump")
    p.add_argument("--dump", default=str(DEFAULT_DUMP))
    p.add_argument("--force", action="store_true")
    p.set_defaults(func=cmd_inventory)
    p = sub.add_parser("verify", help="confere o dump contra config/target.toml")
    p.add_argument("--dump", default=None)
    p.set_defaults(func=cmd_verify)
    p = sub.add_parser("convert", help="converte os NSOs em ELF (analysis/elf/)")
    p.set_defaults(func=cmd_convert)
    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
