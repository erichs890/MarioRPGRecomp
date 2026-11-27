# Capítulo 1 — Anatomia de um executável de Switch (NSO, NPDM, exefs/romfs)

> Fase 0 do stella-recomp. Ferramenta usada: [`tools/nso.py`](../../tools/nso.py)
> e [`tools/stella.py`](../../tools/stella.py), escritos para este capítulo.

## 1.1 De onde vem o que temos em mãos

Um jogo de Switch é distribuído num contêiner (cartucho/XCI ou NSP) cheio de
**NCAs** criptografados. Extrair esses NCAs exige as chaves do console e **não**
faz parte deste projeto: partimos do resultado já extraído pelo usuário, que tem
duas partes:

```mermaid
flowchart LR
    NCA["NCA de programa<br/>(criptografado)"] -->|extração feita pelo usuário| EXEFS["exefs/<br/>código"]
    NCA --> ROMFS["romfs/<br/>dados"]
    EXEFS --> M[main]
    EXEFS --> S[sdk]
    EXEFS --> SS[subsdk0]
    EXEFS --> R[rtld]
    EXEFS --> N[main.npdm]
    ROMFS --> D["Data/ (Unity)"]
```

- **exefs** ("executable filesystem"): os binários e o descritor do processo.
- **romfs** ("read-only filesystem"): tudo que o jogo lê em tempo de execução
  (no nosso caso, a pasta `Data/` de um player Unity).

No nosso dump eles estão em `0100BC0018138000/`, que é o **Program ID** (Title ID)
do jogo. O mesmo número aparece dentro do `main.npdm`, o que confirma a origem.

## 1.2 Os quatro NSOs e quem carrega quem

Cada arquivo sem extensão em `exefs/` (menos o `.npdm`) é um **NSO** — o
equivalente a um `.so` do Linux, num formato próprio da Nintendo. Quando o
Switch inicia o jogo, o kernel carrega todos eles no mesmo espaço de endereços,
um depois do outro, e começa a executar o `rtld`:

| Arquivo   | Nome do módulo | Papel                                                             |
|-----------|----------------|-------------------------------------------------------------------|
| `rtld`    | `nnrtld`       | *Runtime linker*: resolve os símbolos entre os módulos e chama o `main`. |
| `main`    | `SwitchPlayer` | O jogo: player Unity + código C# convertido em C++ pelo IL2CPP + CRI.     |
| `subsdk0` | `multimedia`   | Biblioteca de vídeo da Nintendo (`nn::movie`, "NintendoSDK_movie").       |
| `sdk`     | `nnSdk`        | O SDK do sistema (NintendoSDK 14.3.1): `nn::os`, `nn::fs`, `nn::hid`, NVN... |

Isso é **ligação dinâmica**: o `main` não contém o código de `nn::fs::OpenFile`;
ele tem um *import* com esse nome, que o `rtld` resolve apontando para dentro do
`sdk`. Para nós isso é ótimo — a lista de imports `main → sdk` é exatamente a
"fronteira" que o runtime no PC precisa reimplementar (o assunto da Fase 2).

Um detalhe interessante que o inventário revelou: o `main` guarda, no início do
segmento `ro`, o caminho do arquivo `.nss` no servidor de build do estúdio
(um caminho de Jenkins terminando em `SwitchPlayer.nss`, dentro de
`SwitchIL2CPPCache`). Isso confirma, sem precisar de disassembler, que é um
player Unity compilado com IL2CPP.

## 1.3 Dentro de um NSO

Um NSO tem um cabeçalho de 0x100 bytes seguido de três **segmentos**:

```mermaid
flowchart TB
    H["Cabeçalho 0x100<br/>magic NSO0, flags, offsets,<br/>build ID, hashes SHA-256"]
    T[".text — código (r-x)"]
    RO[".ro — constantes, strings, .dynsym/.dynstr (r--)"]
    DA[".data — variáveis inicializadas (rw-)"]
    B[".bss — zerada, não ocupa espaço no arquivo"]
    H --> T --> RO --> DA --> B
```

Para cada segmento o cabeçalho diz: onde ele está no arquivo, em que offset ele
fica na memória, o tamanho descomprimido, o tamanho comprimido, e o **SHA-256
do conteúdo descomprimido**. As flags dizem se cada segmento está comprimido.

**Importante: NSO não é criptografado.** Os segmentos só estão comprimidos com
**LZ4** no formato "block". O [`nso.py`](../../tools/nso.py) traz um
descompressor de ~40 linhas em Python puro. Como o cabeçalho guarda o SHA-256
esperado, conseguimos *provar* que a descompressão está certa:

