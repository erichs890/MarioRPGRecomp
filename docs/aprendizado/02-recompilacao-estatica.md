# Capítulo 2 — O que é recompilação estática e por que não é emulação

> Fase 1 do stella-recomp. Baseado na leitura do Witch-Time; o mapa detalhado
> está em [`docs/arquitetura-referencia.md`](../arquitetura-referencia.md).

## 2.1 O problema

O jogo é código de máquina **AArch64** (ARM de 64 bits) feito para um sistema
operacional que só existe no Switch (Horizon) e para uma GPU específica
(Tegra X1, API NVN). Um PC tem CPU **x86-64**, Windows/Linux e Vulkan. Há três
barreiras: a **CPU**, o **sistema** e a **GPU**.

## 2.2 Três jeitos de atravessar a barreira da CPU

```mermaid
flowchart TB
    subgraph A[Interpretador]
      a1[lê 1 instrução ARM] --> a2[decodifica] --> a3[executa em software] --> a1
    end
    subgraph B["Emulador com JIT (Ryujinx, yuzu)"]
      b1[acha bloco ARM ainda não visto] --> b2[traduz para x86 EM TEMPO DE EXECUÇÃO] --> b3[executa e guarda em cache]
    end
    subgraph C[Recompilação estática]
      c1[ANTES de rodar: traduz TODO o código ARM para C] --> c2[clang compila para x86] --> c3[executável nativo]
    end
```

| | Interpretador | JIT | Recompilação estática |
|---|---|---|---|
| Quando traduz | toda vez | na 1ª execução de cada bloco | uma vez, antes de rodar |
| Otimizador | nenhum | rápido e simples | o `clang -O2` completo |
| Código auto-modificável | funciona | funciona | **não funciona** |
| Precisa achar todo o código antes? | não | não | **sim** |
| Emula o hardware/kernel? | sim | sim (LLE/HLE) | não: reimplementa só o que o jogo chama |
| Resultado | um emulador | um emulador | um *port* daquele jogo |

A recompilação estática troca generalidade por desempenho e integração: o
resultado só serve para **uma build de um jogo**, mas roda como programa nativo,
pode ser depurado com ferramentas normais e modificado (resolução, framerate).

## 2.3 Como uma instrução vira C

O estado da CPU vira uma `struct`, e cada função do jogo vira uma função C que
recebe um ponteiro para ela:

```c
typedef struct {
    uint64_t x[32];        // registradores gerais (x[31] = SP)
    V128     v[32];        // registradores NEON/ponto flutuante
    uint32_t N, Z, C, V;   // flags de condição
    uint64_t tpidr;        // ponteiro de TLS da thread
} Ctx;
```

Um trecho de AArch64 e a tradução (esquemática, no estilo do lifter):

```
add  x0, x1, x2        →  c->x[0] = c->x[1] + c->x[2];
ldr  w3, [x0, #8]      →  c->x[3] = rd32(c->x[0] + 8);
cmp  w3, #0            →  adds32(c, (uint32_t)c->x[3], ~0u, 1);   // atualiza N Z C V
b.eq L_7100001230      →  if (c->Z) goto L_7100001230;
bl   0x7100045678      →  f_7100045678(c);
blr  x8                →  call_indirect(c, c->x[8]);
ret                    →  return;
```

Três ideias sustentam isso:

1. **Uma instrução, uma linha.** O lifter não tenta "entender" o programa; a
   inteligência fica com o otimizador do clang, que elimina flags não usadas,
   junta operações etc.
2. **A memória do jogo fica no endereço original.** O runtime reserva a região
   `0x71_0000_0000` e carrega a imagem lá. Um ponteiro do jogo é um ponteiro
   válido do processo, então `rd32(a)` é só ler `a`. (Um emulador costuma
   precisar traduzir cada endereço.)
3. **Chamadas indiretas passam por uma tabela** `endereço ARM → função C`.
   Ponteiros de função dentro dos dados do jogo continuam sendo endereços ARM;
   quem os chama consulta a tabela.

