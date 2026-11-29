/* stella_texmod.c — troca de texturas por hash: a base dos mods de textura (arquivo próprio do stella-recomp, GPL-3.0).
 *
 * Ideia. O jogo guarda as texturas dentro dos pacotes da Unity (aa/Switch/*.bundle), quase todas comprimidas em ASTC.
 * Refazer um pacote é trabalhoso; trocar a imagem NO MOMENTO em que ela vai para a placa de vídeo é simples:
 *
 *   1. quando o renderizador vai ler os texels de uma textura (nvn_gl.c, nvn_front_tex_read), calculamos o hash
 *      FNV-1a de 64 bits dos bytes do nível 0 COMO ESTÃO NA MEMÓRIA DO JOGO (ainda comprimidos);
 *   2. se existe uma imagem para esse hash, entregamos a imagem (RGBA de 8 bits) no lugar do que o jogo tinha.
 *
 * O hash é o mesmo que dá nome aos arquivos de WT_TEXDUMP=<pasta> (<hash>_<largura>x<altura>_f<formato>.png). Então
 * fazer um mod de textura é: despejar, achar o PNG, editar, e salvar com o mesmo nome em
 *
 *     mods\<nome do mod>\textures\<hash>_qualquer_coisa.png
 *
 * Regras: a imagem tem de ter o MESMO tamanho da original (a textura na GPU já foi criada com esse tamanho); o PNG
 * fica na mesma orientação do despejo (a Unity guarda as linhas de baixo para cima, então o despejo sai de cabeça
 * para baixo: edite assim mesmo). Entre dois mods com o mesmo hash, vence o de nome que vem depois na ordem
 * alfabética (a mesma regra dos mods de arquivo em nnfs.c). WT_MODS=none desliga; WT_MODS=<pasta> muda a pasta.
 *
 * Os ícones de botão por dispositivo (stella_prompts.c) usam o mesmo caminho, mas com a imagem desenhada na hora.
 *
 * Este arquivo traz um leitor de PNG mínimo (inflate + filtros), escrito aqui para não depender de biblioteca:
 * 8 bits por canal, sem entrelaçamento, tipos cinza / cinza+alfa / RGB / RGBA / paleta. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* stella_prompts.c */
int stella_prompts_tex_kind(uint64_t hash, int w, int h);
uint8_t *stella_prompts_tex_make(uint64_t hash, int w, int h, const uint8_t *orig);

/* ------------------------------------------------------------------ inflate (RFC 1951), no estilo do "puff" ---- */
typedef struct {
    const uint8_t *in; size_t inlen, inpos;
    uint32_t buf; int cnt;                 /* bits já lidos e ainda não consumidos */
    uint8_t *out; size_t outlen, outpos;
    int err;
} Inf;
typedef struct { short count[16], symbol[288]; } Huff;   /* count[n]: quantos códigos de n bits; symbol: símbolos em ordem de código */

