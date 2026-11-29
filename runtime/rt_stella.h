/* rt_stella.h — helpers de instruções AArch64 que o lifter herdado não traduzia e que o Super Mario RPG usa.
 *
 * Arquivo próprio do stella-recomp (GPL-3.0). Incluído no fim de rt_ext.h, portanto depois de runtime.h e neon.h.
 * Mesmo estilo de neon.h: elemento por elemento, correção antes de velocidade. O clang -O2 vetoriza o que der.
 *
 * Convenções (iguais às dos outros helpers):
 *   V128        registrador NEON de 128 bits visto como b[16], h[8], w[4], d[2], f[4], df[2]
 *   es          tamanho do elemento: 0 = 8 bits, 1 = 16, 2 = 32, 3 = 64
 *   count       quantos elementos a instrução processa (o resto do registrador de destino é zerado)
 *   q           0 = usa a metade baixa (64 bits), 1 = registrador inteiro; nas formas "2" (FCVTN2, ADDHN2), q = 1
 *               significa "escreve na metade alta e preserva a baixa"
 * Cada helper copia as entradas antes de escrever: o destino pode ser o mesmo registrador de uma das fontes.
 *
 * Referência: Arm Architecture Reference Manual for A-profile (DDI 0487), capítulo C7 (pseudocódigo de cada instrução).
 */
#ifndef RECOMP_RT_STELLA_H
#define RECOMP_RT_STELLA_H

/* SMAXP / UMAXP / SMINP / UMINP: máximo ou mínimo de cada PAR de elementos vizinhos. A metade baixa do resultado
 * vem dos pares de n, a alta dos pares de m (mesmo desenho do ADDP). u = sem sinal, is_min = mínimo. */
static inline void v_maxminp(V128 *d, const V128 *pn, const V128 *pm, int es, int q, int u, int is_min) {
    V128 n = *pn, m = *pm, r; vzero(&r);
    int half = (q ? 16 : 8) >> es >> 1;
    for (int i = 0; i < 2 * half; i++) {
        const V128 *src = i < half ? &n : &m;
        int k = i < half ? i : i - half;
        uint64_t x = vget(src, es, 2 * k), y = vget(src, es, 2 * k + 1);
        int x_bigger = u ? x > y : vsext(x, es) > vsext(y, es);
        vset(&r, es, i, (x_bigger != (is_min != 0)) ? x : y);     /* máximo: fica o maior; mínimo: o menor */
    }
    *d = r;
}

/* FMAXP / FMINP / FMAXNMP / FMINNMP (vetor): o mesmo, em ponto flutuante. count = nº de elementos do resultado.
 * As regras de NaN e de +0/-0 do Arm estão em fp_maxmin32/64 (fpexact.h); nm = variante "NM" (prefere o número). */
static inline void v_fmaxminp(V128 *d, const V128 *pn, const V128 *pm, int dbl, int count, int is_min, int nm) {
    V128 n = *pn, m = *pm, r; vzero(&r);
    int half = count / 2;
    for (int i = 0; i < count; i++) {
        const V128 *src = i < half ? &n : &m;
        int k = i < half ? i : i - half;
        if (dbl) r.df[i] = fp_maxmin64(src->df[2 * k], src->df[2 * k + 1], is_min, nm);
        else r.f[i] = fp_maxmin32(src->f[2 * k], src->f[2 * k + 1], is_min, nm);
    }
    *d = r;
}

/* FCVTN / FCVTN2: estreita ponto flutuante. dbl = 0: 4 x float -> 4 x half (16 bits); dbl = 1: 2 x double -> 2 x float.
 * q = 0 escreve a metade baixa e zera a alta; q = 1 (FCVTN2) escreve a alta e preserva a baixa. */
static inline void v_fcvtn(V128 *d, const V128 *pn, int dbl, int q) {
    V128 n = *pn, r = *d;
    if (!q) r.d[1] = 0;
    if (dbl) for (int i = 0; i < 2; i++) r.f[i + 2 * q] = (float)n.df[i];
    else     for (int i = 0; i < 4; i++) r.h[i + 4 * q] = f32_to_half(n.f[i]);
    *d = r;
}

