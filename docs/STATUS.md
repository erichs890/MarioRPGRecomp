# STATUS — stella-recomp

_Última atualização: 2026-11-28 (sessão 1, fim)_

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
| 1 | `verify` aceita a build e `convert` gera os ELFs | ✅ | 2026-11-27: `verify: OK — build 1.0.1 / main 97f9664c…`; dump falso → `RECUSADO`; `tests/test_convert.py` → `convert: OK` (4 ELFs, `nnMain @ 0x62df30`) |
| 2 | `lift` + `compile` + `link` → executável | ✅ | 2026-11-28: `link: ok` — `build/game.dll` 202 MB (752 objetos), `build/witch-time-game.exe` 7,4 MB, `build/wt_glslang.dll` |
| 3 | Chega em `nnMain` sem crash             | ✅ | 2026-11-28: log `[phase 2] 288 static constructors` → `[phase 3] nnMain` (`build/run.log`); `nnMain` roda centenas de chamadas antes de parar |
| 4 | Unity inicializa                        | ✅ | 2026-11-28: com o GC ligado a engine inicializa, roda C# (exceções capturadas), faz coletas, lê as tabelas do jogo e o catálogo de Addressables e entra no laço principal (`build/run.log`) |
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

- `tools/nso2elf.py` + `stella.py convert`: 4 ELFs em `analysis/elf/` e um
  `<módulo>.symbols.json` com imports/exports. `tests/test_convert.py` passa.
- `main`: 987 imports (950 no `sdk`, 31 no `subsdk0`, 6 não resolvidos —
  hipótese: weak), 51 exports, 248 216 relocações, `nnMain @ 0x62df30`.
- Imports por namespace: hid 122, os 100, friends 57, audio 51, fs 43, ec 39,
  account 26, socket 25, swkbd 24, irsensor 24, oe 20; libc ~245; `nvn*` só 1
  (`nvnBootstrapLoader` — o resto da NVN é obtido por ponteiro em runtime).

Pendente na Fase 0: validar os ELFs numa ferramenta externa (Ghidra/readelf).

## Fase 1 — Estudo da referência (concluída 2026-11-27)

- Witch-Time clonado em `reference/witch-time/` (commit `e82d8b1`, ignorado pelo git).
- [`docs/arquitetura-referencia.md`](arquitetura-referencia.md): mapa genérico ×
  específico de B3, lições de boot, riscos e **decisão**.
- Capítulo 2 escrito.
- **Decisão:** reaproveitar lifter (`tools/wtbuild/src/lifter`) + runtime do
  Witch-Time por importação (commit separado, `UPSTREAM.md`, marcas `[stella]`),
  **sem** `src/switch/` (descriptografia de NCA) e sem o código específico de B3.
- Cobertura preliminar (por nome, estimativa): o runtime do WT tem handler para
  ~348 dos 987 imports (35%); NVN 533 de 535 entradas.
- Buracos conhecidos: **AudioRenderer** (WT só tem AudioOut); `friends`/`ec`/
  `swkbd`/`irsensor`/`socket` sem handler (provável stub); 2 funções NVN.
- Riscos novos: GC Boehm do IL2CPP (varredura conservadora de pilha/registros e
  suspensão de threads) e tamanho do `.text` (~8,8 M instruções).
- B2recomp e ssbu-recomp não foram clonados (o WT já carrega o código deles).

## Bloqueio: REA sem backend

`open_binary` funciona, mas qualquer análise falha com `provider_unavailable`:
- Ghidra: `GHIDRA_INSTALL_DIR` não definido (pede Ghidra 12.1.x) **e** o REA
  informa que no Windows o provider Ghidra só aceita PE — ELF arm64 é recusado.
- Hopper: só macOS. IDA e Kuna: não configurados.
Alternativas: (a) rodar REA/Ghidra no WSL/Linux; (b) Rizin via REA
(`execute_rizin_command`), se instalado; (c) IDA; (d) Ghidra headless direto
com scripts próprios, sem o REA.

## Ambiente

Instalado em 2026-11-28 via winget (escopo do usuário; PATH do usuário já
atualizado — em shells antigos use `source tools/env.sh`):

