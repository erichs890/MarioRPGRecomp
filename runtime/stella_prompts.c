/* stella_prompts.c — ícones de botão conforme o dispositivo em uso (arquivo próprio do stella-recomp, GPL-3.0).
 *
 * O Super Mario RPG desenha todos os ícones de botão da interface ("X Items", "B Back", os comandos de batalha...)
 * a partir de UMA textura: uma faixa de 648 x 54 texels com 12 células de 54 x 54, nesta ordem:
 *
 *     A  B  X  Y  L  R  -  +  ZL  ZR  (analógico L)  (analógico R)
 *
 * Cada célula é uma forma branca com a letra VAZADA (alfa 0 na letra), e a cor vem de quem desenha. A textura é
 * RGBA de 8 bits sem compressão (formato NVN 0x38) e chega à GPU por nvnCommandBufferCopyBufferToTexture, a partir
 * de um buffer do jogo com as linhas de baixo para cima. (Achado com WT_TEXDUMP: é o arquivo
 * 228a798409ca68b7_648x54_f38.png do despejo.)
 *
 * Como trocamos os ícones sem arte nenhuma no repositório:
 *   - Switch:       a faixa como o jogo a fez.
 *   - Xbox:         só INVERTE as células A <-> B e X <-> Y (as letras impressas num controle Xbox ficam nas
 *                   posições trocadas em relação ao Switch). São os próprios pixels do jogo, mudados de lugar.
 *   - PlayStation:  as quatro células de face viram círculo, xis, triângulo e quadrado, desenhados com formas simples
 *                   (prompt_art.h, herdado do Witch-Time); L / R / ZL / ZR viram L1 / R1 / L2 / R2.
 *   - Teclado:      cada célula vira uma "tecla" com o nome da tecla ligada àquele botão em config/controllers.ini.
 * A posição física manda: a célula "A" é sempre "o botão da direita", e mostra o que está impresso nesse lugar.
 *
 * Quando: no momento em que o jogo manda a faixa para a GPU (stella_prompts_copy pinta o buffer de origem, então os
 * dois renderizadores recebem a faixa já trocada) e de novo sempre que o dispositivo em uso muda (stella_prompts_tick
 * reescreve a textura). Só mexemos na faixa cujo conteúdo é o que conhecemos (pelo hash): a faixa de um mod fica
 * como o mod a fez.
 *
 * Quem decide o dispositivo é o runtime herdado (nnpad_button_prompts: o que foi usado por último, ou a chave
 * button_prompts de config/controllers.ini). WT_PROMPTS=1..4 força um (1 Switch, 2 PlayStation, 3 Xbox, 4 teclado). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"
#include "nnpad.h"
#include "prompt_art.h"

void prompts_key_label(int vk, char *out);                                   /* prompts.c: nome curto de uma tecla */
void nvn_host_write_texels(uint64_t tex, int w, int h, const void *data);    /* nvn_gl.c */

#define AW 648
#define AH 54
#define CW 54                      /* lado de uma célula */
#define NCELL 12
#define ATLAS_BYTES (AW * AH * 4)
#define ATLAS_HASH 0x228a798409ca68b7ull
enum { C_A, C_B, C_X, C_Y, C_L, C_R, C_MINUS, C_PLUS, C_ZL, C_ZR, C_LS, C_RS };

static uint8_t g_orig[ATLAS_BYTES];    /* a faixa como o jogo a fez */
static int g_have;                     /* g_orig está preenchida */
static uint64_t g_tex;                 /* a textura do jogo (endereço do objeto nvn::Texture) */
static int g_shown;                    /* família que está na textura agora */
static SRWLOCK g_lock = SRWLOCK_INIT;

static int family(void) {
    const char *e = getenv("WT_PROMPTS");
    int f = e && atoi(e) >= 1 && atoi(e) <= 4 ? atoi(e) : nnpad_button_prompts();
    return f >= 1 && f <= 4 ? f : 1;
}

/* Copia uma célula inteira de `src` para `dst` (podem ser faixas diferentes). */
static void cell_copy(uint8_t *dst, int dcell, const uint8_t *src, int scell) {
    for (int y = 0; y < AH; y++) memcpy(dst + ((size_t)y * AW + (size_t)dcell * CW) * 4, src + ((size_t)y * AW + (size_t)scell * CW) * 4, CW * 4);
}

