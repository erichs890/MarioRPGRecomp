# Mods e patches — como instalar e como criar

Este guia cobre o que o Forest Maze (stella-recomp) aceita hoje: **traduções**, **troca de texturas**
(roupas, interface, ícones), **troca de arquivos do jogo** (modelos, sons, tabelas) e **patches de código**.

Regra de ouro: **o dump nunca é alterado**. Um mod é uma pasta à parte; o runtime a "empilha" por cima do
jogo quando ele abre os arquivos. Apagou a pasta, o jogo volta ao original.

```mermaid
flowchart LR
    J[Jogo pede um arquivo<br/>rom:/Data/...] --> M{Existe em<br/>mods/*/romfs/ ?}
    M -- sim --> A[Arquivo do mod]
    M -- não --> D[Arquivo do dump]
    T[Renderizador vai ler<br/>uma textura] --> H{Hash está em<br/>mods/*/textures/ ?}
    H -- sim --> P[PNG do mod]
    H -- não --> O[Textura do jogo]
```

## Instalar um mod

1. Abra a pasta `mods/` na raiz do projeto (no launcher: botão **Pasta de mods**; ela é criada se não existir).
2. Copie a pasta do mod para dentro dela. Deve ficar assim:

   ```
   mods/
     nome-do-mod/
       romfs/...        (arquivos que substituem os do jogo)
       textures/*.png   (texturas trocadas por hash)
   ```

3. Abra o jogo. Não precisa reconstruir nada: os mods de `romfs/` e `textures/` são lidos a cada início.

Desinstalar: apague a pasta do mod. Desligar sem apagar (só a parte `romfs/`): em `config/mods.ini`,

```ini
[mods]
nome-do-mod = off
```

Dois mods que trocam a mesma coisa: vence o de nome que vem **depois** em ordem alfabética (prefixe com
`zz-` o que deve ganhar). `WT_MODS=none` desliga todos; `WT_MODS=<pasta>` usa outra pasta.

O log (`build/jogar.log`) diz o que foi usado: linhas `romfs mods:` e `mods de textura:`.

## Criar uma tradução

Os textos ficam em `Data/StreamingAssets/data_tbl/lang/` do romfs, em dois arquivos por idioma:
`menu_text_<idioma>.tbl` (menus, nomes de itens, monstros, lugares) e `message_<idioma>.tbl` (falas).
A ferramenta `tools/stella_mod.py` converte para um JSON editável e de volta:

```
python tools/stella_mod.py idiomas
python tools/stella_mod.py textos-exportar eng_us traducao.json
   ... edite o campo "texto" de cada entrada ...
python tools/stella_mod.py textos-importar traducao.json minha-traducao
```

O último comando cria `mods/minha-traducao/romfs/Data/StreamingAssets/data_tbl/lang/*.tbl` só com o que
você mudou. Cuidados:

- Não mexa em `id`, `arquivo` e `original`: é por eles que a ferramenta acha o texto no jogo.
- Nas falas há códigos de controle: `\u001b` (ESC) seguido de uma letra (cor, pausa, ícone de botão), e
  marcadores como `{TARGET}` e `{I_NAME}`. Mantenha-os na tradução, na posição que fizer sentido.
- `\n` é quebra de linha. As caixas de fala têm largura fixa: confira no jogo se o texto cabe.
- Acentos do português (á é í ó ú â ê ô ã õ ç) aparecem certos — conferido na tela com um mod de teste.
- O jogo não tem português: a tradução entra **no lugar** de um idioma existente (em geral `eng_us`). O
  idioma é o do Windows; para forçar, `language = en-US` em `config/graphics.ini` (ou `WT_LANGUAGE`).
- O JSON exportado contém texto do jogo: **não publique o JSON**. Publique a pasta do mod.

Como funciona por dentro (para quem está estudando): cada texto do `.tbl` é um registro do BinaryFormatter
do .NET — `06`, id do objeto (4 bytes), tamanho, texto em UTF-8. Como o tamanho vai junto e o formato não
guarda deslocamentos, trocar um texto é reescrever só aquele registro. Veja `tools/stella_mod.py`.

## Trocar texturas (roupas, interface)

1. **Despeje** as texturas enquanto joga a cena que interessa:

   ```
   set WT_TEXDUMP=C:\caminho\despejo
   jogar.bat
   ```

   Cada textura enviada à placa de vídeo vira `<hash>_<largura>x<altura>_f<formato>.png`.
2. Ache a imagem, edite num editor (GIMP, Krita, Photoshop...) e salve como PNG de 8 bits por canal.
3. Copie para `mods/<seu-mod>/textures/` **mantendo os 16 dígitos do hash no começo do nome**.

Regras:

- **Mesmo tamanho** da original (a textura na GPU já existe com esse tamanho). Tamanho diferente é
  recusado, com aviso no log.
- A imagem do despejo sai **de cabeça para baixo** (a Unity guarda as linhas de baixo para cima). Edite
  assim mesmo, sem desvirar.
- Vale no renderizador **Vulkan** (o padrão). No OpenGL herdado a troca ainda não foi ligada.
- Formatos aceitos na troca: os ASTC (quase tudo no jogo), RGBA8, BC3 e BC7. Os demais ficam como estão,
  com aviso no log.

Como funciona: o hash é o FNV-1a de 64 bits dos bytes do nível 0 da textura como estão na memória do jogo
(`runtime/stella_texmod.c`). Os níveis menores (mipmaps) são gerados da sua imagem.

## Trocar modelos e outros arquivos

Modelos, animações e a maior parte da arte ficam nos pacotes da Unity em
`Data/StreamingAssets/aa/Switch/` (por exemplo `d_assets_/*.bundle`). Um mod pode trazer um pacote
inteiro refeito, no mesmo caminho:

```
mods/meu-modelo/romfs/Data/StreamingAssets/aa/Switch/d_assets_/<nome>.bundle
```

O pacote precisa ser refeito com ferramentas da Unity (UABEA, AssetStudio + Unity na mesma versão do jogo).
**Hipótese ainda não testada aqui**: o catálogo dos Addressables (`aa/catalog.json`) pode guardar um CRC de
cada pacote e recusar um pacote alterado; se isso acontecer, o mod precisa trazer também o `catalog.json`
com o CRC daquele pacote zerado. Para trocar só a "pele" de um personagem, o caminho das texturas (acima)
é muito mais simples e já funciona.

Sons e vídeos seguem a mesma ideia (arquivos `.acb/.awb` e `.usm` no romfs).

## Patches de código

Arquivos `.pchtxt` e `.ips` (o formato dos emuladores) em `mods/<mod>/exefs/` são aplicados pelo passo
`mods` do pipeline, **antes** de traduzir o código. Por isso exigem reconstruir (`Construir` no launcher).
O patch tem de ser para a build travada (1.0.1, build ID `97f9664c...`).

## Ícones de botão (não precisam de mod)

O runtime troca sozinho os ícones conforme o que você usa — teclado mostra a tecla, Xbox inverte A↔B e X↔Y,
PlayStation mostra △ ○ × □ (nos textos, Δ no lugar de △: a fonte do jogo não tem o triângulo). Para fixar um: em `config/controllers.ini`,
`button_prompts = auto | switch | playstation | xbox | keyboard`. Detalhes em `runtime/stella_prompts.c`.
