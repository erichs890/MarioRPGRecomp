# UPSTREAM — código importado do Witch-Time

Origem: https://github.com/Zexyen/Witch-Time, commit
`e82d8b147e974b4f9676e3b3246f72e69d55ad40` (2026-11-27). Licença: GPL-3.0
(`LICENSE`; cópias em `runtime/LICENSE` e `lifter/LICENSE`).
O aviso original deles está, sem alterações, em `docs/NOTICE-witch-time.md`;
o histórico de mudanças do runtime em relação ao ssbu-recomp está em
`runtime/UPSTREAM.md`, e o do lifter em `lifter/README.md`.

Linhagem: ssbu-recomp (Denkishi) → B2recomp (K0NL) → Witch-Time (Zexyen) → aqui.

## O que foi copiado (commit "Importa ... (cópia fiel)")

| Caminho | Conteúdo |
|---|---|
| `tools/wtbuild/` | pipeline de build em Rust (lifter em `src/lifter/`) |
| `tools/lifter-check/` | verificação do lifter contra o Unicorn |
| `lifter/` | entradas do lift do SDK e licença |
| `runtime/` | runtime completo (C), incluindo `third_party/` |
| `LICENSE` | texto da GPL-3.0 |

## O que NÃO foi copiado

| Caminho | Motivo |
|---|---|
| `tools/wtbuild/src/switch/` | extrai NSP/XCI **descriptografando** NCAs com as chaves do console. Regra deste projeto: só trabalhamos com `exefs/` e `romfs/` já extraídos. |
| `launcher/`, `android/`, `scripts/`, `tests/`, `config/`, `docs/` | fora do escopo por enquanto |

## Alterações nossas

Toda alteração em arquivo copiado é marcada com `[stella]` no código e listada
aqui, com data.

### 2026-11-28 — o `wtbuild` sem pacotes e sem as partes de Bayonetta 3

Removidos (arquivos inteiros):

| Arquivo | Motivo |
|---|---|
| `tools/wtbuild/src/text.rs`, `text_strings.rs`, `testdata/golden/text_banks.txt` | textos do menu de Opções nos `.pkz` de B3 |
| `tools/wtbuild/src/texpack.rs`, `tex_shim.c`, `build.rs` | pacote BC7 das texturas dos `.pkz` de B3 (levava junto a crate `intel_tex_2`, que só linka com MSVC) |
| `tools/wtbuild/src/fps_census.rs`, `perf_bench.rs`, `lprof.rs`, `testdata/golden/perf_bench_report.md` | ferramentas de medição específicas de B3 / Linux |

Alterados (marcados `[stella]`):

- `tools/wtbuild/Cargo.toml`: sem `aes`, `intel_tex_2`, `crc32fast`, `cc`; descrição.
- `tools/wtbuild/src/main.rs`: sem os módulos acima e seus comandos (`text`,
  `textures`, `pkz`, `dat`, `fps-census`, `lprof`, `perf-bench`, `extract`, `find-keys`).
- `tools/wtbuild/src/setup.rs`:
  - `VERSION`, `EXEFS`, `ROMFS_FILES`, `ROMFS_MANIFEST`: hashes de Super Mario RPG
    1.0.1 (os mesmos de `config/target.toml`);
  - etapas `book` e `text` removidas (9 etapas em vez de 11), com as funções
    `step_verify_packages`, `step_convert_packages`, `step_book`, `build_program`,
    `verify_program1_romfs`, `book_not_built`, `step_text`, as constantes
    `PROGRAM1_*` e dois testes;
  - `.nsp`/`.xci` entram na lista de formatos recusados; `--update`/`--keys` são
    recusados com mensagem;
  - `convert_lost` olha `romfs/Data/globalgamemanagers` em vez de `root_000.pkz`;
  - `deps`: bibliotecas do runtime ausentes viram *aviso* quando se roda uma única
    etapa anterior ao link (`--only verify|convert|tables|lift|compile`).

Ainda **não** removido (fica inerte porque o lifter só aplica quando detecta o
`main` de B3, `Image::b3`): `lifter/fps.rs`, `HOST_OVERRIDES`, `UI_SIZE_SITES`,
patches do menu de Opções em `lifter/eh.rs`; e, no `runtime/`, os arquivos
específicos de B3 (ver `docs/arquitetura-referencia.md`). `lifter/sdklift_roots.txt`
ainda é o de B3 (funcionou no nosso sdk 14.3.1: 96 funções liftadas).