/* Passa um desenho de prompt_art.h para uma célula. O desenho é uma máscara de S x S amostras (0 ou 1) sobre um
 * quadrado de CELL = 40 unidades, com o botão ocupando o disco de raio 10,5 no centro. A célula do jogo tem 54 texels
 * e o disco ocupa quase tudo; por isso ampliamos a janela central [20 - 11.2, 20 + 11.2] da máscara para os 54 texels.
 * Cada texel recebe como alfa a fração de amostras cheias que caem nele (suavização de borda). Cor: branco. */
static void cell_from_mask(uint8_t *img, int cell, const uint8_t *mask) {
    const float half = 11.2f, step = 2 * half / CW;           /* unidades da máscara por texel */
    for (int y = 0; y < CW; y++)
        for (int x = 0; x < CW; x++) {
            int i0 = (int)((20 - half + x * step) * SS), i1 = (int)((20 - half + (x + 1) * step) * SS);
            int j0 = (int)((20 - half + y * step) * SS), j1 = (int)((20 - half + (y + 1) * step) * SS);
            int n = 0, on = 0;
            for (int j = j0; j <= j1 && j < S; j++)
                for (int i = i0; i <= i1 && i < S; i++) { if (i < 0 || j < 0) continue; n++; on += mask[j * S + i]; }
            uint8_t *p = img + ((size_t)(AH - 1 - y) * AW + (size_t)cell * CW + x) * 4;      /* linhas guardadas de baixo para cima */
            p[0] = p[1] = p[2] = 255;
            p[3] = (uint8_t)(n ? on * 255 / n : 0);
        }
}
/* Formas de apoio: uma tecla (quadrado de cantos redondos) ou um disco, com um texto de 1 a 3 letras vazado. */
static void draw_key(uint8_t *mask, const char *label) { memset(mask, 0, S * S); box(mask, 9.3f, 9.3f, 30.7f, 30.7f, 3.4f, 1); text(mask, label); }
static void draw_pill(uint8_t *mask, const char *label) { memset(mask, 0, S * S); box(mask, 9.0f, 11.0f, 31.0f, 29.0f, 5.5f, 1); text(mask, label); }

/* Monta em `img` a faixa da família pedida, a partir da original. */
static void build(int fam, uint8_t *img) {
    static uint8_t mask[S * S];
    memcpy(img, g_orig, ATLAS_BYTES);
    if (fam == 3) {                                   /* Xbox: só inverter A <-> B e X <-> Y */
        cell_copy(img, C_A, g_orig, C_B); cell_copy(img, C_B, g_orig, C_A);
        cell_copy(img, C_X, g_orig, C_Y); cell_copy(img, C_Y, g_orig, C_X);
    } else if (fam == 2) {                            /* PlayStation: pela posição. A = direita = círculo; B = baixo = xis; X = cima = triângulo; Y = esquerda = quadrado */
        memset(mask, 0, sizeof mask); ps_circle(mask); cell_from_mask(img, C_A, mask);
        memset(mask, 0, sizeof mask); ps_cross(mask); cell_from_mask(img, C_B, mask);
        memset(mask, 0, sizeof mask); ps_triangle(mask); cell_from_mask(img, C_X, mask);
        memset(mask, 0, sizeof mask); ps_square(mask); cell_from_mask(img, C_Y, mask);
        draw_pill(mask, "L1"); cell_from_mask(img, C_L, mask);
        draw_pill(mask, "R1"); cell_from_mask(img, C_R, mask);
        draw_pill(mask, "L2"); cell_from_mask(img, C_ZL, mask);
        draw_pill(mask, "R2"); cell_from_mask(img, C_ZR, mask);
    } else if (fam == 4) {                            /* teclado: a tecla ligada a cada botão */
        /* índice da ligação de cada célula em [keyboard] (nnpad_kb_vk): os mesmos números de BTN_* em nnhid.c */
        static const int kb[NCELL] = {0, 1, 2, 3, 6, 7, 11, 10, 8, 9, -1, -1};
        for (int cidx = 0; cidx < NCELL; cidx++) {
            if (kb[cidx] < 0) continue;               /* analógicos: ficam como estão */
            int v = nnpad_kb_vk(kb[cidx]), vk = v & 0xff ? v & 0xff : v >> 8 & 0xff;
            char label[8];
            prompts_key_label(vk, label);
            if (!label[0]) continue;                  /* botão sem tecla: mantém o ícone do jogo */
            draw_key(mask, label);
            cell_from_mask(img, cidx, mask);
        }
    }
}
static const char *family_name(int f) { return f == 2 ? "PlayStation" : f == 3 ? "Xbox (A/B e X/Y invertidos)" : f == 4 ? "teclado" : "Switch"; }

