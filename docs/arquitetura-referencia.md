# Arquitetura da referência: Witch-Time

Estudo do [Witch-Time](https://github.com/Zexyen/Witch-Time) (Zexyen; GPL-3.0),
clonado em `reference/witch-time/` no commit `e82d8b1` (2026-11-27). Linhagem:
**ssbu-recomp** (Denkishi) → **B2recomp** (K0NL) → **Witch-Time**.

Objetivo deste documento: separar o que é **genérico** (serve para qualquer jogo
de Switch) do que é **específico de Bayonetta 3**, e decidir a base do
stella-recomp. Os caminhos citados são relativos a `reference/witch-time/`.

## 1. Visão geral

```mermaid
flowchart LR
    subgraph PC do jogador
      D[dump: exefs + romfs] --> V[verify]
      V --> C[convert<br/>NSO → ELF]
      C --> M[mods<br/>pchtxt/ips]
      M --> T[tables<br/>layout, imports,<br/>pedaços do sdk]
      T --> L[lift<br/>AArch64 → C]
      L --> CC[compile<br/>clang -O2]
      CC --> LK[link<br/>game.dll]
    end
    LK --> G[game.dll<br/>código do jogo traduzido]
    R[runtime pré-compilado<br/>witch-time-game.exe<br/>SEM nada do dump] --> RUN((jogo rodando))
    G --> RUN
```

Ponto central de higiene legal: o **runtime não contém nada do dump**. Os números
que ele precisa do `main`/`sdk` do jogador são `extern const` definidos dentro
de `game.dll`, gerado localmente (`runtime/split`, `runtime/wt_tables.c`).

## 2. O modelo de execução (genérico)

Definido em `runtime/runtime.h`:

- **Cada função do jogo vira `void f_<endereço>(Ctx *c)`**. `Ctx` guarda o estado
  da CPU: `x[32]` (x31 = SP), `v[32]` (NEON, 128 bits), flags `N Z C V`,
  `tpidr` (TLS) e o monitor de exclusividade (`ex_addr`, `ex_val`).
- **Uma instrução → uma linha de C** (`tools/wtbuild/src/lifter/mod.rs`).
- **Memória do jogo mapeada no endereço real** (`0x71xxxxxxxx`): um ponteiro do
  jogo *é* um ponteiro do host. `rd64(a)` é só um `memcpy` de `a`. Sem MMU, sem
  tradução de endereço — por isso é rápido, e por isso só funciona em 64 bits.
- **Chamada direta** (`bl`) vira chamada de função C. **Chamada indireta**
  (`blr x8`) vira `call_indirect(c, addr)`: busca numa hash `endereço → f_...`
  montada a partir de `fn_table` (`runtime/hostrt.c`).
- **Import** (função do `sdk`) vira `host_import(c, índice)`, que despacha para
  um *handler* em C registrado por nome mangled (`register_imports`).
- **Atômicos**: `LDXR/STXR` viram compare-and-swap usando o valor lido
  (`stx64`). `LDAR/STLR` são acessos normais em x86-64 (que já é fortemente
  ordenado) e atômicos de verdade em host AArch64.
- **Exceções C++** (`lifter/eh.rs`): toda FDE da `.eh_frame` é entrada de
  função; funções com *landing pads* viram `u_<addr>(Ctx*, rp)`, onde `rp` diz
  em que pad retomar. O unwinder é do runtime (`nnunwind.c`, `nncxxrt.c`,
  `game_shim_eh.c`).
- **Jump tables** (`switch`): padrão `adr; ldrb/ldrh; add; br` reconhecido para
  que a base da tabela não seja confundida com entrada de função
  (RE_NOTES §3 e §7 — três bugs de boot vieram daí).

## 3. Mapa: genérico × específico

### Build (`tools/wtbuild/src/`, Rust, ~19,6 mil linhas)

| Arquivo | O que faz | Para nós |
|---|---|---|
| `nso.rs` | NSO → ELF | genérico (já temos equivalente em Python) |
| `lifter/mod.rs` | 1 instrução → C | **genérico, núcleo a reaproveitar** |
| `lifter/eh.rs` | lift do programa inteiro + EH | genérico, **mas** contém `HOST_OVERRIDES`, `UI_SIZE_SITES`, patches do menu de Opções: tabelas de endereços de B3 a remover |
| `lifter/fps.rs`, `fps_counters.txt`, `fps_census.rs` | contadores de frame de B3 | específico |
| `tables.rs` | gera `runtime/gen/` (layout, imports, constantes do sdk) | genérico; respostas de `nvnDeviceGetInteger` dependem da versão do SDK |
| `sdklift.rs`, `nvn_procs.rs` | **lifta pedaços do próprio `sdk`** do jogador (funções puras, armazenamento de textura NVN) | genérico na ideia; raízes (`lifter/sdklift_roots.txt`) são por jogo/SDK |
| `compile.rs`, `link.rs`, `target.rs` | clang -O2 em paralelo, link de `game.dll` | genérico |
| `pchtxt.rs` | mods `.pchtxt`/`.ips` | genérico (opcional) |
| `setup.rs` | orquestra as etapas; hashes de B3 | esqueleto genérico, hashes específicos |
| `switch/` (NCA, chaves, crypto) | extrai NSP/XCI **descriptografando** | **NÃO reaproveitar** (regra do projeto: não descriptografar) |
| `text.rs`, `text_strings.rs`, `texpack.rs` | texto e texturas dos `.pkz` da Platinum | específico |
| `fake.rs`, `smoke.rs`, `golden.rs` | módulos falsos para testar sem dump | genérico e **muito útil** didaticamente |

### Runtime (`runtime/`, C, ~65 mil linhas sem third_party)

| Área | Arquivos | Para nós |
|---|---|---|
| Núcleo | `runtime.h`, `rt_ext.h`, `neon.h`, `hostrt.c`, `boot.c` | genérico |
| C/C++ runtime | `clib.c`, `nnlibc2.c`, `nncxxrt.c`, `nncxxlib.c`, `nnunwind.c`, `nniostream.c` | genérico |
| Threads/OS | `os_threads.c`, `r2_imports.c`, `plat.h`, `plat_posix.c`, `win32/`, `posix/` | genérico |
| Arquivos | `nnfs.c`, `nnfsdir.c` | genérico + camadas `.pkz` específicas |
| Input | `nnhid.c`, `nnpad_sdl.c` | genérico (SDL3) |
| Áudio | `nnaudio.c` | **só AudioOut** + Opus; sem AudioRenderer |
| Vídeo | `nnmovie_mf.c` | `movie::` (subsdk0) reimplementado sobre FFmpeg |
| Gráficos | `nvn_gl.c` (frente NVN + backend GL), `nvn_vk*.c` (Vulkan), `nvn_sdk.c`, `nvn_stub.c` | genérico; offsets de objetos NVN dependem da versão do SDK |
| Shaders | `mx_translate.c`, `mx_ops.h` | **Maxwell → GLSL** → SPIR-V via glslang. Genérico |
| Texturas | `tex_decode.c`, `tex_pack.c` | ASTC → RGBA/BC7. Genérico |
| Jogo | `game_shim_eh.c`, `b3_imports.c`, `pcmenu.c`, `options_row.c`, `prompts.c`, FSR/DLSS/FG, conquistas, Discord | específico de B3 |

Fora isso: `launcher/` (GUI), `android/`, `recomplauncher.json` — não precisamos agora.

## 4. Lições do boot de Bayonetta 3 que valem para nós

Da seção 7 de `docs/RE_NOTES.md` (o que travou o boot, em ordem):

1. Jump tables cortando funções ao meio → correção no lifter.
2. Construtores estáticos chamando classes do SDK sem handler → **liftar do sdk**.
3. `__libcpp_thread_get_current_id` devolvendo 0, `pthread_once`, `call_once`.
4. Exceção lançada sem entrada de retomada.
5. **TLS com imagem inicial** (`.tdata`): cada thread precisa de uma cópia.
6. NVN: versão da API, alinhamentos de pool, versões de código de GPU — tudo
   tirado do sdk do jogador.
7. Tamanho de heap reportado ao jogo (memória de aplicação do console).

A estratégia deles é: **rodar, ver onde para, corrigir, repetir**, com
`WT_STRICT=report` listando imports sem handler. Vamos fazer igual.

## 5. Quanto disso cobre o Super Mario RPG? (medição preliminar)

Cruzei os 987 imports do nosso `main` com os nomes que o runtime do Witch-Time
registra (por texto, expandindo macros de prefixo — **estimativa**, a contagem
exata fica para `docs/hle_gap.md` na Fase 2):

| Família | Importados | Com handler no WT |
|---|---|---|
| C (libc) | 246 | 108 |
| nn::hid | 124 | 31 |
| C++ (libc++/ABI/`movie::`) | 115 | 49 |
| nn::os | 100 | 65 |
| nn::friends | 75 | 2 |
| nn::audio | 51 | 16 |
| nn::fs | 43 | 20 |
| nn::ec | 39 | 0 |
| nn::account | 26 | 13 |
| nn::socket | 25 | 7 |
| nn::swkbd / nn::irsensor | 24 / 24 | 0 / 0 |
| nn::oe | 20 | 12 |
| outros | 71 | 25 |
| **Total** | **987** | **348 (~35%)** |

- **NVN**: o `main` contém 535 nomes `nvn*`; o runtime do WT conhece 533. Faltam
  só `nvnCommandBufferSetControlMemoryCallbackEnabled` e
  `nvnCommandBufferSetProvokingVertexMode`. Excelente notícia para a Fase 6.
- **Áudio**: importamos a família **AudioRenderer** (voices, mixes, memory
  pools) *e* AudioOut. O WT só tem AudioOut. É o maior buraco de HLE conhecido.
- **Vídeo**: o `main` importa 31 símbolos `movie::` (Extractor/Decoder) do
  `subsdk0`. O WT já os reimplementa com FFmpeg. Isso sugere que os `.usm` são
  demultiplexados pela CRI mas o H.264 é decodificado via `movie::Decoder`
  (**hipótese**, a confirmar na Fase 7).
- Muitos imports faltantes são de serviços online/sistema (`friends`, `ec`,
  `swkbd`, `irsensor`, `socket`) que a Unity linka sempre, mas um jogo offline
  provavelmente nunca chama: stubs "não disponível" devem bastar.

## 6. Diferenças do nosso alvo que criam risco

| Risco | Por quê | Mitigação |
|---|---|---|
| Tamanho | `.text` de 35 MiB (≈ 8,8 M instruções; B3 tem 5,1 M → 0,6 GB de C) | compilação paralela; medir cedo |
| **GC do IL2CPP (Boehm)** | varre pilhas e registradores de forma conservadora e suspende threads. Aqui os registradores vivem em `Ctx` e a pilha do jogo é memória do jogo | estudar como o GC enumera/suspende threads (provável `nn::os`); pode exigir handlers dedicados |
| Chamadas indiretas em massa | IL2CPP usa vtables, *invokers* e ponteiros de método para tudo | `call_indirect` já é hash O(1); validar cobertura de `fn_table` com os metadados |
| Exceções gerenciadas | exceções C# viram exceções C++ | `eh.rs` já trata landing pads |
| SDK 14.3.1 (B3: 13.3.2) | offsets de objetos NVN e respostas de `GetInteger` | re-derivar com `nvn-procs`/`tables` |
| AudioRenderer | não existe no WT | implementar mixer próprio sobre SDL3 |
| Windows | runtime nasceu Win32 (waveOut, Media Foundation) e ganhou camada POSIX | Windows é o caminho mais testado deles; bom para nós |

## 7. Decisão: base do stella-recomp

**Reaproveitar lifter + runtime do Witch-Time (fork "por importação"),** não
escrever do zero e não usar outra base.

Justificativa:
1. O lifter já traduz 100% das instruções de um `main` de 21 MiB e é validado
   contra o Unicorn; reescrever isso seria meses de trabalho sem ganho didático
   proporcional (vamos estudá-lo e documentá-lo no capítulo da Fase 4).
2. A camada NVN→Vulkan e o tradutor de shaders Maxwell são a parte mais cara de
   qualquer recomp de Switch, e cobrem 533 de 535 entradas NVN que usamos.
3. A arquitetura "runtime sem dados do dump + `game.dll` gerado localmente" já
   atende às nossas regras legais.
4. Mesma licença (GPL-3.0) que já adotamos.

Como importar (proposta, a executar na Fase 4):
- Copiar `tools/wtbuild/` (sem `src/switch/`, `text*.rs`, `texpack.rs`,
  `fps*.rs`, `perf_bench.rs`, `lprof.rs`) e `runtime/` (sem os arquivos da
  coluna "específico") para o nosso repositório, **num commit separado** que
  registra o commit de origem, mantendo `LICENSE`, cabeçalhos e um `UPSTREAM.md`
  no estilo do deles (cada alteração nossa marcada `[stella]`).
- Esvaziar as tabelas de endereços de B3 (`HOST_OVERRIDES`, `UI_SIZE_SITES`...).
- Trocar a etapa `verify` pelos nossos hashes (`config/target.toml`).
- Manter nossas ferramentas Python (`tools/`) como versão didática de
  `verify`/`convert`; o pipeline "de produção" passa a ser o `wtbuild` adaptado.

Alternativas descartadas: (a) escrever lifter próprio — didático, mas inviável
no prazo; fica como exercício parcial (um mini-lifter de exemplo no capítulo 4);
(b) emulação/JIT — foge do objetivo; (c) recompilar a partir do C# recuperado
do IL2CPP — seria *descompilação*, não recompilação estática, e reproduziria
código do jogo.