/* FCVTL / FCVTL2: alarga. dbl = 0: 4 x half -> 4 x float; dbl = 1: 2 x float -> 2 x double. q = 1 lê a metade alta. */
static inline void v_fcvtl(V128 *d, const V128 *pn, int dbl, int q) {
    V128 n = *pn, r;
    if (dbl) for (int i = 0; i < 2; i++) r.df[i] = (double)n.f[i + 2 * q];
    else     for (int i = 0; i < 4; i++) r.f[i] = half_to_f32(n.h[i + 4 * q]);
    *d = r;
}

/* CMGT / CMGE / CMLE / CMLT contra zero (inteiros COM sinal): cada elemento vira tudo-1 ou tudo-0. */
enum { C0_GT, C0_GE, C0_LE, C0_LT };
static inline void v_cmp0(V128 *d, const V128 *pn, int kind, int es, int count) {
    V128 n = *pn, r; vzero(&r);
    for (int i = 0; i < count; i++) {
        int64_t x = vsext(vget(&n, es, i), es);
        int t = kind == C0_GT ? x > 0 : kind == C0_GE ? x >= 0 : kind == C0_LE ? x <= 0 : x < 0;
        vset(&r, es, i, t ? ~0ull : 0);
    }
    *d = r;
}

/* REV16 / REV32: inverte a ordem dos elementos dentro de cada grupo de `group` elementos
 * (REV32 de bytes: es = 0, group = 4; REV32 de halfwords: es = 1, group = 2; REV16: es = 0, group = 2). */
static inline void v_rev(V128 *d, const V128 *pn, int es, int count, int group) {
    V128 n = *pn, r; vzero(&r);
    for (int i = 0; i < count; i++) vset(&r, es, (i / group) * group + (group - 1 - i % group), vget(&n, es, i));
    *d = r;
}

/* ADDHN / SUBHN / RADDHN / RSUBHN (e as formas "2"): soma ou subtrai elementos LARGOS (2x o tamanho es) e guarda só
 * a metade ALTA de cada resultado, num elemento estreito. round soma meio bit antes de cortar (formas R).
 * q = 0 escreve a metade baixa do destino e zera a alta; q = 1 escreve a alta e preserva a baixa. */
static inline void v_addhn(V128 *d, const V128 *pn, const V128 *pm, int es, int q, int sub, int round) {
    V128 n = *pn, m = *pm, r = *d;
    int cnt = 8 >> es, bits = 8 << es;
    if (!q) r.d[1] = 0;
    for (int i = 0; i < cnt; i++) {
        uint64_t a = vget(&n, es + 1, i), b = vget(&m, es + 1, i);
        uint64_t s = sub ? a - b : a + b;                         /* aritmética módulo 2^64; o elemento largo tem no máximo 64 bits */
        if (round) s += 1ull << (bits - 1);
        vset(&r, es, i + q * cnt, s >> bits);                     /* vset corta para o tamanho estreito */
    }
    *d = r;
}

/* SRI (shift right and insert): desloca n para a direita e INSERE no destino, preservando os `sh` bits altos que o
 * deslocamento deixaria vagos. sh vai de 1 até o tamanho do elemento (com sh = tamanho, o destino não muda). */
static inline void v_sri(V128 *d, const V128 *pn, int sh, int es, int count) {
    V128 n = *pn, old = *d, r; vzero(&r);
    int bits = 8 << es;
    uint64_t ones = es == 3 ? ~0ull : (1ull << bits) - 1;
    uint64_t mask = sh >= bits ? 0 : ones >> sh;                  /* bits que recebem o valor deslocado */
    for (int i = 0; i < count; i++) {
        uint64_t x = sh >= bits ? 0 : vget(&n, es, i) >> sh;
        vset(&r, es, i, (vget(&old, es, i) & ~mask) | (x & mask));
    }
    *d = r;
}