/* nvn_gl.c, cmd_copy_buf_tex: o jogo está mandando `data` (linhas corridas) para a textura `tex`. */
void stella_prompts_copy(uint64_t tex, int w, int h, int fmt, uint64_t data, const int *region, int64_t row_stride) {
    if (w != AW || h != AH || fmt != 0x38 || !data) return;
    if (region[0] || region[1] || region[3] != AW || region[4] != AH || (row_stride && row_stride != AW * 4)) return;
    uint8_t *p = (uint8_t *)(uintptr_t)data;
    uint64_t hsh = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < ATLAS_BYTES; i++) hsh = (hsh ^ p[i]) * 0x100000001b3ull;
    if (hsh != ATLAS_HASH) {
        static int said;
        if (!said++) printf("icones de botao: a faixa 648x54 tem outro conteudo (hash %016llx): deixada como esta (mod?)\n", (unsigned long long)hsh);
        return;
    }
    static uint8_t img[ATLAS_BYTES];
    AcquireSRWLockExclusive(&g_lock);
    memcpy(g_orig, p, ATLAS_BYTES);
    g_have = 1; g_tex = tex;
    int fam = family();
    if (fam != 1) { build(fam, img); memcpy(p, img, ATLAS_BYTES); }      /* o buffer é do jogo e só serve a este envio */
    g_shown = fam;
    ReleaseSRWLockExclusive(&g_lock);
    printf("icones de botao: %s\n", family_name(fam));
}

/* ---------------------------------------------------------------------------------------------------------------
 * Parte 2: as LETRAS dos botões nos menus e no HUD ("X Items", "B Back", "A Go Here"...).
 *
 * Essas letras não são imagem: são TEXTO. O jogo desenha um disco e, por cima, uma string que vem da tabela
 * rom:/Data/StreamingAssets/data_tbl/lang/menu_text_<idioma>.tbl. A tabela é um objeto .NET gravado com o
 * BinaryFormatter; cada texto é um registro "BinaryObjectString":
 *
 *     06  <id do objeto, 4 bytes>  <tamanho, 1 byte para textos curtos>  <texto em UTF-8>
 *
 * O id do objeto é o mesmo em todos os idiomas (conferido em eng, fra, esp_us e jpn), então achamos as entradas
 * pelo id e, por segurança, só trocamos se o texto atual for exatamente a letra esperada. Como cada string leva o
 * próprio tamanho e o formato não guarda deslocamentos, trocar "A" (1 byte) por "○" (3 bytes) continua válido.
 *
 * Como servimos a tabela trocada sem tocar no dump: quando o jogo abre o arquivo (nnfs.c, fs_OpenFile), geramos
 * uma cópia trocada em <pasta do exe>\prompts_cache\ e abrimos a cópia. Limite conhecido: o jogo lê a tabela uma
 * vez, então a família é a do momento da leitura (trocar de controle no meio do jogo não muda as letras). */
enum { B_A, B_B, B_X, B_Y, B_PLUS, B_N };
static const struct { uint32_t id; int btn; } k_btn_text[] = {
    {3734, B_B},    /* "Back" */
    {3782, B_Y},    /* mapa: "Shops" */
    {3784, B_A},    /* mapa: "Go Here" */
    {3920, B_A},    /* campo: "Enter / Talk / Look" */
    {3924, B_B},    /* campo: "Jump" */
    {3926, B_X},    /* campo: "Items" */
    {3928, B_Y},    /* campo: "Special" */
    {3930, B_PLUS}, /* campo: "Menu" */
    {3951, B_X},    /* depósito: "Take Max" */
};
/* O que o jogo escreve em cada botão (para conferir antes de trocar). O "+" da tabela é o de largura inteira (U+FF0B). */
static const char *const k_switch_text[B_N] = {"A", "B", "X", "Y", "\xef\xbc\x8b"};

