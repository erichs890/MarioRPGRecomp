# STATUS — stella-recomp

_Última atualização: 2026-11-27 (sessão 1)_

## Build travada

| Item            | Valor                                            |
|-----------------|--------------------------------------------------|
| Versão do jogo  | 1.0.1 (via `bundleVersion`, heurística a confirmar) |
| Program ID      | `0100bc0018138000`                               |
| `main` build ID | `97f9664cfb2721546954cdeb3b303a4c`               |
| Unity           | 2021.3.15f1, IL2CPP, metadata v29                |
| NintendoSDK     | 14.3.1                                           |
| Dump em         | `0100BC0018138000/` (ignorado pelo git)          |

## Marcos

| # | Marco                                   | Estado | Data / evidência |
|---|-----------------------------------------|--------|------------------|
| 1 | `verify` aceita a build e `convert` gera os ELFs | ½ — `verify` OK; `convert` pendente | 2026-11-27: `verify: OK — build 1.0.1 / main 97f9664c…`; dump falso → `RECUSADO` |
| 2 | `lift` + `compile` + `link` → executável | — | |
| 3 | Chega em `nnMain` sem crash             | — | |
| 4 | Unity inicializa                        | — | |
| 5 | Primeiro frame via Vulkan               | — | |
| 6 | Logos / título com áudio                | — | |
| 7 | Controle do Mario no mapa               | — | |
| 8 | Batalha completa                        | — | |
| 9 | Salvar e carregar                       | — | |
| 10| Zerar um capítulo                       | — | |

## Fase 0 — Inventário

Feito:
- `tools/nso.py`: parser de NSO + descompressor LZ4 em Python puro; os SHA-256
  dos segmentos dos 4 NSOs batem com o cabeçalho.
- `tools/stella.py inventory|verify`; `config/target.toml` gerado.
- Capítulo 1 escrito.

Achados:
- `exefs`: `main` (SwitchPlayer, ~35 MiB de .text), `sdk` (nnSdk 14.3.1),
  `subsdk0` (`multimedia` = NintendoSDK_movie), `rtld`.
- Strings em `main`: `CRI Atom library`, `nvnBootstrapLoader`, `nnMain`.
- romfs: 1934 arquivos, 6,8 GB; áudio CRI (`.acb/.awb`), vídeos `.usm`.

Pendente na Fase 0:
- `convert` (NSO → ELF em `analysis/`). Plano: escrever o conversor no próprio
  `stella.py` (já temos os segmentos descomprimidos; falta montar ELF com
  PT_LOAD + PT_DYNAMIC a partir do MOD0) e/ou usar nx2elf / GhidraSwitchLoader.

## Ambiente (o que falta instalar)

Disponível: Python 3.15, git, ffmpeg.
**Faltando:** clang ≥ 19 + lld, cargo (Rust), CMake/Ninja, Vulkan SDK + glslang,
SDL3, Ghidra (+ GhidraSwitchLoader), Il2CppDumper/Cpp2IL. REA MCP conectado,
backend ainda não verificado (`rea doctor`).

## Perguntas abertas / hipóteses

- H1: a versão é 1.0.1 (string em `globalgamemanagers`) — confirmar com UnityPy.
- H2: vídeos USM são decodificados pela CRI em software ou pelo `nn::movie` do
  `subsdk0`? Investigar na Fase 2/7.
- Falta um arquivo `LICENSE` com o texto completo da GPL-3.0.

## Próximos 3 passos

1. Implementar `stella.py convert` (NSO → ELF) e validar abrindo no REA.
2. Rodar `rea doctor`, confirmar backend; clonar Witch-Time em `reference/`.
3. Instalar toolchain (LLVM/clang, Rust, Vulkan SDK, SDL3) e Il2CppDumper.
