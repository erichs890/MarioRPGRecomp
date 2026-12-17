# Forest Maze

Recompilação estática de *Super Mario RPG* (Nintendo Switch, 2023) para PC com Windows x86-64. O código do jogo é
traduzido para o processador do PC e roda como programa nativo, sem emulador.

É um projeto acadêmico e didático: além de fazer o jogo rodar, ele documenta cada etapa para quem quer aprender
como uma recompilação funciona.

> **Este repositório não contém o jogo.** Não há aqui código, imagens, sons, chaves ou SDK da Nintendo, nem nada
> derivado deles. Você precisa da sua própria cópia do jogo, já extraída. Tudo o que é gerado a partir dela fica em
> pastas ignoradas pelo git.

## O que já funciona

- O jogo abre, passa pelo título, anda pelo mapa, entra em batalha e salva.
- Som e música.
- Teclado e controles (Xbox, PlayStation e outros reconhecidos pelo SDL3), com os ícones de botão na tela
  acompanhando o dispositivo em uso.
- 120 quadros por segundo e resolução interna de até 4K.
- Mods sem alterar o jogo: traduções, troca de texturas e troca de arquivos. Veja [`docs/MODS.md`](docs/MODS.md).

O que falta e o que ainda não foi conferido está em [`docs/STATUS.md`](docs/STATUS.md). O projeto está em
desenvolvimento: espere defeitos.

## O que você precisa

**Do jogo** (da sua própria cópia, versão **1.0.1**):

| Pasta | Conteúdo |
|---|---|
| `exefs` | `main`, `main.npdm`, `rtld`, `sdk`, `subsdk0` |
| `romfs` | a pasta `Data` |

Os arquivos precisam estar extraídos. O projeto não descriptografa nada e recusa qualquer versão diferente da 1.0.1
(`main` com build ID `97f9664cfb2721546954cdeb3b303a4c`).

**No PC:**

- Windows 10 ou 11 de 64 bits e uma placa de vídeo com Vulkan.
- [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw) (o compilador): `winget install MartinStorsjo.LLVM-MinGW.UCRT`
- [Rust](https://rustup.rs) (para a ferramenta de build).
- Python 3 (para as ferramentas de verificação e de mods).
- SDL3, FFmpeg, Vulkan-Headers e glslang em `%USERPROFILE%\.stella-deps`. A seção "Ambiente" de
  [`docs/STATUS.md`](docs/STATUS.md) lista as versões e a disposição das pastas.

## Como usar

1. Abra `mario-rpg-launcher.exe` na raiz do projeto. Se ele ainda não existe, compile com
   `bash tools/launcher/build.sh`.
2. **Passo 1 — Seus arquivos do jogo:** aponte a pasta `exefs` e a pasta `romfs`. O launcher confere cada arquivo
   e avisa se a versão não for a certa.
3. **Passo 2 — Construir:** traduz e compila o código do jogo. Leva de 10 a 15 minutos na primeira vez; depois só
   refaz o que mudou.
4. **Passo 3 — Jogar:** escolha quadros por segundo, resolução e renderizador, e clique em Jogar.

### Teclado padrão

| Tecla | Botão |
|---|---|
| Setas | analógico esquerdo |
| I J K L | direcional |
| Z X C V | A B X Y |
| Q E | L R |
| A S | ZL ZR |
| Enter / Backspace | + / − |
| F1 | menu de opções do runtime |

As teclas e os controles ficam em `config/controllers.ini`; as opções de vídeo, em `config/graphics.ini`. Os dois
são criados na primeira vez que o jogo abre.

### Pela linha de comando

```powershell
python tools/stella.py verify
```

```powershell
cargo build --release --manifest-path tools/wtbuild/Cargo.toml
```

```powershell
tools\wtbuild\target\release\wtbuild.exe setup --dump <pasta com exefs e romfs>
```

```powershell
.\jogar.bat
```

## Como funciona

```mermaid
flowchart LR
    D[Seu dump<br/>exefs + romfs] --> V[Verificar<br/>a versão]
    V --> L[Traduzir<br/>ARM64 para C]
    L --> C[Compilar<br/>para x86-64]
    C --> G[game.dll]
    G --> R[Runtime<br/>sistema, vídeo, som, controles]
    R --> J[Jogo na janela]
```

O executável do Switch é código ARM64. O *lifter* lê esse código e escreve, para cada função do jogo, uma função
em C que faz a mesma coisa; um compilador comum transforma o resultado em código do PC. O que o jogo pedia ao
console (arquivos, vídeo, som, controles) é atendido pelo *runtime*, que traduz esses pedidos para o Windows, o
Vulkan e o SDL3.

## Documentação

- [`docs/STATUS.md`](docs/STATUS.md): onde o projeto está, o que foi medido e os próximos passos.
- [`docs/aprendizado/`](docs/aprendizado/): capítulos didáticos, um por fase.
- [`docs/MODS.md`](docs/MODS.md): como instalar e criar mods e traduções.

## Licença

GPL-3.0. O projeto inclui código de terceiros sob a mesma licença; os créditos e avisos estão em
[`NOTICE.md`](NOTICE.md) e nos cabeçalhos dos arquivos.

*Super Mario RPG* é marca da Nintendo. Este projeto não é afiliado à Nintendo nem endossado por ela.