/* O texto de um botão na família pedida; devolve 0 se é para deixar como está. */
static int button_text(int fam, int btn, char *out) {
    static const char *const ps[B_N] = {"\xe2\x97\x8b" /* ○ */, "\xc3\x97" /* × */, "\xe2\x96\xb3" /* △ */, "\xe2\x96\xa1" /* □ */, NULL};
    static const int xbox[B_N] = {B_B, B_A, B_Y, B_X, -1};
    static const int kb[B_N] = {0, 1, 2, 3, 10};          /* índice da ligação em [keyboard] (nnpad_kb_vk) */
    out[0] = 0;
    if (fam == 2 && ps[btn]) strcpy(out, ps[btn]);
    else if (fam == 3 && xbox[btn] >= 0) strcpy(out, k_switch_text[xbox[btn]]);
    else if (fam == 4) {
        int v = nnpad_kb_vk(kb[btn]), vk = v & 0xff ? v & 0xff : v >> 8 & 0xff;
        prompts_key_label(vk, out);
        /* Só nomes de uma letra: o disco da pílula tem lugar para um caractere, e um nome maior ("SPC", "ENT") é
         * quebrado em várias linhas pelo jogo (visto na tela). Nesses casos fica a letra do Switch. */
        if (strlen(out) != 1) out[0] = 0;
    }
    return out[0] != 0;
}

/* nnfs.c, fs_OpenFile: o jogo vai abrir o arquivo `rel` do romfs, que no PC é `path`. Se for a tabela de textos de
 * menu e a família não for a do Switch, troca `path` pela cópia com as letras trocadas. */