Verificação: `cargo test --release` → 35 testes ok (os *goldens* do lifter
continuam byte a byte iguais aos do upstream).

### 2026-11-28 — `ldexp` para o `game.dll`

- `runtime/wt_tables.c`: definição de `ldexp` sob `#ifdef _WIN32`. O `game.dll`
  é linkado com `-nostdlib` só contra a `libucrtbase.a` do mingw-w64; na versão
  do llvm-mingw 20261117 essa biblioteca não exporta mais `ldexp` (foi para a
  `libmingwex.a`), e o código liftado a chama (conversões de ponto fixo de
  `rt_ext.h` com nº de bits variável). Sem isso: `undefined symbol: ldexp`.

### 2026-11-28 — boot até o `nnMain` e a inicialização do IL2CPP

Arquivo novo (próprio): `runtime/stella_imports.c` — handlers de imports que o
runtime herdado não tinha (memória virtual do `nn::os`, seção crítica interna
do Horizon, libm/libc simples, `pthread_key_*`, `clock_gettime`, `_setjmp`
para o GC, etc.). Cada handler explica no comentário por que apareceu.

Alterações em arquivos copiados (marcadas `[stella]`):

- `runtime/boot.c`: sem `options_row_install()`, `presence_start()`,
  `achievements_start()/shutdown()` (específicos de B3; o primeiro era o crash
  inicial); chama `register_stella_imports()`.
- `tools/wtbuild/src/link.rs`: `stella_imports.c` na lista de fontes do runtime.
- `runtime/nnlibc2.c`: `fseek` / `ftell` sobre o modelo de arquivo existente.
- `runtime/os_threads.c`: `nn::os::GetCurrentStackInfo` (pilha do JOGO da thread).
- `runtime/sdklift_rt.c`: em `sdk_host_call`, um símbolo que o JOGO define vence
  um handler do host de mesmo nome (como o rtld do console faz com `malloc`,
  `free`, `operator new/delete`).
- `lifter/sdklift_roots.txt` / `sdklift_install.txt`: `cut` de
  `InternalCriticalSectionImplByHorizon::IsLockedByCurrentThread`; raízes novas:
  construtor de `nn::hid::VibrationConverter` e 14 funções de `std::string`
  (libc++) que o jogo importa do sdk — liftadas do sdk do jogador (122 funções
  do sdk no total, antes 96).

### 2026-11-28 — preempção de símbolos no `sdklift`, `memalign`, ajudas de depuração

- `tools/wtbuild/src/sdklift.rs`: `game_defined_names()` lê o `.dynsym` de
  `main.elf`; em `resolve`, uma chamada do sdk pela PLT a um nome que o **main**
  também define vira chamada ao main (`sdk_host_call`), como o rtld faz no
  console. Caso concreto: `operator delete` dentro de `~basic_string`.
  Os arquivos em `testdata/golden/tables/` foram regenerados (`WTBUILD_BLESS=1`).
- `runtime/hostrt.c`: no relatório de violação de acesso, região de memória e
  bloco do heap do host; `WT_CRASH_DUMP` e `WT_TRACE_RET` (só depuração).
- `runtime/stella_imports.c` (próprio): `memalign` pelo alocador do jogo.

### 2026-11-28 — instruções NEON/CRC que faltavam e imports do boot

- Arquivo novo (próprio): `runtime/rt_stella.h`, incluído no fim de `runtime/rt_ext.h`. Helpers de
  `SMAXP/SMINP/UMAXP/UMINP`, `FMAXP/FMINP/FMAXNMP/FMINNMP`, `FCVTN{2}/FCVTL{2}`, comparações com zero,
  `REV32/REV16`, `ADDHN/SUBHN/RADDHN/RSUBHN{2}`, `SRI/SLI`, `CRC32*`.
- `tools/wtbuild/src/lifter/mod.rs`: regras `[stella]` para essas instruções;
  `testdata/golden/lift_words.sha256` regenerado.
- `runtime/os_threads.c`: `TimedAcquireSemaphore`, `GetThreadCoreMask`, `SetThreadNamePointer`.
- `runtime/display.c`: `display_set_vsync_event()` (o evento de vsync do jogo não tinha quem o registrasse).
- `runtime/hostrt.c`: `WT_CRASH_DUMP` aceita endereço absoluto (`@hex:n`).
- `runtime/stella_imports.c` (próprio): API C `nnos*`, `nnsslInitialize`, `GetDisplayVsyncEvent`, `getenv` com
  `WT_GUEST_ENV` (depuração).
