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
| 2 | `lift` + `compile` + `link` → executável | ✅ | 2026-11-28: `link: ok` — `build/game.dll` 202 MB (752 objetos), `build/witch-time-game.exe` 7,4 MB (hoje `build/mario-rpg-recomp.exe`), `build/wt_glslang.dll` |
| 3 | Chega em `nnMain` sem crash             | ✅ | 2026-11-28: log `[phase 2] 288 static constructors` → `[phase 3] nnMain` (`build/run.log`); `nnMain` roda centenas de chamadas antes de parar |
| 4 | Unity inicializa                        | ✅ | 2026-11-28: com o GC ligado a engine inicializa, roda C# (exceções capturadas), faz coletas, lê as tabelas do jogo e o catálogo de Addressables e entra no laço principal (`build/run.log`) |
| 5 | Primeiro frame via Vulkan               | ✅ (com ressalva) | 2026-11-29: Vulkan mostra "Loading...", título, menu e vídeo de abertura, mas só com `WT_VK_MISSING=warn` (3 recursos faltando; ver abaixo). OpenGL: o mesmo, sem ressalva |
| 6 | Logos / título com áudio                | ✅ (com ressalva: música medida por WAV, não ouvida) | 2026-11-28: tela de título, menu de dificuldade e vídeo de abertura aparecem (OpenGL); som não conferido e o jogo avança sozinho (ver abaixo) |
| 7 | Controle do Mario no mapa               | ✅ (com ressalva) | 2026-11-29: primeira sala (castelo do Bowser) em tempo real a 60 fps, com a interface; o analógico programado (`WT_SCRIPT`) move o Mario. Ressalvas: só entrada programada foi testada; no Vulkan depende de `WT_VK_MISSING=warn`; no OpenGL o Mario sai em silhueta |
| 8 | Batalha completa                        | ✅ (com ressalva) | 2026-11-29: primeira batalha (Terrapin) por roteiro: menu de batalha, ataque, "YOU WIN!" (Exp. 2, Coins 2), volta ao mapa. Vulkan com `WT_VK_MISSING=warn`; só entrada programada |
| 9 | Salvar e carregar                       | ✅ (com ressalva) | 2026-11-29: o autosave é confirmado em `build/userdata/save` e a tela Load o mostra e carrega (Bowser's Keep, LV 1). Ressalvas: só o autosave foi testado (não o save manual); a data sai em 1970 |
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
| 16 | `setjmp: call site is not the ... pattern this port can run` (`main 0xfa29c0`) | o `setjmp` herdado só aceita o formato de chamada do Lua no Smash; o nosso jogo tem 17 chamadas de vários formatos | o lifter troca cada `bl setjmp` do main pela macro `STELLA_SETJMP` (`runtime/rt_stella.h`): o `setjmp` do PC roda dentro da própria função traduzida; `longjmp` genérico; `lift` + `compile` de novo (8m18s) |
| 17 | asserts do CRI Atom ao abrir o áudio (`crinc_voice_switch.cpp:411/412`) | o CRI pede 6 canais e confere canais e taxa; a forma de `OpenDefaultAudioOut` com evento e alguns getters não tinham handler | 6 canais concedidos (mistura para estéreo no host, que já existia), `GetAudioOutSampleRate` e afins |
| 18 | leitura de nulo depois de `HardwareOpusMultiStreamDecoder` sem handler | o CRI usa o decodificador Opus multistream do sistema | classe refeita sobre a libopus, com a tabela virtual na ordem lida do sdk do jogador (`sdk 0xcba138`); sem `libopus-0.dll` entrega silêncio |
| 19 | nenhum draw executado: `TEX (b)` / `TXQ (b)` não traduzidos | os shaders da Unity usam texturas e samplers **separados**: `MOV rT, c2[90+2k]` · `LOP.OR rH, rT, c2[346+2j]` · `TEX (b) ..., rH` (lido com `tools/mxdis.py`) | tradutor: `sep_unit` reconhece o padrão e cria uma unidade por par (textura k, sampler j); renderizador OpenGL: `BindSeparateTexture/Sampler` guardados à parte e a tabela de handles montada por programa (`sep_rebuild`) |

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




| 20 | tela preta depois do "Loading...": `movie::CreateVp9DecoderConfigurationData` sem handler, chamado sem parar | os vídeos são `.usm` com VP9; quem os lê é o CRI Sofdec dentro do jogo, que entrega **quadros comprimidos** ao `movie::Decoder` e pede a saída numa **textura** (formato 3, modo 2; `subsdk0 0x11b9b8`, `main 0x151fa40`). O runtime herdado só conhecia o esquema de B3 (o Extractor dele lê o arquivo) com saída NV12 em memória | modo "quadro cru" em `runtime/nnmovie_mf.c`: buffers de entrada reais, VP9 pela libavcodec, quadro convertido para RGBA e escrito na textura do jogo pelo renderizador |

| 21 | Vulkan parava no primeiro draw | (a) ignorava os binds separados; (b) o jogo desenha com **quads** (primitiva 7 da NVN), que o Vulkan não tem; (c) shaders maiores copiam o handle (`MOV rH, rOutro`) ou montam o par na ordem inversa; (d) `TLD (b)` | (a) `VStage.nsep` + `sep_apply` (os pares vão também no registro em disco; `MX_VK_VERSION` 26); (b) quads viram um draw indexado de triângulos (`quad_indices`); (c) `handle_words` segue cópias e `LOP.OR` em qualquer combinação; (d) `TLD (b)` pelo `op_tld` |

**Onde está parado agora — batalha e save funcionam por roteiro**

Roteiros usados (Vulkan, `WT_VK_MISSING=warn`; cada passo é `segundo[+duração]:teclas`):
- jogo novo: `10:Z 14:Z 30:! 32+1.5:! 36:! 40:Z ... 92:Z` — título, dificuldade, pular o vídeo, diálogos; chega à
  primeira sala e, por volta de t = 92 s, grava o **autosave**;
- continuar: `12:Z 18:Z 24:Z` — título → tela Load (mostra o autosave "Bowser's Keep", LV 1, tempo de jogo) →
  "Start from this save data?" → Yes → de volta à sala;
- andar e lutar: `34+3:ur 39+3:u 44+3:r` leva o Mario pela porta vermelha até a sala seguinte, onde um Terrapin o
  alcança; depois `Z` a cada 3 s: menu de batalha (Item / Special / Attack / Other), ataque, "YOU WIN! Exp. 2
  Coins 2", volta ao mapa.

O que foi preciso: `nn::fs::Commit(const char *)` (o runtime tinha o handler sob o nome antigo `CommitSaveData`) e
`Enter / LeaveExitRequestHandlingSection`. O save usa o diário que o runtime já tinha (`build/userdata/save` é o
estado confirmado; `save.work.<pid>` o trabalho em andamento).

Pendências desta etapa:
- a **data do autosave** aparece como `01/03/1970 00:58`: registrei `nn::time::ToPosixTime` e
  `std::chrono::system_clock::now`, mas não mudou — o carimbo vem de outra função, não identificada;
- só o **autosave** foi testado; o save manual (blocos de save no mapa) não;
- tudo com entrada programada; teclado real, controle físico e som seguem sem conferir.

Diferença entre os renderizadores nesta cena:
- **Vulkan** (`WT_VK_MISSING=warn`): o Mario aparece correto e colorido. Faltam, com aviso no log:
  `nvnCommandBufferSetViewportSwizzles`, `CopyBufferToTexture / WriteTexels into a depth, ASTC-decoded or
  3-component texture` (2 590 chamadas em 115 s), `CopyTextureToTexture within one texture`, e na tradução
  `a shader sampler of type sampler2DMS`. Não sei o que deixa de aparecer por causa deles.
- **OpenGL** (`WT_RENDERER=gl`): o Mario sai como **silhueta preta** e o tapete pisca preto em alguns quadros. Causa
  provável: os shaders dos personagens usam "warp shuffle" (derivadas entre pixels vizinhos), que o tradutor só
  suporta no alvo Vulkan (`machine code not translated: warp shuffle (OpenGL target)`, programas #63, #85, #109...).
Por isso o launcher e o `jogar.bat` passaram a usar o Vulkan por padrão.

A janela do jogo e a do launcher chamam-se "Forest Maze" (nome escolhido pelo usuário; `WT_TITLE` troca).
Para jogar: `mario-rpg-launcher.exe` na raiz (fonte em `tools/launcher/`; compila com `tools/launcher/build.sh`) ou
`jogar.bat`. O launcher mostra o estado, roda o `wtbuild setup` com a saída ao vivo e inicia o jogo com o
renderizador escolhido. Testado: Construir (9 etapas, 14 s com tudo em dia) e Jogar.

Entrada: sem botões o título fica parado; com `WT_PRESS=Z,10,4` o jogo vai do título ao menu e à abertura. O "avanço
sozinho" visto antes era o teclado real com a janela em foco; `tools/run.sh` roda com a janela oculta (`WT_SHOW=0`).
Só o teclado virtual foi testado: controle físico (SDL3) e teclado real ficam para teste manual.

O que falta, em ordem:
1. **Save**: `nn::fs::Commit` e `nn::oe::EnterExitRequestHandlingSection` / `Leave...` sem handler — o jogo acha que
   gravou; nada foi conferido sobre onde o save vai parar nem se carrega (marco 9).
2. **Seguir jogando** com roteiros (`WT_SCRIPT`): sair da sala, primeira batalha (marco 8).
3. **Vulkan**: os recursos listados acima, para rodar sem `WT_VK_MISSING=warn`.
4. **Som**: o runtime conta áudio não nulo, mas ninguém ouviu; a música em Opus sai em silêncio sem a libopus; o
   AudioRenderer (34 imports) ainda não foi alcançado.
5. **Imports sem handler já chamados**: `nn::time::ToPosixTime`, `std::chrono::system_clock::now`, `TimerEvent`
   (`Initialize` / `StartPeriodic` / `Wait`: uma thread gira em falso), vibração (`VibrationMixer::SetMixMode`,
   `VibrationNodeConnection::Connect` / `GetModulation`, `VibrationNode::Update`, `VibrationPlayer::Play` / `Stop` /
   `SetVibrationFileAddress`, `ParseVibrationFile`), `nn::cstd::IsNan` / `IsInf`,
   `StandardAllocator::GetAllocatableSize`.
6. **Shaders**: `TLD4 (b)`, `TXD (b)`, `TMML (b)`; compute "texture handle at constant buffer word 72"; texturas de
   formato inteiro por pares separados nunca são marcadas; "warp shuffle" no alvo OpenGL.
7. **Título**: a tela não mostra menu nem "press any button"; conferir se falta algum draw.
8. **Vídeo**: o decodificador entrega 1 quadro por pacote assim que chega (sem tempo de apresentação).
9. **NVN**: `nvnCommandBufferSetControlMemoryCallbackEnabled` e `nvnCommandBufferSetProvokingVertexMode`.
10. `FreeAddressRegion` recebe o endereço alinhado, não a base da reserva: o `VirtualFree` falha em silêncio.

Hipóteses desta etapa e das anteriores (sem console para conferir): bases 90 e 346 das tabelas de textura e sampler
separados em `c2`; em `TXQ (b)` o handle no registrador dos bits 8..15; a textura de saída do vídeo ser sempre RGBA8.

Limites conhecidos do suporte ao GC (comentados em `runtime/os_threads.c`):
- uma thread que fique ~100 ms sem chamar nenhum import é congelada pelo Windows (plano B) e o `Ctx` pode estar
  atrasado; o log avisa (`[stella] GC: thread ... parada fora de um ponto seguro`). Não aconteceu até aqui;
- depois de uma exceção C++ a thread pode constar como "segura" até o import seguinte;
- o layout de `ThreadContextInfo` além dos campos que o GC lê é hipótese.
Limite do `setjmp`: os registros são por thread e limpos pela posição da pilha; trocas de fibra entre o `setjmp` e
o `longjmp` não foram testadas.

Ferramentas de depuração e análise (`[stella]`):
- `tools/disasm.py`: desmonta um trecho de um módulo do jogo com o nome dos imports em cada chamada (`--callers`
  lista quem chama; `--elf subsdk0` escolhe o módulo);
- `tools/mxdis.py`: lista as instruções de um shader despejado com `WT_SHADERDUMP=<pasta>`;
- `WT_SHOT=<n>` / `WT_SHOT_EVERY=<k>` (herdado): grava quadros apresentados em `build/run/frame_<n>.bmp`;
- `WT_PRESS=Z,10,4` (herdado): aperta uma tecla a cada N segundos; `WT_SHOW=1`: janela visível nos testes;
- `WT_VK_MISSING=warn` (herdado): o Vulkan avisa do que falta e segue, em vez de parar;
- `WT_MOVIE_LOG=1` (herdado): uma linha por chamada do decodificador de vídeo;
- numa violação de acesso, o relatório diz de quem é a memória (região e, se for o heap do host, o bloco mais próximo);
- `WT_CRASH_DUMP="21:4,@7103a9e8c8:2"`: despeja N palavras a partir de `xR` ou de um endereço absoluto;
- `WT_TRACE_RET=lo:hi` (hex): lista os imports que devolvem endereço na faixa;
- `WT_GUEST_ENV="NOME=valor;..."`: variáveis de ambiente visíveis ao jogo (`getenv`), p.ex. `GC_DONT_GC=1`.

Pontos a revisar depois (atalhos conscientes, todos comentados no código):
`IsMounted` só conhece `rom`; `GetRamDiskBufferSize` e `NotNullImpl` são
hipóteses; prioridades de thread fixas em 44; `_setjmp` só despeja registradores
para o GC (sem `longjmp`); destrutores de `pthread_key_create` não rodam.

## Fase 8 (adiantada) — recursos de PC: ícones de botão, música e mods (2026-11-29)

Pedido do usuário depois de jogar pelo launcher ("rodando liso"; havia som mas não música).

**Ícones de botão por dispositivo** (`runtime/stella_prompts.c`, próprio). O jogo mostra botões de quatro jeitos, e
cada um pediu um tratamento (evidência: `WT_TEXDUMP` + capturas com `WT_PROMPTS=1..4`):

| Onde aparece | De onde vem | Como trocamos | Estado |
|---|---|---|---|
| Letras em disco colorido: pílulas dos menus ("B Back"), mapa ("A Go Here") e **menu de comandos da batalha** (X Item / Y Special / A Attack / B Other) | **texto** do TextMeshPro de uma letra só; nos menus vem de `menu_text_<idioma>.tbl`, na batalha está fixo no prefab | gancho em `TMP_Text.PopulateTextBackingArray(string, int, int)` (`main 0x1a74980`, método 48429 dos metadados; lê o texto por `String.get_Chars`, grava em `this+0x6a8`): o lifter troca as chamadas diretas por `h_stella_tmp_text` (`game_shim_eh.c`), que entrega um `System.String` falso de uma letra | ✅ conferido na tela nos três modos (batalha e menu) |
| HUD do mapa ("(X) Items", "(Y) Special", "(+) Menu"), abas L / R | **texturas soltas** ASTC 6x6 (0x8b), forma branca com a letra vazada; 9 hashes conhecidos | troca de textura por hash: tapa a letra e vaza o desenho novo (`prompt_art.h`) | ✅ conferido na tela |
| Ícones dentro das falas | faixa 648x54 RGBA (hash `228a798409ca68b7`), 12 células | pinta o buffer no `CopyBufferToTexture` | código pronto, **não conferido** numa fala |

Famílias: teclado mostra a tecla de `[keyboard]` (Z, X, C, V, ENT...); Xbox só inverte A↔B e X↔Y (e LB/RB/LT/RT);
PlayStation mostra ○ × Δ □ e L1/R1/L2/R2. Quem decide é `nnpad_button_prompts` (o último dispositivo usado, ou
`button_prompts` em `config/controllers.ini`). Limites e achados:
- a fonte do jogo **não tem △** (U+25B3 sai como quadrado de glifo ausente): nos textos usamos o delta Δ (U+0394);
  também faltam 〇 ◯ ✕ ╳; ○ existe mas é pequeno. Nos ícones do HUD (textura) o triângulo é desenhado de verdade;
- o texto só é remontado quando muda: ao trocar de dispositivo, uma letra já na tela fica até a tela reabrir (os
  ícones do HUD mudam na hora);
- teclas com nome de mais de uma letra (Enter, Espaço) não entram nos textos: fica a letra do Switch;
- **risco assumido**: qualquer texto que seja só "A", "B", "X" ou "Y" é trocado, mesmo que não seja botão (nenhum
  caso visto); `+`, `−`, L e R em texto não são tratados;
- faltam os hashes dos ícones soltos de A, B, ZL e ZR (não apareceram nas cenas testadas);
- a primeira versão trocava as letras dentro do `.tbl` ao abrir o arquivo; saiu porque não alcançava a batalha e
  as duas trocas juntas se anulariam.

**Teclado padrão do jogo.** O `controllers.ini` herdado trazia o esquema de jogo de ação do Bayonetta 3 (mouse, WASD).
Novo padrão em `nnpad_sdl.c`: Z X C V = A B X Y, Q E = L R, A S = ZL ZR, Enter = +, Backspace = −, setas = analógico,
I J K L = direcional; mouse desligado. O arquivo antigo do usuário foi guardado como `config/controllers.ini.antigo`.
Atalho consciente: o autoteste herdado do teclado (`nnpad_selftest`) ainda confere o esquema antigo.

**Música** (`runtime/stella_opus.c`, próprio). A música é Opus e passava por `HardwareOpusMultiStreamDecoder`, que só
decodificava com `libopus-0.dll` (ausente → silêncio). Agora, sem a libopus, usa o decodificador Opus da libavcodec
(FFmpeg já é dependência). Evidência: `WT_WAV` gravou 27 s; RMS 0 até 9 s, depois 500–2000 (antes: 0 na música), com
0,03–0,09 cruzamentos por zero por amostra (sinal tonal, não ruído). **Não ouvido por uma pessoa ainda.**

**Mods** (guia: `docs/MODS.md`; ferramenta: `tools/stella_mod.py`).
- arquivos: `mods/<mod>/romfs/...` (mecanismo herdado, `nnfs.c`) — conferido com uma tabela de textos trocada;
- texturas: `mods/<mod>/textures/<hash>_*.png` (`runtime/stella_texmod.c`, próprio; leitor de PNG próprio; encaixe em
  `nvn_front_tex_read`) — conferido recolorindo as duas texturas 1024x1024 do Mario; só no Vulkan;
- tradução: `stella_mod.py textos-exportar / textos-importar` (JSON) — conferido com 26 textos em português, com
  acentos, nos menus e no HUD;
- modelos: troca do `.bundle` inteiro pelo caminho de arquivos — **não testado** (hipótese: o catálogo dos
  Addressables pode conferir CRC);
- launcher: botões "Pasta de mods" e "Controles (.ini)".

### 120 fps (2026-11-29)

`frame_rate = 120` em `config/graphics.ini` (30 a 960; padrão 60). Medido num monitor de 120 Hz, do título à primeira
batalha, por roteiro:

| Rodada | Quadros por segundo (log `nvn_vk: frames`) | Observação |
|---|---|---|
| `frame_rate = 60` | 60,0 | referência |
| `frame_rate = 120`, antes da correção | 60,0 | 2772 quadros "atrasados": o runtime marcava 120, o jogo entregava 60 |
| `frame_rate = 120`, depois | 117,8 a 120,8 (um trecho de carga a 107,9) | 5610 quadros no tick, 116 atrasados |

- **Causa**: a Unity do Switch segura cada quadro esperando o evento de `nn::vi::GetDisplayVsyncEvent`; o relógio herdado
  (`display.c`) sinalizava esse evento sempre a 60 Hz (no Bayonetta ele só conta refreshes). Agora o evento acompanha o
  tick; `WT_VSYNC_60=1` volta ao herdado.
- **Velocidade**: capturas no mesmo segundo a 60 e a 120 mostram a mesma cena (sala aos 30 s, batalha aos 45 s). Aos
  40 s a rodada a 120 estava um pouco adiante (menu da batalha já aberto). **Hipótese**: alguma espera ou transição
  contada em quadros, não em tempo; não localizada.
- Não conferido: física (`FixedUpdate`), sincronia das cutscenes com o som, janelas de tempo dos golpes (o "timed hit"
  é o que mais pode sentir), vídeos, taxas acima de 120 e monitores que não são múltiplos de 60. A opção de taxa no
  menu F1 herdado também não foi testada. Ninguém jogou a 120 ainda: só roteiro e capturas.

### Resolução interna acima de 1080p (2026-11-29)

`resolution_scale` em `config/graphics.ini` (0.25 a 3.0; `WT_VK_SCALE` vence). A textura da janela do jogo é 1920x1080
(log `nvn_vk_scale: screen size`), então 1.0 = 1080p, 1.33 = 1440p, 2.0 = 3840x2160. Funcionou **sem mudar código**: o
mecanismo herdado classifica os alvos pelo tamanho (o da janela e suas metades), não por nomes do Bayonetta.

Medido com escala 2.0 e `frame_rate = 120`, do título à primeira batalha, por roteiro:
- 117,8 a 120,7 fps (o mesmo trecho de carga a 106,1), 0 falhas de chamada Vulkan;
- 41 imagens feitas em 4K, 951 MB de memória de vídeo a mais;
- a janela (1600x900 aqui) recebe o quadro 4K reduzido: é superamostragem. Na captura ampliada, as bordas dos ladrilhos
  do chão saem em degraus a 1.0 e lisas a 2.0; o HUD fica igual.

Não conferido: janela em tela cheia num monitor 4K (aí os pixels a mais chegam à tela, em vez de só suavizar), escalas
intermediárias, vídeos e cutscenes, efeitos que leem a posição do pixel (o log diz que nenhum estágio de fragmento
precisou de tradução nova nesta rodada: os 88 já estavam no cache), `upscaler`, HDR e proporções fora de 16:9.

### Launcher em três passos (2026-12-17)

`tools/launcher/launcher.c` foi refeito (código próprio, C + API do Windows; formas pela GDI+, textos pela GDI):
1. **Seus arquivos do jogo**: lista `exefs\main`, `main.npdm`, `rtld`, `sdk`, `subsdk0` e `romfs\Data`, cada um com
   seu estado. No `main` lê o cabeçalho: sem `NSO0` no começo = não extraído (não tentamos abrir); build ID em `0x40`
   diferente de `97f9664c...` = outra versão. As pastas ficam em `config/launcher.ini` (ignorado); se exefs e romfs não
   estão lado a lado, o launcher monta `dump\` com duas junções do NTFS.
2. **Construir**: barra e nome da etapa lidos das linhas `[i/9]` do wtbuild; sem o `wtbuild.exe`, roda antes
   `cargo build --release`.
3. **Jogar**: quadros por segundo e resolução gravam `frame_rate` / `resolution_scale` em `config/graphics.ini`.

A arte do cabeçalho (céu, estrelas, pinheiros) é desenhada por código: nenhuma imagem do jogo entra no repositório.
Conferido na tela: os estados "tudo pronto" e "faltam arquivos". **Não conferido**: escolher pastas pela janela do
Windows, o caminho das junções, o `cargo build` num clone novo e um build inteiro disparado por este launcher.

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
- H2 (**refutada em 2026-11-28**: os vídeos são VP9 e o CRI entrega quadros crus ao `movie::Decoder`): o `main` importa 31 símbolos `movie::` (Extractor/Decoder) do `subsdk0` →
  hipótese: CRI demultiplexa o USM e o H.264 vai para `movie::Decoder`. Confirmar
  achando os call sites (Fase 2/7).
- H3: os 6 imports não resolvidos do `main` são weak.
- Falta um arquivo `LICENSE` com o texto completo da GPL-3.0.

## Próximos 3 passos

1. Ícones: hashes dos ícones soltos de A, B, ZL, ZR; conferir a faixa das falas numa fala com ícone; `+`/`−`/L/R
   em texto; remontar os textos na hora quando o dispositivo muda.
2. Vulkan sem `WT_VK_MISSING=warn` (`SetViewportSwizzles`, escrita de texels que falta, `CopyTextureToTexture` na
   mesma textura, `sampler2DMS`); troca de texturas também no OpenGL; testar um mod de modelo (`.bundle`).
   Junto: jogar a 120 fps e conferir golpes cronometrados, cutscenes e vídeos; tela cheia em monitor 4K e ultrawide (`aspect_ratio`).
3. Capítulos 4 (lifter), 5 (HLE), 6 (GPU e vídeo) e um 7 (recursos de PC: ícones, música, mods) — o material está
   nesta página e continua devendo; data do save (1970).