void stella_prompts_file(const char *rel, char *path) {
    const char *name = strrchr(rel, '/'), *b = strrchr(rel, '\\');
    if (b > name) name = b;
    name = name ? name + 1 : rel;
    if (_strnicmp(name, "menu_text_", 10) || !strstr(rel, "lang")) return;
    int fam = family();
    if (fam == 1) return;

    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *src = malloc((size_t)n), *dst = malloc((size_t)n + 64 * sizeof k_btn_text / sizeof k_btn_text[0]);
    if (!src || !dst || fread(src, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(src); free(dst); return; }
    fclose(f);

    long i = 0, o = 0; int changed = 0;
    while (i < n) {
        int hit = 0;
        if (src[i] == 0x06 && i + 6 < n) {
            uint32_t id = (uint32_t)src[i + 1] | (uint32_t)src[i + 2] << 8 | (uint32_t)src[i + 3] << 16 | (uint32_t)src[i + 4] << 24;
            for (size_t k = 0; k < sizeof k_btn_text / sizeof k_btn_text[0] && !hit; k++) {
                if (k_btn_text[k].id != id) continue;
                const char *cur = k_switch_text[k_btn_text[k].btn];
                size_t lc = strlen(cur);
                char rep[16];
                if (src[i + 5] != lc || i + 6 + (long)lc > n || memcmp(src + i + 6, cur, lc)) continue;   /* não é a letra esperada */
                if (!button_text(fam, k_btn_text[k].btn, rep)) continue;
                memcpy(dst + o, src + i, 5); o += 5;
                dst[o++] = (uint8_t)strlen(rep);
                memcpy(dst + o, rep, strlen(rep)); o += (long)strlen(rep);
                i += 6 + (long)lc;
                hit = 1; changed++;
            }
        }
        if (!hit) dst[o++] = src[i++];
    }
    if (changed) {
        char dir[MAX_PATH], out[MAX_PATH];
        GetModuleFileNameA(NULL, dir, MAX_PATH);
        char *s = strrchr(dir, '\\'); if (s) *s = 0;
        strncat(dir, "\\prompts_cache", sizeof dir - strlen(dir) - 1);
        CreateDirectoryA(dir, NULL);
        snprintf(out, sizeof out, "%s\\%d_%s", dir, fam, name);
        FILE *g = fopen(out, "wb");
        if (g) {
            int ok = fwrite(dst, 1, (size_t)o, g) == (size_t)o;
            fclose(g);
            if (ok) { strcpy(path, out); printf("letras de botao: %s, %d entradas trocadas em %s\n", family_name(fam), changed, name); }
        }
    } else printf("letras de botao: nenhuma entrada conhecida em %s (tabela de mod?): deixada como esta\n", name);
    free(src); free(dst);
}

/* ---------------------------------------------------------------------------------------------------------------
 * Parte 3: os ícones SOLTOS do HUD e dos menus ("(X) Items", "(Y) Special", "(+) Menu", as abas L / R).
 *
 * Cada um é uma textura pequena própria (ASTC 6x6, formato NVN 0x8b): uma forma branca (disco, ou aba quadrada) com a
 * letra VAZADA (alfa 0); por isso a letra aparece "preta" sobre o fundo escuro do HUD. Achadas com WT_TEXDUMP.
 * Trocamos pelo caminho geral de troca de texturas (stella_texmod.c): quando o renderizador vai ler a textura,
 * devolvemos outra imagem, feita assim:
 *   1. "tapamos" a letra da imagem original (tudo que não é alcançável a partir da borda passa a ser forma cheia);
 *   2. vazamos o desenho novo (letra, símbolo do PlayStation ou nome da tecla), com as formas de prompt_art.h.
 * A forma (disco / aba) continua sendo a do jogo, pixel a pixel; só o miolo muda.
 * A tabela abaixo liga o hash de cada textura conhecida ao botão. Textura que não está aqui fica como o jogo fez.
 * **Hipótese** a confirmar jogando mais: ainda faltam os ícones de A, B, ZL e ZR (não apareceram nas salas testadas). */
static const struct { uint64_t hash; int btn; } k_btn_tex[] = {
    {0xbe2a2e723c25623cull, C_X}, {0xd723edaa88478d3dull, C_X}, {0x9a1a46afba00cbf5ull, C_Y},
    {0xfad229ae3b99069eull, C_PLUS}, {0x79ecf81342e05b46ull, C_MINUS},
    {0x65e2b59a26337639ull, C_R}, {0x7b5e95a8b45aa607ull, C_R}, {0xc171ec0e95238dc4ull, C_L}, {0xd5b3a03914639b1eull, C_L},
};
static volatile int g_tex_fam;         /* família usada na última textura entregue (0: nenhuma ainda) */
void nvn_stella_prompts_dirty(void);   /* nvn_gl.c: manda o renderizador reler as texturas de ícone */

static int tex_button(uint64_t hash) {
    for (size_t i = 0; i < sizeof k_btn_tex / sizeof k_btn_tex[0]; i++) if (k_btn_tex[i].hash == hash) return k_btn_tex[i].btn;
    return -1;
}
int stella_prompts_tex_kind(uint64_t hash, int w, int h) { (void)w; (void)h; return tex_button(hash) >= 0; }

/* Desenha em `mask` o miolo do botão `btn` na família `fam`. Convenção: dentro do raio 9,6 em volta do centro
 * (20, 20), amostra 0 = "vazado". Devolve 0 se o ícone do jogo deve ficar como está. */
static int tex_mask(int fam, int btn, uint8_t *mask) {
    static const char *const xbox[NCELL] = {"B", "A", "Y", "X", "LB", "RB", NULL, NULL, "LT", "RT", NULL, NULL};
    static const char *const ps[NCELL] = {NULL, NULL, NULL, NULL, "L1", "R1", NULL, NULL, "L2", "R2", NULL, NULL};
    static const int kb[NCELL] = {0, 1, 2, 3, 6, 7, 11, 10, 8, 9, -1, -1};
    const char *label = NULL;
    char key[8];
    if (fam == 2 && btn <= C_Y) {
        memset(mask, 0, S * S);
        if (btn == C_A) ps_circle(mask); else if (btn == C_B) ps_cross(mask); else if (btn == C_X) ps_triangle(mask); else ps_square(mask);
        return 1;
    }
    if (fam == 2) label = ps[btn];
    else if (fam == 3) label = xbox[btn];
    else if (fam == 4 && kb[btn] >= 0) {
        int v = nnpad_kb_vk(kb[btn]), vk = v & 0xff ? v & 0xff : v >> 8 & 0xff;
        prompts_key_label(vk, key);
        if (key[0]) label = key;
    }
    if (!label) return 0;
    memset(mask, 1, S * S);
    text(mask, label);
    return 1;
}

/* stella_texmod.c: a textura `hash` (w x h, `orig` = RGBA decodificado) vai para a GPU. Devolve a imagem trocada
 * (malloc) ou NULL para manter a do jogo. */
uint8_t *stella_prompts_tex_make(uint64_t hash, int w, int h, const uint8_t *orig) {
    static uint8_t mask[S * S];
    static SRWLOCK lk = SRWLOCK_INIT;
    int btn = tex_button(hash), fam = family();
    g_tex_fam = fam;
    if (btn < 0 || fam == 1 || w > 256 || h > 256) return NULL;
    uint8_t *img = malloc((size_t)w * h * 4), *outside = calloc(1, (size_t)w * h);
    int *stack = malloc((size_t)w * h * sizeof *stack);
    if (!img || !outside || !stack) { free(img); free(outside); free(stack); return NULL; }
    AcquireSRWLockExclusive(&lk);
    if (!tex_mask(fam, btn, mask)) { ReleaseSRWLockExclusive(&lk); free(img); free(outside); free(stack); return NULL; }

    /* 1. "fora" = transparente e ligado à borda (preenchimento por inundação, 4 vizinhos) */
    int sp = 0;
    #define PUSH(x, y) do { int i_ = (y) * w + (x); if (!outside[i_] && orig[i_ * 4 + 3] < 128) { outside[i_] = 1; stack[sp++] = i_; } } while (0)
    for (int x = 0; x < w; x++) { PUSH(x, 0); PUSH(x, h - 1); }
    for (int y = 0; y < h; y++) { PUSH(0, y); PUSH(w - 1, y); }
    while (sp) {
        int i = stack[--sp], x = i % w, y = i / w;
        if (x > 0) PUSH(x - 1, y);
        if (x < w - 1) PUSH(x + 1, y);
        if (y > 0) PUSH(x, y - 1);
        if (y < h - 1) PUSH(x, y + 1);
    }
    #undef PUSH
    /* 2. caixa da forma, para centrar e dimensionar o desenho novo */
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (!outside[y * w + x]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    if (x1 < 0) { ReleaseSRWLockExclusive(&lk); free(img); free(outside); free(stack); return NULL; }
    float cx = (x0 + x1 + 1) * 0.5f, cy = (y0 + y1 + 1) * 0.5f;
    float half = ((x1 - x0 < y1 - y0 ? x1 - x0 : y1 - y0) + 1) * 0.5f, unit = 10.5f / half;     /* unidades da máscara por texel */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int i = y * w + x, a = orig[i * 4 + 3];
            /* forma cheia: quem não é "fora" e não encosta em "fora" vira opaco (tapa a letra antiga); a borda de fora
             * mantém o alfa original (a suavização do contorno) */
            if (outside[i]) a = orig[i * 4 + 3];
            else {
                int edge = 0;
                for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h || outside[yy * w + xx]) edge = 1;
                }
                if (!edge) a = 255;
            }
            /* desenho novo: fração do texel que cai em amostras "vazadas" (3 x 3 subamostras). A imagem está guardada
             * de baixo para cima, então a linha y do arquivo é a linha (h - 1 - y) de quem olha. */
            int n = 0, hole = 0;
            for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) {
                float u = 20 + ((x + (k + 0.5f) / 3) - cx) * unit, v = 20 - ((y + (j + 0.5f) / 3) - cy) * unit;
                float du = u - 20, dv = v - 20;
                int mi = (int)(u * SS), mj = (int)(v * SS);
                n++;
                if (du * du + dv * dv < 9.6f * 9.6f && mi >= 0 && mj >= 0 && mi < S && mj < S && !mask[mj * S + mi]) hole++;
            }
            img[i * 4] = img[i * 4 + 1] = img[i * 4 + 2] = 255;
            img[i * 4 + 3] = (uint8_t)(a * (n - hole) / n);
        }
    ReleaseSRWLockExclusive(&lk);
    free(outside); free(stack);
    return img;
}

/* nnhid.c, junto de prompts_tick: o dispositivo em uso pode ter mudado. */
void stella_prompts_tick(void) {
    static uint8_t img[ATLAS_BYTES];
    {   int f = family();                              /* ícones soltos: se a família mudou, o renderizador relê as texturas */
        if (g_tex_fam && f != g_tex_fam) { g_tex_fam = f; nvn_stella_prompts_dirty(); printf("icones de botao (HUD): %s\n", family_name(f)); } }
    if (!g_have) return;
    int fam = family();
    if (fam == g_shown) return;
    AcquireSRWLockExclusive(&g_lock);
    build(fam, img);
    g_shown = fam;
    uint64_t tex = g_tex;
    ReleaseSRWLockExclusive(&g_lock);
    nvn_host_write_texels(tex, AW, AH, img);
    printf("icones de botao: %s\n", family_name(fam));
}