## 2.4 As partes difíceis

- **Achar todas as funções.** Código e dados se misturam; um endereço carregado
  com `adr` pode ser função ou base de *jump table*. O Witch-Time usa a
  `.eh_frame` (toda FDE é uma função) e heurísticas. Nós teremos uma fonte a
  mais: os metadados do IL2CPP.
- **`switch` compilado** (jump tables): `adr` + `ldrb` + `add` + `br`. Se o
  lifter errar, corta uma função ao meio. Três bugs de boot do Witch-Time
  vieram daqui.
- **Exceções C++.** O `throw` precisa desenrolar a pilha *do jogo* e pular para
  um *landing pad* no meio de uma função já traduzida. Solução: funções com
  pads ganham um parâmetro "retomar em qual pad".
- **Atômicos.** `LDXR/STXR` (load/store exclusivo) não existem em x86; viram
  compare-and-swap.
- **TLS.** `mrs x0, tpidr_el0` devolve o bloco da thread; o runtime precisa
  montar esse bloco para cada thread, com a imagem inicial (`.tdata`).

## 2.5 A barreira do sistema: HLE

O `main` não fala com o kernel; ele chama funções do `sdk` (`nn::fs::OpenFile`,
`nn::os::CreateThread`...). Em vez de traduzir e rodar o SDK inteiro (que
precisaria de um kernel Horizon por baixo), o runtime **reimplementa cada
função importada** em C, direto sobre o sistema hospedeiro. Isso é **HLE**
(*high-level emulation*):

```mermaid
flowchart LR
    J["jogo traduzido<br/>f_71...(Ctx*)"] -->|host_import| H["handler C<br/>fs_OpenFile(Ctx*)"]
    H --> W[Windows / Linux<br/>fopen, threads, SDL3]
```

O handler lê os argumentos de `c->x[0..7]` (convenção de chamada do ARM) e
escreve o retorno em `c->x[0]`.

Um truque elegante do Witch-Time: para funções **puras** do SDK (conversão
UTF-8/16, `div`, cálculo de tamanho de textura da NVN), em vez de reimplementar
à mão, ele **lifta essas funções do `sdk` do próprio jogador** — o mesmo lifter,
aplicado a outro módulo. Menos código escrito, comportamento idêntico.

## 2.6 A barreira da GPU

O jogo desenha com **NVN** e traz shaders já compilados para a GPU Maxwell.
O runtime implementa as ~530 funções NVN gravando comandos e reexecutando-os em
**Vulkan**, e traduz o código de máquina dos shaders para GLSL → SPIR-V. É o
assunto do capítulo 6.

## 2.7 Por que isso "não é emulação"

- Não há um laço buscar-decodificar-executar em tempo de execução: o código
  ARM não existe mais no executável final.
- Não há modelo do hardware (CPU, MMU, kernel, serviços IPC): só as funções que
  este jogo chama, com a semântica que ele espera.
- O resultado não roda outros jogos.

E o que continua igual a um emulador: **precisa do jogo original**. Nada do
jogo é distribuído; a tradução acontece no PC do usuário, a partir do dump dele.

## 2.8 O pipeline que vamos seguir

`verify → convert → tables → lift → compile → link`

Já temos as duas primeiras (capítulo 1). As próximas fases preparam o terreno:
Fase 2 mede a fronteira com o SDK; Fase 3 recupera os nomes via IL2CPP; Fase 4
roda o lifter.

### Exercícios

1. Traduza à mão para C (no estilo acima): `sub x0, x0, #1; cbnz x0, loop`.
2. Por que código auto-modificável quebra a recompilação estática, mas não o JIT?
3. O jogo guarda um ponteiro de função num campo de objeto e o chama com
   `blr`. Que estrutura de dados o runtime precisa para isso funcionar? Qual o
   custo por chamada?
4. Por que o truque "memória no endereço original" exige um host de 64 bits?