```
main     hashes ok: {'text': True, 'ro': True, 'data': True}
sdk      hashes ok: {'text': True, 'ro': True, 'data': True}
subsdk0  hashes ok: {'text': True, 'ro': True, 'data': True}
rtld     hashes ok: {'text': True, 'ro': True, 'data': True}
```

### Como o LZ4 funciona (em uma página)

O LZ4 troca repetições por referências para trás. O fluxo comprimido é uma
sequência de blocos assim:

```
[token][literais...][offset 2 bytes][extensão do match]
  │ └ 4 bits: tamanho do match - 4
  └── 4 bits: quantos literais
```

Para descomprimir: copie os literais, depois copie `match_len` bytes começando
`offset` bytes atrás no que você já escreveu. Se o offset for menor que o
tamanho, a cópia se sobrepõe a si mesma (é assim que `AAAAAAAA` vira "um A,
copie 7 de 1 byte atrás").

### Os números do nosso `main`

| Segmento | Endereço (relativo) | Tamanho     |
|----------|---------------------|-------------|
| text     | `0x0000000`         | ~35,1 MiB   |
| ro       | `0x2324000`         | ~14,6 MiB   |
| data     | `0x31c7000`         | ~8,8 MiB    |
| bss      | após data           | ~19,1 MiB   |

São ~35 MiB de código AArch64 — tudo isso o lifter vai ter que traduzir para C.
Para comparação, o `sdk` tem ~6 MiB de `.text`.

## 1.4 O build ID e por que travamos uma versão

O campo `module_id` do cabeçalho (0x20 bytes) contém o **GNU build-id** que o
linker gerou: um hash do binário. O do nosso `main` é
`97f9664cfb2721546954cdeb3b303a4c`. Patches de emuladores, mods e — no nosso
caso — tabelas de endereços do recompilador são todos indexados por ele.

Uma recompilação estática depende de **endereços exatos**: "a função em
`0x1234560` é o loop principal". Se o jogo receber um update, todos os
endereços mudam. Por isso o pipeline começa com `verify`, que recusa qualquer
dump diferente do registrado em [`config/target.toml`](../../config/target.toml).

A build escolhida é a **1.0.1**. Como sabemos? A Unity serializa
`PlayerSettings.bundleVersion` dentro de `romfs/Data/globalgamemanagers`, e lá
está a string `1.0.1`. Isso é uma **heurística** (achamos a string pelo formato,
não por um parser completo de assets); deve ser confirmada depois com uma
ferramenta como UnityPy.

## 1.5 O NPDM: o "contrato" do processo

`main.npdm` (magic `META`) descreve o processo para o kernel:

- **Program ID** `0100bc0018138000` e se é 64-bit (sim).
- **Thread principal**: prioridade 44, núcleo 0, pilha de 1 MiB.
- **ACI0/ACID**: quais *syscalls* (SVCs) e quais serviços do sistema o jogo tem
  permissão de usar.

Para o runtime no PC, o tamanho de pilha e a prioridade da thread principal são
informações úteis; a lista de serviços permitidos é um bom "mapa" do que o jogo
pode pedir ao sistema.

## 1.6 O romfs de um jogo Unity

`romfs/Data/` é a pasta de dados padrão de um player Unity:

| Caminho                                 | O que é                                                |
|-----------------------------------------|--------------------------------------------------------|
| `globalgamemanagers`, `level0`, ...     | Cenas e configurações serializadas da Unity            |
| `Managed/Metadata/global-metadata.dat`  | Metadados IL2CPP (versão 29): nomes de classes/métodos |
| `ScriptingAssemblies.json`              | Lista das DLLs C# que viraram C++                      |
| `boot.config`                           | Opções de boot do player                               |
| `StreamingAssets/sound/Switch/*.acb/awb`| Bancos de áudio CRI ADX2                               |
| `StreamingAssets/movies/*.usm`          | Vídeos CRI Sofdec                                      |

São 1934 arquivos, ~6,4 GiB. O `global-metadata.dat` será a estrela da Fase 3:
é dele que vamos recuperar os nomes de quase todas as funções do jogo.

Observação para a Fase 7: o jogo traz vídeos **USM** (formato da CRI), mas
também carrega o módulo `multimedia` da Nintendo. Ainda não sabemos qual dos
dois decodifica os vídeos — fica registrado como pergunta aberta.

## 1.7 De NSO para ELF (`convert`)

Ghidra, Rizin, objdump e o nosso futuro lifter entendem **ELF**, não NSO. O
[`nso2elf.py`](../../tools/nso2elf.py) reempacota os mesmos bytes num ELF64
AArch64 — o código não muda, só os cabeçalhos.

A peça-chave é o **MOD0**. Os primeiros 8 bytes do `.text` de todo módulo são
uma instrução e um `u32` com o offset de um pequeno cabeçalho `MOD0`, que por
sua vez aponta para a tabela `.dynamic`, os limites do `.bss` e o
`.eh_frame_hdr`. É por aí que o `rtld` do console se orienta, e nós também:

```mermaid
flowchart LR
    T0["text+4: offset"] --> MOD0
    MOD0 --> DYN[".dynamic"]
    MOD0 --> BSS["bss início/fim"]
    MOD0 --> EH[".eh_frame_hdr<br/>(unwinding de exceções)"]
    DYN --> SYM[".dynsym / .dynstr<br/>imports e exports"]
    DYN --> REL[".rela.dyn / .rela.plt<br/>relocações"]
    DYN --> INIT[".init_array<br/>construtores globais"]
```

A `.dynamic` é uma lista de pares (tag, valor): `DT_SYMTAB` diz onde está a
tabela de símbolos, `DT_RELA` onde estão as relocações, e assim por diante.
Um detalhe curioso: ela não diz *quantos* símbolos existem — isso se deduz da
tabela de hash (`DT_HASH`/`DT_GNU_HASH`).

Resultado em `analysis/elf/` (fora do git):

| Módulo    | Símbolos | Imports | Exports | Relocações |
|-----------|----------|---------|---------|------------|
| `main`    | 1039     | 987     | 51      | 248 216    |
| `sdk`     | 27 408   | 13      | 27 394  | 34 272     |
| `subsdk0` | 11 547   | 660     | 10 886  | 19 189     |
| `rtld`    | 20       | 19      | 0       | 39         |

Leituras importantes dessa tabela:

- O `main` **exporta só 51 símbolos** (entre eles `nnMain`, em `0x62df30`, e
  `malloc`/`free`/`operator new`, que o SDK chama de volta). Os ~35 MiB de
  código restantes não têm nome nenhum no binário — por isso os metadados
  IL2CPP (Fase 3) são tão valiosos.
- O `main` **importa 987 símbolos**: 950 resolvem no `sdk`, 31 no `subsdk0`.
  Os 6 restantes (`__rel_dyn_start`, `nnProfilerInitialize`, ...) não existem
  em módulo nenhum; a hipótese é que sejam símbolos *weak* (opcionais).
- Essa lista de 987 nomes **é** a superfície de HLE. Por namespace: `nn::hid`
  122, `nn::os` 100, `nn::friends` 57, `nn::audio` 51, `nn::fs` 43, `nn::ec`
  39, `nn::account` 26, `nn::socket` 25, e ~245 funções C (libc).
- As 248 mil relocações do `main` são quase todas `R_AARCH64_RELATIVE`:
  ponteiros dentro de `.data` (vtables, tabelas do IL2CPP) que precisam ser
  somados ao endereço base. O recompilador terá que tratá-las.

### Como sabemos que a conversão está certa?

[`tests/test_convert.py`](../../tests/test_convert.py) relê cada ELF com um
leitor **independente** do conversor e confere: bytes dos segmentos idênticos
aos do NSO, seções dentro da imagem, todo símbolo com nome válido, toda
relocação apontando para dentro do módulo, e `nnMain` dentro do `.text`.
Falta ainda a validação por uma ferramenta externa (Ghidra/readelf).

## 1.8 Resumo

- Um jogo de Switch extraído = `exefs` (código) + `romfs` (dados).
- O código vem em **NSOs**: cabeçalho + segmentos text/ro/data comprimidos em
  LZ4, **sem criptografia**, com SHA-256 que permite validar a descompressão.
- `rtld` liga dinamicamente `main` ↔ `sdk` ↔ `subsdk0`; os imports do `main`
  definem o que o runtime precisa emular.
- O **build ID** identifica a build; travamos a 1.0.1 para que todos os
  endereços do projeto façam sentido.

### Exercícios

1. Rode `python tools/stella.py verify`. Edite um byte de uma *cópia* do
   `boot.config` e rode com `--dump` apontando para a cópia. O que acontece?
2. No `nso.py`, por que a cópia do match precisa ser byte a byte quando
   `offset < match_len`? Construa um exemplo à mão.
3. O `.bss` do `main` tem ~19 MiB e não ocupa espaço no arquivo. Quem garante
   que essa memória começa zerada?