/* SLI (shift left and insert): o espelho do SRI; preserva os `sh` bits BAIXOS do destino. sh vai de 0 a tamanho-1. */
static inline void v_sli(V128 *d, const V128 *pn, int sh, int es, int count) {
    V128 n = *pn, old = *d, r; vzero(&r);
    int bits = 8 << es;
    uint64_t ones = es == 3 ? ~0ull : (1ull << bits) - 1;
    uint64_t mask = (ones << sh) & ones;
    for (int i = 0; i < count; i++)
        vset(&r, es, i, (vget(&old, es, i) & ~mask) | ((vget(&n, es, i) << sh) & mask));
    *d = r;
}

/* CRC32B/H/W/X e CRC32CB/CH/CW/CX: acumula `bytes` bytes de `val` (do menos significativo ao mais) no CRC `crc`.
 * O Arm define a operação sobre o polinômio refletido, SEM as inversões inicial e final que o CRC-32 "de arquivo"
 * usa (quem chama faz essas inversões). poly: 0xEDB88320 = CRC-32 (zlib, PNG); 0x82F63B78 = CRC-32C (Castagnoli). */
static inline uint32_t crc32_arm(uint32_t crc, uint64_t val, int bytes, uint32_t poly) {
    for (int i = 0; i < bytes; i++) {
        crc ^= (uint32_t)(val >> (8 * i)) & 0xff;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (poly & (0u - (crc & 1)));
    }
    return crc;
}

/* ------------------------------------------------------------------------------------------------------------------
 * setjmp / longjmp do jogo (o lifter troca cada `bl setjmp` do main por STELLA_SETJMP; ver lifter/eh.rs).
 *
 * setjmp "retorna duas vezes": uma na chamada (devolve 0) e outra quando alguém, mais fundo na pilha, chama
 * longjmp(buf, v) (devolve v). Para isso funcionar no código traduzido, o setjmp do PC tem de ser chamado DENTRO da
 * função C que contém a chamada original: ela continua na pilha do PC enquanto a função do jogo estiver viva, e o
 * longjmp do PC desfaz todas as funções C que foram chamadas depois, exatamente como o longjmp do console faria com
 * as funções do jogo. Um handler comum não serve: quando ele retorna, o quadro onde o setjmp foi chamado some.
 *
 * O que cada lado guarda:
 *   - o PC guarda o estado dele em `host` (o jmp_buf de verdade);
 *   - do jogo guardamos o que o setjmp do AArch64 guardaria: x19..x30, sp e d8..d15 (registradores "callee-saved").
 * O registro (StellaJmp) fica numa lista por thread, do lado do runtime (stella_imports.c), achado pelo endereço do
 * jmp_buf do jogo. As duas funções abaixo atravessam a fronteira game.dll -> runtime pelos ponteiros de game_shim.c. */
#include <setjmp.h>
typedef struct StellaJmp {
    jmp_buf host;                /* estado do PC (precisa de alinhamento de 16: o registro é alocado alinhado) */
    uint64_t buf;                /* endereço do jmp_buf do jogo que este registro representa */
    uint64_t x[13];              /* x19..x30, sp */
    uint64_t d[8];               /* d8..d15 */
    uint64_t value;              /* o que o longjmp mandou devolver */
    const char *in_import;       /* estado de diagnóstico do Ctx, restaurado na volta */
    uint64_t import_from;
} StellaJmp;
StellaJmp *stella_jmp_record(Ctx *c);            /* x0 = jmp_buf do jogo; devolve o registro, já com os registradores salvos */
void stella_jmp_landed(Ctx *c, StellaJmp *r);    /* um longjmp chegou: repõe registradores e põe o valor em x0 */
#define STELLA_SETJMP(c) do { StellaJmp *j_ = stella_jmp_record(c); if (setjmp(j_->host)) stella_jmp_landed((c), j_); else (c)->x[0] = 0; } while (0)

#endif