- Arquivo novo (próprio): `tests/test_rt_stella.c`.

### 2026-11-28 — suporte ao GC do IL2CPP e imports do laço principal

- `runtime/os_threads.c`: campos da `ThreadType` que o GC do jogo lê (`os_thread_publish`), `SuspendThread`,
  `ResumeThread`, `GetThreadSuspendCount`, `GetThreadContext`, e os pontos seguros `os_gc_enter_host` /
  `os_gc_leave_host` (campos novos em `Obj`).
- `runtime/hostrt.c`: cada handler de import roda entre `os_gc_enter_host` e `os_gc_leave_host`; `call_guest` faz o
  inverso quando chamado de dentro de um handler.
- `runtime/sdklift_rt.c`: o mesmo em `sdk_host_call`.
- `runtime/boot.c`: `os_main_thread_publish()` depois de criar a pilha principal.
- `runtime/stella_imports.c` (próprio): `stat`, `nn::diag::GetBacktrace`, `nn::oe::GetProgramTotalActiveTime`.
- Arquivo novo (próprio): `tools/disasm.py`.

### 2026-11-28 — `setjmp` genérico, entrada, áudio do CRI

- `tools/wtbuild/src/lifter/eh.rs`: `setjmp_stubs()`; uma chamada ao stub da PLT de `setjmp` vira `STELLA_SETJMP(c);`.
- `runtime/rt_stella.h` (próprio): `StellaJmp` e a macro; `runtime/stella_imports.c` (próprio): registros por
  thread, `stella_jmp_landed`, `longjmp`.
- `runtime/game_shim.c`, `runtime/gamedll.c`: dois ponteiros a mais em `GameHost` (as funções de `setjmp`
  atravessam a fronteira game.dll → runtime) e `#include "rt_ext.h"`.
- `runtime/nnhid.c`: `GetNpadStates` (5 estilos) e `GetTouchScreenStates<16>`.
- `runtime/nnaudio.c`: nome da forma com evento de `OpenDefaultAudioOut`; 6 canais concedidos por padrão quando
  pedidos (`WT_AUDIO_CHANNELS=2` volta ao herdado); `GetAudioOutSampleRate`, `GetAudioOutSampleFormat`,
  `GetSampleByteSize`, `GetAudioOutBufferDataSize`, `GetActiveAudioDeviceChannelCountForOutput`;
  `nn::codec::HardwareOpusMultiStreamDecoder` (bloco `[stella]`).
- `runtime/os_threads.c`: `GetThreadNamePointer`.

### 2026-11-28 — texturas e samplers separados (shaders `TEX (b)` / `TXQ (b)`)

- `runtime/mx_translate.c` / `.h`: `last_writer`, `sep_unit` (bloco `[stella]`); `TEX (b)` e `TXQ (b)` passam por
  `op_tex` / `op_txq` com os campos da forma (b); `MxOut.nsep / sep_tex / sep_smp`.
- `runtime/nvn_gl.c`: `n55_sep_bind` (binds separados gravados como `OP_TEXTURES` com o tipo somado ao estágio),
  `S.sep_tex` / `S.sep_smp`, `SepInfo` por estágio, `sep_rebuild` antes de ligar a tabela de handles.
- `runtime/nvn_vk_draw.c`: ignora, por enquanto, os `OP_TEXTURES` de binds separados.
- `runtime/nvn_front.h`: só um comentário.
- Arquivo novo (próprio): `tools/mxdis.py`.

### 2026-11-28 — vídeo VP9 em modo "quadro cru" com saída em textura; nome do executável

- `runtime/nnmovie_mf.c`: bloco `[stella]` (`raw_open`, `raw_decode`, `raw_to_texture`); `Configure` sem Extractor
  abre a libavcodec; buffers de entrada reais; `GetOutputBuffer` escreve na textura quando o formato é 3;
  `movie::Buffer::SetDataAndCapacity / Base / Capacity / Data`, cópia de `MediaData`, `FindRect`,
  `movie::CreateVp9DecoderConfigurationData`.
- `runtime/nvn_gl.c`: `nvn_host_texture_info`, `nvn_host_write_texels` (para o decodificador de vídeo).
- `tools/wtbuild/src/link.rs`, `setup.rs`, `target.rs`: o programa no Windows chama-se `mario-rpg-recomp.exe`
  (constante `WIN_EXE`); `runtime/display.c` e `runtime/nnaudio.c` aceitam os dois nomes para janela visível e som.