| Ferramenta | Versão | Observação |
|---|---|---|
| llvm-mingw (UCRT) | clang/lld 23.1.6 | mesmo toolchain do Witch-Time no Windows; gera AArch64 também |
| Rust (rustup 1.29.3) | cargo 1.100.1, host `x86_64-pc-windows-gnullvm` | sem MSVC; linka com o clang do llvm-mingw |
| CMake / Ninja | 4.4.4 / 1.13.2 | |
| Python, git, ffmpeg | 3.15 / — / 9.0.2 | já existiam (ffmpeg é só o binário, sem headers) |

Em `C:/Users/<user>/.stella-deps/` (baixados/compilados em 2026-11-28, mesmas
versões do CI do Witch-Time salvo indicação): SDL3 3.4.18 (pacote MinGW
oficial), Vulkan-Headers `vulkan-sdk-1.4.341.0`, glslang 16.6.0 (compilado
aqui com llvm-mingw, estático), FFmpeg **8.1** LGPL shared (build do BtbN; o CI
deles usa 7.1.5 — compilou e linkou sem erros, comportamento a validar).
`tools/env.sh` exporta `CPATH`, `LIBRARY_PATH` e `WTBUILD_GLSLANG_LIBS`.

**Para remover tudo:** `desinstalar-stella.exe` na raiz (fonte em
`tools/desinstalar/desinstalar.c`; `--simular` só mostra os comandos).

**Ainda faltam:** Ghidra + JDK e Il2CppDumper/Cpp2IL (Fases 2–3). REA MCP **sem backend utilizável**.

Armadilhas encontradas:
- **Espaço no caminho do projeto** (`mario rpg recomp`): `RUSTFLAGS` com `-L`
  quebra. Bibliotecas auxiliares ficam em `C:/Users/<user>/.stella-deps/`.
  Pode voltar a incomodar no `compile`/`link`; se acontecer, considerar mover
  o projeto para um caminho sem espaços (pedir confirmação).
- Compilar o `wtbuild` no Windows sem MSVC exige o contorno do CI deles para a
  crate `intel_tex_2` (copiar os `.lib` do ISPC com nome gnullvm + 5 arquivos
  `.a` vazios + `CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_RUSTFLAGS`); ver
  `reference/witch-time/.github/workflows/release.yml` linhas ~535–542.
  No nosso fork isso some, porque `texpack.rs` (BC7 dos `.pkz`) não será importado.

## Fase 4 — importação do Witch-Time (2026-11-28)

- Commit `ea1fbe0`: cópia fiel de `tools/wtbuild/`, `tools/lifter-check/`,
  `lifter/`, `runtime/`, `LICENSE` (sem `src/switch/`). Ver `UPSTREAM.md`.
- Commit seguinte: `wtbuild` adaptado (sem pacotes/descriptografia, sem etapas
  `book`/`text`, hashes da nossa build). `cargo test --release`: 35 ok.
- **Pipeline real no nosso dump** (`wtbuild setup --dump 0100BC0018138000 --only <etapa>`):

| Etapa | Resultado |
|---|---|
| verify | ok — `Super Mario RPG 1.0.1 (main build ID 97f9664cfb272154) (1934 RomFS files)` |
| convert | ok — `targets/exefs/{main,sdk,subsdk0}.elf`; `targets/romfs` por **hard links** |
| tables | ok — `runtime/gen/` (987 imports; 96 funções do sdk liftadas, 5 530 instruções; `nvn_devinfo.h`, `nvn_sdk_addrs.h`) |
| lift | ok — 4 s, `build/gen_eh/` (mesmos números da medição abaixo) |
| compile | ok — **752 arquivos em 8m56s** (8 jobs, i5-13450HX, `-march=x86-64-v3`), 0 falhas; `build/obj` = 267 MB; 42 arquivos com função > 5000 instruções compilada sem otimização (`optnone`, ver `build/obj/_report.txt`) |
| link | ok — 9 s; runtime compilado aqui (69 arquivos C) + `game.dll`; precisou de `ldexp` em `wt_tables.c` (UPSTREAM.md) |

Atenção: `targets/romfs` são hard links para os arquivos do dump — apagar
`targets/` é seguro, mas **editar** um arquivo ali altera o dump.

### Ciclo de boot (2026-11-28) — como rodar

```
tools/run.sh 40        # religa o runtime, roda 40 s com WT_STRICT=report, log em build/run.log
```
Trace de todas as chamadas de import: `build/run/boot_trace.txt`.

O que foi resolvido, na ordem em que o boot parou:

| # | Onde parou | Causa | Correção |
|---|---|---|---|
| 1 | crash do host em `options_row_install+0x98` | código do menu de Opções de B3 lê tabelas em endereços fixos do `main` dele | chamadas específicas de B3 removidas de `boot.c` |
| 2 | escrita em `0xfffe0` num construtor estático | `nn::os::AllocateAddressRegion` sem handler | família de memória virtual (`VirtualAlloc` reserve/commit) |
| 3 | `StandardAllocator::Initialize: buffer too small` | `IsVirtualAddressMemoryEnabled = true` leva a um modo que o alocador herdado não modela | responde `false` (caminho `SetMemoryHeapSize`) |
| 4 | SDK liftado chama `InternalCriticalSectionImplByHorizon::Leave` | mutex recursivo do SDK 14 usa a seção crítica do kernel | palavra de trava modelada no host; `cut` de `IsLockedByCurrentThread` |
| 5 | SDK liftado chama `logb` | construtor de `VibrationConverter` liftado usa libm interna | handlers de libm para o código do SDK |
| 6 | `AbortImpl` no `nnMain` | fila de stubs: `GetSystemTickOrdered`, `pthread_key_*`, prioridades, `fseek/ftell`, `isspace`, `NotNullImpl`... | três lotes de handlers em `stella_imports.c` |
| 7 | abort depois de `open("/dev/stdout")` | a Unity abre o próprio stdout para o log | `open` devolve 1/2 para stdout/stderr |
| 8 | `[libil2cpp] ERROR: Could not open rom:/Data/Managed/Metadata/global-metadata.dat` | `nn::fs::IsMounted("rom")` respondia falso | `rom` conta como montado |
| 9 | `StandardAllocator::Free: ... not a live block` (1ª hipótese) | `std::string` liftado alocava no host e liberava no jogo | símbolos do jogo vencem handlers do host em `sdk_host_call`; `strdup`/`posix_memalign` pelo alocador do jogo |

| 10 | o mesmo `StandardAllocator::Free` (causa real) | **preempção de símbolos**: o `~basic_string` do sdk chama `operator delete` pela PLT (`sdk 0x53f27c: bl 0x5bad50`); no console o rtld liga essa PLT ao `_ZdlPv` do **main** (MemoryManager da Unity), mas o `sdklift` seguia a PLT até o `_ZdlPv` do próprio sdk (`b free`) | `sdklift.rs::resolve`: nome que o main define vence a definição do sdk (lê o `.dynsym` de `main.elf`) |
| 11 | `HOST EXCEPTION` lendo página reservada, dentro de `f_71000a49e0` (laço de marcação do GC Boehm) | o `GET_MEM` do GC é `memalign(0x1000, n)` (`main 0x62cec0`); o handler herdado devolvia memória do `malloc` do Windows, com lixo, que o GC leu como descritores de objeto | `memalign` vai para o `aligned_alloc` do jogo (**hipótese** sobre o que o sdk faz no console) |