static int bits(Inf *s, int need) {        /* lê `need` bits (até 16), do menos significativo para o mais */
    uint32_t v = s->buf;
    while (s->cnt < need) {
        if (s->inpos >= s->inlen) { s->err = 1; return 0; }
        v |= (uint32_t)s->in[s->inpos++] << s->cnt;
        s->cnt += 8;
    }
    s->buf = v >> need; s->cnt -= need;
    return (int)(v & ((1u << need) - 1));
}
/* Decodifica um símbolo: lê bit a bit e, a cada comprimento, vê se o código cai na faixa daquele comprimento. */
static int decode(Inf *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= bits(s, 1);
        if (s->err) return -1;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count;
        first <<= 1; code <<= 1;
    }
    s->err = 1;
    return -1;
}
/* Monta a tabela canônica a partir do comprimento do código de cada símbolo. */
static void construct(Huff *h, const short *length, int n) {
    short offs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[length[i]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++) if (length[i]) h->symbol[offs[length[i]]++] = (short)i;
}
static void codes(Inf *s, const Huff *lencode, const Huff *distcode) {
    static const short lens[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short dists[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int sym = decode(s, lencode);
        if (s->err) return;
        if (sym < 256) {                                   /* um byte literal */
            if (s->outpos >= s->outlen) { s->err = 1; return; }
            s->out[s->outpos++] = (uint8_t)sym;
        } else if (sym == 256) return;                     /* fim do bloco */
        else {                                             /* cópia: (comprimento, distância para trás) */
            sym -= 257;
            if (sym >= 29) { s->err = 1; return; }
            int len = lens[sym] + bits(s, lext[sym]);
            int ds = decode(s, distcode);
            if (s->err || ds >= 30) { s->err = 1; return; }
            size_t dist = (size_t)dists[ds] + (size_t)bits(s, dext[ds]);
            if (s->err || dist > s->outpos || s->outpos + (size_t)len > s->outlen) { s->err = 1; return; }
            for (; len > 0; len--, s->outpos++) s->out[s->outpos] = s->out[s->outpos - dist];
        }
    }
}
static void inflate_blocks(Inf *s) {
    int last;
    do {
        last = bits(s, 1);
        int type = bits(s, 2);
        if (s->err) return;
        if (type == 0) {                                   /* sem compressão */
            s->buf = 0; s->cnt = 0;
            if (s->inpos + 4 > s->inlen) { s->err = 1; return; }
            size_t len = s->in[s->inpos] | (size_t)s->in[s->inpos + 1] << 8;
            s->inpos += 4;
            if (s->inpos + len > s->inlen || s->outpos + len > s->outlen) { s->err = 1; return; }
            memcpy(s->out + s->outpos, s->in + s->inpos, len);
            s->inpos += len; s->outpos += len;
        } else if (type == 1) {                            /* tabelas fixas */
            Huff lc, dc; short l[288];
            int i = 0;
            for (; i < 144; i++) l[i] = 8;
            for (; i < 256; i++) l[i] = 9;
            for (; i < 280; i++) l[i] = 7;
            for (; i < 288; i++) l[i] = 8;
            construct(&lc, l, 288);
            for (i = 0; i < 30; i++) l[i] = 5;
            construct(&dc, l, 30);
            codes(s, &lc, &dc);
        } else if (type == 2) {                            /* tabelas vindas no próprio bloco */
            static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            Huff lc, dc; short l[320];
            int nlen = bits(s, 5) + 257, ndist = bits(s, 5) + 1, ncode = bits(s, 4) + 4, i;
            if (s->err || nlen > 286 || ndist > 30) { s->err = 1; return; }
            for (i = 0; i < ncode; i++) l[order[i]] = (short)bits(s, 3);
            for (; i < 19; i++) l[order[i]] = 0;
            construct(&lc, l, 19);
            for (i = 0; i < nlen + ndist;) {
                int sym = decode(s, &lc);
                if (s->err) return;
                if (sym < 16) l[i++] = (short)sym;
                else {
                    int prev = 0, rep;
                    if (sym == 16) { if (!i) { s->err = 1; return; } prev = l[i - 1]; rep = 3 + bits(s, 2); }
                    else if (sym == 17) rep = 3 + bits(s, 3);
                    else rep = 11 + bits(s, 7);
                    if (i + rep > nlen + ndist) { s->err = 1; return; }
                    while (rep--) l[i++] = (short)prev;
                }
            }
            construct(&lc, l, nlen);
            construct(&dc, l + nlen, ndist);
            codes(s, &lc, &dc);
        } else s->err = 1;
    } while (!last && !s->err);
}

/* ------------------------------------------------------------------------------------------------ PNG ---- */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int paeth(int a, int b, int c) { int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c); return pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }

/* Lê um PNG para RGBA de 8 bits (malloc). Devolve NULL se o arquivo não é um PNG que sabemos ler. */
static uint8_t *png_load(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = n > 33 ? malloc((size_t)n) : NULL, *z = NULL, *raw = NULL, *out = NULL;
    uint8_t pal[256][4];
    size_t zn = 0;
    int W = 0, H = 0, ctype = 0, ch = 0;
    memset(pal, 255, sizeof pal);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n || memcmp(d, "\x89PNG\r\n\x1a\n", 8)) goto done;
    z = malloc((size_t)n);
    if (!z) goto done;
    for (long p = 8; p + 12 <= n;) {                       /* blocos: tamanho, tipo, dados, CRC */
        uint32_t len = be32(d + p);
        const uint8_t *type = d + p + 4, *data = d + p + 8;
        if ((long)len < 0 || p + 12 + (long)len > n) break;
        if (!memcmp(type, "IHDR", 4) && len >= 13) {
            W = (int)be32(data); H = (int)be32(data + 4); ctype = data[9];
            if (data[8] != 8 || data[12] != 0 || W <= 0 || H <= 0 || W > 8192 || H > 8192) goto done;   /* só 8 bits, sem entrelaçamento */
            ch = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
            if (!ch) goto done;
        } else if (!memcmp(type, "PLTE", 4)) { for (uint32_t i = 0; i < len / 3 && i < 256; i++) memcpy(pal[i], data + i * 3, 3); }
        else if (!memcmp(type, "tRNS", 4) && ctype == 3) { for (uint32_t i = 0; i < len && i < 256; i++) pal[i][3] = data[i]; }
        else if (!memcmp(type, "IDAT", 4)) { memcpy(z + zn, data, len); zn += len; }
        else if (!memcmp(type, "IEND", 4)) break;
        p += 12 + (long)len;
    }
    if (!W || zn < 6) goto done;
    size_t stride = (size_t)W * ch, rawn = (stride + 1) * (size_t)H;
    raw = malloc(rawn);
    if (!raw) goto done;
    Inf s = {z + 2, zn - 2, 0, 0, 0, raw, rawn, 0, 0};     /* pula os 2 bytes do cabeçalho zlib */
    inflate_blocks(&s);
    if (s.err || s.outpos != rawn) goto done;
    for (int y = 0; y < H; y++) {                          /* desfaz o filtro de cada linha */
        uint8_t *row = raw + (stride + 1) * (size_t)y + 1, *up = y ? row - (stride + 1) : NULL;
        int ft = row[-1];
        for (size_t i = 0; i < stride; i++) {
            int a = i >= (size_t)ch ? row[i - ch] : 0, b = up ? up[i] : 0, c = up && i >= (size_t)ch ? up[i - ch] : 0;
            row[i] = (uint8_t)(row[i] + (ft == 1 ? a : ft == 2 ? b : ft == 3 ? (a + b) / 2 : ft == 4 ? paeth(a, b, c) : 0));
        }
    }
    out = malloc((size_t)W * H * 4);
    if (!out) goto done;
    for (int y = 0; y < H; y++) {
        const uint8_t *row = raw + (stride + 1) * (size_t)y + 1;
        uint8_t *o = out + (size_t)y * W * 4;
        for (int x = 0; x < W; x++, o += 4, row += ch) {
            if (ctype == 6) memcpy(o, row, 4);
            else if (ctype == 2) { memcpy(o, row, 3); o[3] = 255; }
            else if (ctype == 3) memcpy(o, pal[row[0]], 4);
            else { o[0] = o[1] = o[2] = row[0]; o[3] = ctype == 4 ? row[1] : 255; }
        }
    }
    *w = W; *h = H;
done:
    fclose(f);
    free(d); free(z); free(raw);
    return out;
}

/* ---------------------------------------------------------------------------- índice dos mods de textura ---- */
typedef struct { uint64_t hash; char path[MAX_PATH]; int bad; } TexMod;
static TexMod *g_mod;
static int g_mods, g_init;
static SRWLOCK g_lock = SRWLOCK_INIT;

static int by_hash(const void *a, const void *b) { uint64_t x = ((const TexMod *)a)->hash, y = ((const TexMod *)b)->hash; return x < y ? -1 : x > y; }
static int by_name(const void *a, const void *b) { return _stricmp(*(char *const *)a, *(char *const *)b); }