- `tools/disasm.py` (próprio): opção `--elf <módulo>`.

### 2026-11-29 — Vulkan (pares separados, quads), rastreio de handle mais geral, launcher

- `runtime/nvn_vk_m4.c`: `VStage.nsep / sep_tex / sep_smp`, os mesmos campos no fim de `StageRec`,
  `MX_VK_VERSION` 24 → 26 (os registros antigos em `cache/vk` deixam de valer).
- `runtime/nvn_vk_draw.c`: `vk_set_unit` (o corpo de `OP_TEXTURES`, agora uma função), `sep_apply`, binds separados
  em `R.sep_tex / R.sep_smp`; quads (`quad_indices`, rótulo `draw_elements`).
- `runtime/mx_translate.c`: `handle_words` (substitui o casamento fixo de `sep_unit`), `TLD (b)`.
- Arquivos novos (próprios): `tools/launcher/` (launcher nativo do Windows, sem relação de código com o launcher do
  Witch-Time), `jogar.bat`; `tools/run.sh` roda com `WT_SHOW=0`.

### 2026-11-29 — save e relógio

- `runtime/nnfs.c`: nomes `nn::fs::Commit(const char *)` e `Commit(const char *const *, int)` (`fs_CommitMany`).
- `runtime/nnmisc.c`: `nn::oe::EnterExitRequestHandlingSection` / `LeaveExitRequestHandlingSection`.
- `runtime/nntime.c`: `nn::time::ToPosixTime` registrado (o handler já existia).
- `runtime/stella_imports.c` (próprio): `std::chrono::system_clock::now`.

### 2026-11-29 — ícones de botão, música e mods

- Arquivos novos (próprios): `runtime/stella_prompts.c`, `runtime/stella_texmod.c`, `runtime/stella_opus.c`,
  `tools/stella_mod.py`, `docs/MODS.md`.
- `runtime/nnfs.c`: `fs_OpenFile` chama `stella_prompts_file` para arquivos do romfs (tabela de textos com as letras
  de botão trocadas).
- `runtime/nnhid.c`: `stella_prompts_tick()` junto de `prompts_tick()`.
- `runtime/nvn_gl.c`: `stella_tex_dump` (`WT_TEXDUMP`), `stella_tex_replace` em `nvn_front_tex_read` (troca de
  textura por hash; `stella_pt_*` marca as texturas de ícone como sujas quando o dispositivo muda),
  `stella_prompts_copy` em `cmd_copy_buf_tex`.
- `runtime/nnpad_sdl.c`: `g_kb_default` e o texto de `[keyboard]` do `controllers.ini` com o esquema do Super Mario
  RPG; `mouse_cam` desligado por padrão. (O autoteste `nnpad_selftest` não foi atualizado.)
- `runtime/nnaudio.c`: `HardwareOpusMultiStreamDecoder` cai para `stella_opus_*` (libavcodec) quando não há libopus.
- `tools/wtbuild/src/link.rs`: os três `.c` novos na lista de fontes.
- `tools/launcher/launcher.c` (próprio): botões "Pasta de mods" e "Controles (.ini)".

### 2026-11-29 — letras de botão pelo TextMeshPro (batalha)

- `tools/wtbuild/src/lifter/eh.rs`: `STELLA_OVERRIDES` (usada quando o alvo não é o Bayonetta 3): chamadas diretas a
  `0x7101a74980` viram `h_stella_tmp_text(c)`; a declaração entra no cabeçalho gerado.
- `runtime/game_shim_eh.c`: `h_stella_tmp_text` e a tabela exportada `game_stella_btn[4]`.
- `tools/wtbuild/src/link.rs`: `game_stella_btn` na lista de exportados do `game.dll`.
- `runtime/stella_prompts.c` (próprio): preenche `game_stella_btn`; saiu a troca dentro do `.tbl`.
- `runtime/nnfs.c`: retirada a chamada a `stella_prompts_file` em `fs_OpenFile`.

### 2026-11-29 — 120 fps

- `runtime/display.c`: o evento de vsync do jogo é sinalizado a cada tick (`frame_rate`), não mais fixo a 60 Hz quando a
  taxa passa de 60; `WT_VSYNC_60=1` mantém o comportamento herdado.
