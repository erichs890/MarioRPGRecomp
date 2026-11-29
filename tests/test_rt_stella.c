/* tests/test_rt_stella.c — testa os helpers de runtime/rt_stella.h com valores calculados à mão.
 *
 * Compilar e rodar (depois de `source tools/env.sh`):
 *     clang -O1 -I runtime tests/test_rt_stella.c -o build/test_rt_stella.exe && build/test_rt_stella.exe
 *
 * Não substitui a comparação contra um processador de verdade (o tools/lifter-check faz isso com o Unicorn, mas
 * precisa da libclang, que não está instalada aqui). Cada caso abaixo vem do pseudocódigo do manual do Arm ou de um
 * valor de referência público (os "check values" de CRC-32 e CRC-32C, a codificação IEEE de meia precisão).
 */
#include <stdio.h>
#include "runtime.h"
#include "rt_ext.h"

static int g_fail;
#define CHECK(cond) do { if (!(cond)) { printf("FALHOU linha %d: %s\n", __LINE__, #cond); g_fail++; } } while (0)

int main(void) {
    V128 n, m, d;

    /* ---- SMAXP / SMINP / UMAXP, 2 x 32 bits; o destino é a própria fonte */
    vzero(&n); vzero(&m);
    n.w[0] = 5; n.w[1] = 0xfffffffd; /* -3 */ n.w[2] = 0x11111111; n.w[3] = 0x22222222;   /* a metade alta não entra (q = 0) */
    m.w[0] = 7; m.w[1] = 9;
    d = n; v_maxminp(&d, &d, &m, 2, 0, 0, 0);
    CHECK(d.w[0] == 5 && d.w[1] == 9 && d.d[1] == 0);
    d = n; v_maxminp(&d, &d, &m, 2, 0, 0, 1);
    CHECK(d.w[0] == 0xfffffffd && d.w[1] == 7 && d.d[1] == 0);
    d = n; v_maxminp(&d, &d, &m, 2, 0, 1, 0);
    CHECK(d.w[0] == 0xfffffffd && d.w[1] == 9);
    /* 16 x 8 bits com q = 1: 8 pares de n, depois 8 pares de m */
    for (int i = 0; i < 16; i++) { n.b[i] = (uint8_t)i; m.b[i] = (uint8_t)(100 - i); }
    v_maxminp(&d, &n, &m, 0, 1, 1, 0);
    CHECK(d.b[0] == 1 && d.b[7] == 15 && d.b[8] == 100 && d.b[15] == 86);

    /* ---- FMAXP / FMINP, 4 x float */
    n.f[0] = 1; n.f[1] = 2; n.f[2] = 3; n.f[3] = 4;
    m.f[0] = -1; m.f[1] = -5; m.f[2] = 8; m.f[3] = 0;
    v_fmaxminp(&d, &n, &m, 0, 4, 0, 0);
    CHECK(d.f[0] == 2 && d.f[1] == 4 && d.f[2] == -1 && d.f[3] == 8);
    v_fmaxminp(&d, &n, &m, 0, 4, 1, 0);
    CHECK(d.f[0] == 1 && d.f[1] == 3 && d.f[2] == -5 && d.f[3] == 0);
    /* 2 x float (q = 0): um par de cada fonte, metade alta zerada */
    v_fmaxminp(&d, &n, &m, 0, 2, 1, 0);
    CHECK(d.f[0] == 1 && d.f[1] == -5 && d.d[1] == 0);

    /* ---- FCVTN float -> half e FCVTL de volta (IEEE binary16: 1.0 = 0x3c00, -2.0 = 0xc000, 0.5 = 0x3800, 65504 = 0x7bff) */
    n.f[0] = 1.0f; n.f[1] = -2.0f; n.f[2] = 0.5f; n.f[3] = 65504.0f;
    d.d[0] = ~0ull; d.d[1] = ~0ull;
    v_fcvtn(&d, &n, 0, 0);
    CHECK(d.h[0] == 0x3c00 && d.h[1] == 0xc000 && d.h[2] == 0x3800 && d.h[3] == 0x7bff && d.d[1] == 0);
    v_fcvtl(&m, &d, 0, 0);
    CHECK(m.f[0] == 1.0f && m.f[1] == -2.0f && m.f[2] == 0.5f && m.f[3] == 65504.0f);
    /* FCVTN2 double -> float: escreve a metade alta, preserva a baixa */
    n.df[0] = 1.5; n.df[1] = -0.25;
    d.f[0] = 10.0f; d.f[1] = 20.0f; d.f[2] = 0; d.f[3] = 0;
    v_fcvtn(&d, &n, 1, 1);
    CHECK(d.f[0] == 10.0f && d.f[1] == 20.0f && d.f[2] == 1.5f && d.f[3] == -0.25f);
    /* FCVTL2 float -> double: lê a metade alta */
    v_fcvtl(&m, &d, 1, 1);
    CHECK(m.df[0] == 1.5 && m.df[1] == -0.25);

    /* ---- comparações com zero, 4 x 32 bits */
    n.w[0] = 0; n.w[1] = 1; n.w[2] = 0x80000000; n.w[3] = 0x7fffffff;
    v_cmp0(&d, &n, C0_GT, 2, 4); CHECK(d.w[0] == 0 && d.w[1] == ~0u && d.w[2] == 0 && d.w[3] == ~0u);
    v_cmp0(&d, &n, C0_GE, 2, 4); CHECK(d.w[0] == ~0u && d.w[1] == ~0u && d.w[2] == 0 && d.w[3] == ~0u);
    v_cmp0(&d, &n, C0_LE, 2, 4); CHECK(d.w[0] == ~0u && d.w[1] == 0 && d.w[2] == ~0u && d.w[3] == 0);
    v_cmp0(&d, &n, C0_LT, 2, 2); CHECK(d.w[0] == 0 && d.w[1] == 0 && d.d[1] == 0);      /* 2 elementos: alta zerada */

    /* ---- REV32 de bytes (8 bytes) e REV16 */
    for (int i = 0; i < 16; i++) n.b[i] = (uint8_t)i;
    v_rev(&d, &n, 0, 8, 4);
    CHECK(d.d[0] == 0x0405060700010203ull && d.d[1] == 0);
    v_rev(&d, &n, 0, 16, 2);
    CHECK(d.b[0] == 1 && d.b[1] == 0 && d.b[14] == 15 && d.b[15] == 14);
    v_rev(&d, &n, 1, 8, 2);                                                              /* REV32 de halfwords */
    CHECK(d.h[0] == n.h[1] && d.h[1] == n.h[0] && d.h[6] == n.h[7]);

    /* ---- ADDHN / RADDHN / SUBHN: 16 bits -> 8 bits (metade alta) */
    vzero(&n); vzero(&m);
    n.h[0] = 0x1234; m.h[0] = 0x0101;       /* 0x1335 -> 0x13 */
    n.h[1] = 0xff80; m.h[1] = 0x0100;       /* 0x10080 corta para 0x0080 -> 0x00 */
    n.h[2] = 0x12f0; m.h[2] = 0x0090;       /* 0x1380 -> 0x13; com arredondamento 0x1400 -> 0x14 */
    n.h[3] = 0x1234; m.h[3] = 0x0235;       /* subtração: 0x0fff -> 0x0f */
    d.d[0] = ~0ull; d.d[1] = ~0ull;
    v_addhn(&d, &n, &m, 0, 0, 0, 0);
    CHECK(d.b[0] == 0x13 && d.b[1] == 0x00 && d.b[2] == 0x13 && d.d[1] == 0);
    v_addhn(&d, &n, &m, 0, 0, 0, 1);
    CHECK(d.b[0] == 0x13 && d.b[2] == 0x14);
    v_addhn(&d, &n, &m, 0, 0, 1, 0);
    CHECK(d.b[3] == 0x0f);
    d.d[0] = 0x1122334455667788ull; d.d[1] = 0;
    v_addhn(&d, &n, &m, 0, 1, 0, 0);                                                     /* ADDHN2: baixa preservada */
    CHECK(d.d[0] == 0x1122334455667788ull && d.b[8] == 0x13 && d.b[10] == 0x13);

    /* ---- SRI / SLI */
    vzero(&n); vzero(&d);
    for (int i = 0; i < 4; i++) { d.w[i] = 0xAAAAAAAA; n.w[i] = 0xFFFFFFFF; }
    v_sri(&d, &n, 31, 2, 4); CHECK(d.w[0] == 0xAAAAAAAB && d.w[3] == 0xAAAAAAAB);
    for (int i = 0; i < 4; i++) d.w[i] = 0xAAAAAAAA;
    v_sri(&d, &n, 32, 2, 4); CHECK(d.w[0] == 0xAAAAAAAA);                                /* deslocamento total: nada muda */
    d.w[0] = 0x12345678; d.w[1] = 0x12345678; n.w[0] = 0x0000ABCD; n.w[1] = 0xFFFF0001;
    v_sli(&d, &n, 16, 2, 2);
    CHECK(d.w[0] == 0xABCD5678 && d.w[1] == 0x00015678 && d.d[1] == 0);
    d.d[0] = 0xF000000000000001ull; n.d[0] = 0x8000000000000000ull;
    /* forma escalar de 64 bits: só os 4 bits altos do destino sobrevivem; os outros 60 vêm de n >> 4 */
    v_sri(&d, &n, 4, 3, 1); CHECK(d.d[0] == 0xF800000000000000ull);

    /* ---- CRC-32 e CRC-32C de "123456789": valores de referência 0xCBF43926 e 0xE3069283
     *      (com a inversão inicial e final que o chamador faz) */
    {
        const char *s = "123456789";
        uint64_t first8; memcpy(&first8, s, 8);
        uint32_t c1 = crc32_arm(crc32_arm(~0u, first8, 8, 0xEDB88320u), (uint8_t)s[8], 1, 0xEDB88320u);
        uint32_t c2 = crc32_arm(crc32_arm(~0u, first8, 8, 0x82F63B78u), (uint8_t)s[8], 1, 0x82F63B78u);
        CHECK(~c1 == 0xCBF43926u);
        CHECK(~c2 == 0xE3069283u);
        /* byte a byte tem de dar o mesmo que em blocos */
        uint32_t c3 = ~0u; for (int i = 0; i < 9; i++) c3 = crc32_arm(c3, (uint8_t)s[i], 1, 0xEDB88320u);
        CHECK(c3 == c1);
    }

    printf(g_fail ? "test_rt_stella: %d FALHA(S)\n" : "test_rt_stella: OK\n", g_fail);
    return g_fail != 0;
}