static void add(uint64_t hash, const char *path) {
    for (int i = 0; i < g_mods; i++) if (g_mod[i].hash == hash) { snprintf(g_mod[i].path, MAX_PATH, "%s", path); return; }   /* o mod que vem depois vence */
    TexMod *m = realloc(g_mod, (size_t)(g_mods + 1) * sizeof *m);
    if (!m) return;
    g_mod = m;
    m[g_mods].hash = hash; m[g_mods].bad = 0;
    snprintf(m[g_mods].path, MAX_PATH, "%s", path);
    g_mods++;
}
static void scan(void) {
    const char *env = getenv("WT_MODS");
    char tmp[MAX_PATH], dir[MAX_PATH], pat[MAX_PATH];
    if (env && (!_stricmp(env, "none") || !strcmp(env, "0"))) return;
    if (env && env[0]) snprintf(tmp, sizeof tmp, "%s", env);
    else {
        GetModuleFileNameA(NULL, tmp, MAX_PATH);
        char *s = strrchr(tmp, '\\');
        if (s) *s = 0;
        strncat(tmp, "\\..\\mods", sizeof tmp - strlen(tmp) - 1);
    }
    if (!_fullpath(dir, tmp, MAX_PATH)) return;
    char *names[64]; int n = 0;
    WIN32_FIND_DATAA fd;
    snprintf(pat, sizeof pat, "%s\\*", dir);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.' && n < 64) names[n++] = _strdup(fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    qsort(names, (size_t)n, sizeof names[0], by_name);
    for (int i = 0; i < n; i++) {
        int before = g_mods, files = 0;
        snprintf(pat, sizeof pat, "%s\\%s\\textures\\*.png", dir, names[i]);
        h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                char *end; char path[MAX_PATH];
                uint64_t hash = _strtoui64(fd.cFileName, &end, 16);
                if (end - fd.cFileName != 16) { printf("mods de textura: %s\\textures\\%s: o nome nao comeca com os 16 digitos do hash; ignorado\n", names[i], fd.cFileName); continue; }
                snprintf(path, sizeof path, "%s\\%s\\textures\\%s", dir, names[i], fd.cFileName);
                add(hash, path); files++;
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        if (files) printf("mods de textura: %s: %d texturas (%d novas)\n", names[i], files, g_mods - before);
        free(names[i]);
    }
    qsort(g_mod, (size_t)g_mods, sizeof *g_mod, by_hash);
}
static TexMod *find(uint64_t hash) {
    int lo = 0, hi = g_mods;
    while (lo < hi) { int mid = (lo + hi) / 2; if (g_mod[mid].hash < hash) lo = mid + 1; else hi = mid; }
    return lo < g_mods && g_mod[lo].hash == hash ? &g_mod[lo] : NULL;
}
static void init(void) {
    if (g_init) return;
    AcquireSRWLockExclusive(&g_lock);
    if (!g_init) { scan(); g_init = 1; }
    ReleaseSRWLockExclusive(&g_lock);
}

/* ------------------------------------------------------------------------ o que nvn_gl.c chama ---- */
/* Vale a pena calcular o hash de uma textura deste tamanho? (Sem mods, só as pequenas: os ícones de botão.) */
int stella_texmod_on(int w, int h) {
    init();
    return g_mods > 0 || (w <= 128 && h <= 128);
}
/* 0: nada a trocar; 1: imagem de um mod; 2: ícone de botão (precisa da imagem original decodificada). */
int stella_texmod_kind(uint64_t hash, int w, int h) {
    init();
    TexMod *m = find(hash);
    if (m && !m->bad) return 1;
    return stella_prompts_tex_kind(hash, w, h) ? 2 : 0;
}
/* A imagem que entra no lugar: RGBA de w x h (malloc; quem chama libera), ou NULL para deixar a do jogo. */
uint8_t *stella_texmod_make(uint64_t hash, int w, int h, int kind, const uint8_t *orig) {
    if (kind == 2) return orig ? stella_prompts_tex_make(hash, w, h, orig) : NULL;
    TexMod *m = find(hash);
    if (!m || m->bad) return NULL;
    int pw = 0, ph = 0;
    uint8_t *img = png_load(m->path, &pw, &ph);
    if (!img) { m->bad = 1; printf("mods de textura: %s: nao e um PNG que eu saiba ler (8 bits por canal, sem entrelacamento); ignorado\n", m->path); return NULL; }
    if (pw != w || ph != h) {
        m->bad = 1; free(img);
        printf("mods de textura: %s tem %dx%d mas a textura do jogo tem %dx%d: o tamanho precisa ser o mesmo; ignorado\n", m->path, pw, ph, w, h);
        return NULL;
    }
    static volatile LONG said;
    if (InterlockedIncrement(&said) <= 40) printf("mods de textura: %016llx trocada por %s\n", (unsigned long long)hash, m->path);
    return img;
}