| 12 | `UNTRANSLATED INSTRUCTION 0x0ea0ac02` | ~1 480 instruções NEON/CRC sem regra no lifter | 12 formas novas (tabela abaixo); helpers em `runtime/rt_stella.h`; `lift` + `compile` de novo (6m33s) |
| 13 | 14 imports sem handler (`TimedAcquireSemaphore` girando 2,9 M de vezes) | faltavam no runtime herdado | `TimedAcquireSemaphore`, `GetThreadCoreMask`, API C `nnos*` (repasse para o nome C++), `nnsslInitialize`, `nn::vi::GetDisplayVsyncEvent` |
| 14 | objeto vivo liberado pelo GC (`HOST EXCEPTION` lendo `0x56a` em código C#) | o GC da Unity lê a pilha e o id da thread direto da `nn::os::ThreadType` (`+0x50` base, `+0x58` tamanho, `+0x1b0` id; `main 0x11082ec`, `0x1108064`); o runtime herdado não preenchia esses campos, então o id 0 = "sem thread" e nenhuma pilha era varrida | `os_thread_publish()` preenche os campos; `SuspendThread` / `ResumeThread` / `GetThreadSuspendCount` / `GetThreadContext` implementados com **pontos seguros** (a thread só para ao sair de um handler, quando o `Ctx` está completo) |
| 15 | `stat`, `nn::diag::GetBacktrace`, `nn::oe::GetProgramTotalActiveTime` sem handler → exceção C# e leitura de nulo | faltavam | `stat` sobre os handlers de `nn::fs`; backtrace seguindo a cadeia de `x29`; relógio |

**Instruções acrescentadas ao lifter** (decodificação conferida contra o desmontador do LLVM; semântica testada em `tests/test_rt_stella.c`):

| Instrução | Ocorrências | Helper |
|---|---|---|
| `SMAXP` / `SMINP` / `UMAXP` (e `UMINP`) | 579 | `v_maxminp` |
| `FMAXP` / `FMINP` (e `FMAXNMP` / `FMINNMP`) | 296 | `v_fmaxminp` |
| `FCVTN{2}` / `FCVTL{2}` (float↔half, double↔float) | 368 | `v_fcvtn` / `v_fcvtl` |
| `CMGE` / `CMLT` (e `CMGT` / `CMLE`) contra zero | 35 | `v_cmp0` |
| `REV32` (e `REV16`) | 28 | `v_rev` |
| `ADDHN{2}` (e `SUBHN`, `RADDHN`, `RSUBHN`) | 92 | `v_addhn` |
| `SRI` / `SLI` | 67 | `v_sri` / `v_sli` |
| `CRC32B` / `CRC32X` (e as demais larguras e `CRC32C*`) | 9 | `crc32_arm` |

Depois disso o lift não deixa nenhuma instrução real sem tradução: sobram 148 `udf` (armadilhas) e 6 palavras de
dados do cabeçalho. Limite do teste: `tools/lifter-check` (comparação contra o Unicorn) não compila aqui — o
`bindgen` pede `libclang.dll`, que o llvm-mingw não traz. Os helpers foram testados só com valores calculados à mão.


**Onde está parado agora — o laço principal roda; faltam `setjmp` e shaders**

Com o GC ligado (sem nenhuma opção de diagnóstico) o jogo: inicializa o IL2CPP, roda C#, faz coletas com parada do
mundo (trace: `SuspendThread` → `GetThreadContext` → `ResumeThread`, nunca caiu no plano B), lê as próprias tabelas
(`stat(rom:/Data/StreamingAssets/data_tbl/command_menu.tbl) -> arquivo`), abre o catálogo de Addressables
(`aa/catalog.json`), consulta controle e tela de toque a cada quadro e envia comandos de desenho.

Renderizador Vulkan (padrão) — para no primeiro draw:
```
nvn_vk: program #12 fragment stage: machine code not translated: instruction TEX (b) (deba0040a0670001) at word 13
nvn_vk: NOT IMPLEMENTED in the Vulkan back end: a draw whose vertex, fragment or tessellation stage could not be translated
```
Renderizador OpenGL herdado (`tools/run.sh 30 WT_RENDERER=gl`) — pula os draws sem shader e segue:
```
nvn_gl: frame 1: 0 draws (3 skipped), 4 clears      ...      display: 13 frames presented
setjmp: call site is not the `cbnz w0; mov x0,x19; mov x1,x21; blr x20` pattern this port can run (guest caller 0x7100fa29c0)
```
Ou seja: 13 quadros apresentados, mas **vazios** (só limpezas de tela) — ainda não conta como marco 5.

Pendências, em ordem de bloqueio:
- **`setjmp` / `longjmp`** de verdade: o runtime herdado só aceita um formato de chamada (o do Lua no Smash); o
  nosso jogo chama `setjmp` em `main 0xfa29c0` (hipótese: decodificador de imagem, libpng/libjpeg) com outro formato.
- **Shaders**: o tradutor Maxwell→GLSL não conhece `TEX (b)` e `TXQ (b)` (as formas "bindless", com o handle da
  textura vindo de um constant buffer) nem "texture handle at constant buffer word 72" (compute). Dos 51 programas
  recebidos, 2 estágios traduziram.
- **Entrada**: `nn::hid::GetNpadStates(NpadFullKeyState*, int, const uint&)` e `GetTouchScreenStates<16>` sem handler
  (chamados todo quadro; hoje devolvem 0 estados).
- **NVN**: `nvnCommandBufferSetControlMemoryCallbackEnabled` e `nvnCommandBufferSetProvokingVertexMode` sem
  implementação (obtidos, ainda não chamados).
- `FreeAddressRegion` recebe o endereço alinhado, não a base da reserva: o `VirtualFree` falha em silêncio.

Limites conhecidos do suporte ao GC (comentados em `runtime/os_threads.c`):
- uma thread que fique ~100 ms sem chamar nenhum import é congelada pelo Windows (plano B) e o `Ctx` pode estar
  atrasado; o log avisa (`[stella] GC: thread ... parada fora de um ponto seguro`). Não aconteceu até aqui;
- depois de uma exceção C++ a thread pode constar como "segura" até o import seguinte;
- o layout de `ThreadContextInfo` além dos campos que o GC lê é hipótese.

Ferramentas de depuração e análise (`[stella]`):
- `tools/disasm.py`: desmonta um trecho do `main` com o nome dos imports em cada chamada, e lista quem chama um import
  (`--callers`). Foi assim que o código de parada do mundo do GC foi achado;
- numa violação de acesso, o relatório diz de quem é a memória (região e, se for o heap do host, o bloco mais próximo);
- `WT_CRASH_DUMP="21:4,@7103a9e8c8:2"`: despeja N palavras a partir de `xR` ou de um endereço absoluto;
- `WT_TRACE_RET=lo:hi` (hex): lista os imports que devolvem endereço na faixa;
- `WT_GUEST_ENV="NOME=valor;..."`: variáveis de ambiente visíveis ao jogo (`getenv`), p.ex. `GC_DONT_GC=1`.

Pontos a revisar depois (atalhos conscientes, todos comentados no código):
`IsMounted` só conhece `rom`; `GetRamDiskBufferSize` e `NotNullImpl` são
hipóteses; prioridades de thread fixas em 44; `_setjmp` só despeja registradores
para o GC (sem `longjmp`); destrutores de `pthread_key_create` não rodam.

## Fase 4 — primeira medição (adiantada, 2026-11-28)

`wtbuild` da referência compilado sem alterações e rodado no nosso `main`
(`wtbuild nso2elf` + `wtbuild lift --no-patches`, saída em `analysis/wt/`):

| Métrica | Valor |
|---|---|
| Tempo do lift | 3 s |
| Funções | 154 103 (152 217 vindas de FDEs da `.eh_frame`) |
| Instruções | 9 210 621 |
| Arquivos C gerados | 750 (698 MB) |
| Funções com LSDA / landing pads | 1 929 / 15 565 |
| Não traduzidas | 69 959 (0,76%) |

Das não traduzidas: 68 330 são palavras `0x00000000` (padding) e 148 são
`udf` (`0xe7ffdefe`, traps). **Faltam de verdade ~1 480 instruções**, quase
todas NEON: `simd-i3` 579, `simd-misc` 431, `simd-f3` 296, `simd-e` 92,
`simd-shift` 67, `dp2` 9. Encodings mais comuns: `0x0e216800` (105),
`0x0e616800` (44), `0x0e617800` (40), `0x0e214041` (28), `0x0ea1ac21` (26).
Nada foi compilado ainda (marco 2 continua aberto).

## Perguntas abertas / hipóteses

- H1: a versão é 1.0.1 (string em `globalgamemanagers`) — confirmar com UnityPy.
- H2: o `main` importa 31 símbolos `movie::` (Extractor/Decoder) do `subsdk0` →
  hipótese: CRI demultiplexa o USM e o H.264 vai para `movie::Decoder`. Confirmar
  achando os call sites (Fase 2/7).
- H3: os 6 imports não resolvidos do `main` são weak.
- Falta um arquivo `LICENSE` com o texto completo da GPL-3.0.

## Próximos 3 passos

1. `setjmp` / `longjmp` genéricos no runtime (salvar `x19..x30`, `sp`, `d8..d15` e desfazer a pilha do host até o
   ponto do `setjmp`), começando por entender o chamador em `main 0xfa29c0` com `tools/disasm.py`.
2. Tradutor de shaders: `TEX (b)` / `TXQ (b)` (texturas "bindless") — é o que separa do primeiro quadro com imagem
   (marco 5). Junto: `GetNpadStates` / `GetTouchScreenStates` e as 2 funções NVN.
3. Capítulos 4 (lifter: instruções NEON, preempção de símbolos) e 5 (HLE: `memalign`, GC e pontos seguros) — o
   material está todo nesta página e continua devendo. Tornar o `lifter-check` utilizável (precisa de `libclang.dll`).
