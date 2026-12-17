/*
 * launcher.c — janela única que guia a pessoa em três passos: (1) apontar os arquivos do jogo, (2) construir,
 * (3) jogar. É o equivalente, para este projeto, do launcher do Witch-Time (que é C++ com SDL3 + RmlUi + FreeType).
 * Este aqui é código próprio, em C puro sobre a API do Windows, sem biblioteca externa.
 *
 * Compilar: tools/launcher/build.sh
 *
 * Como a janela é desenhada
 *   Nada aqui usa os botões prontos do Windows. A janela inteira é uma "cena" pintada por nós a cada WM_PAINT:
 *     - as FORMAS (fundo, cartões, botões, estrelas, pinheiros) saem pela GDI+, que suaviza as bordas;
 *     - os TEXTOS saem pela GDI comum, que usa o ClearType do sistema.
 *   A função scene() roda duas vezes por pintura (g_pass 0 = formas, 1 = textos), assim cada elemento é descrito
 *   num lugar só. Tudo é desenhado num bitmap de memória e copiado de uma vez para a tela (sem piscar).
 *   Um botão é só um retângulo guardado em g_hits[]: o clique procura em qual retângulo o mouse caiu.
 *
 * Arte
 *   O cabeçalho (céu noturno, estrelas piscando, floresta de pinheiros) é desenhado por código, com formas
 *   geométricas. NENHUMA imagem do jogo é usada nem embutida: a regra do projeto é não versionar nada que venha
 *   do dump, e a arte do jogo pertence a quem o fez.
 *
 * Os arquivos do jogo
 *   O launcher não copia nem altera o dump. Ele guarda em config\launcher.ini ONDE estão a pasta exefs e a pasta
 *   romfs, confere cada arquivo esperado e, no executável principal, lê o cabeçalho para saber se é a versão certa:
 *   um NSO extraído começa com os bytes "NSO0" e traz no deslocamento 0x40 o "build ID" (a impressão digital da
 *   build). Se o arquivo não começa com "NSO0", ele não foi extraído (ou está criptografado) — o launcher avisa e
 *   não tenta abrir: este projeto não descriptografa nada.
 *
 * Como um programa de janela conversa com um programa de console (o wtbuild)
 *   CreatePipe cria um "cano"; o processo filho recebe a ponta de escrita como stdout/stderr, e uma thread nossa lê
 *   a outra ponta. A thread NÃO mexe na janela (só a thread da janela pode): ela manda o texto com PostMessage. O
 *   filho entra num "job object", para que "Parar" encerre também os processos que ele criou (vários clang).
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define DEFAULT_DUMP L"0100BC0018138000"
#define GAME_EXE L"build\\mario-rpg-recomp.exe"
#define WTBUILD_EXE L"tools\\wtbuild\\target\\release\\wtbuild.exe"
/* build ID do `main` da versão travada (1.0.1); o mesmo valor de config/target.toml */
static const unsigned char k_build_id[16] = {0x97, 0xf9, 0x66, 0x4c, 0xfb, 0x27, 0x21, 0x54, 0x69, 0x54, 0xcd, 0xeb, 0x3b, 0x30, 0x3a, 0x4c};

#define WM_APP_TEXT (WM_APP + 1)        /* lParam = wchar_t* (malloc) a acrescentar ao log */
#define WM_APP_DONE (WM_APP + 2)        /* wParam = 0 build / 1 jogo; lParam = código de saída */

/* identificadores das áreas clicáveis */
enum { B_NONE, B_EXEFS, B_ROMFS, B_BUILD, B_STOP, B_PLAY, B_MODS, B_PADS, B_GFX, B_LOGS, B_GUIDE,
       C_FPS = 100, C_RES = 110, C_REN = 120 };

/* cores (0xAARRGGBB, o formato da GDI+) */
#define C_BG     0xFF0D1320
#define C_CARD   0xFF151D2E
#define C_LINE   0xFF27344F
#define C_TEXT   0xFFE9EEF8
#define C_MUTED  0xFF93A0B8
#define C_GOLD   0xFFF6C644
#define C_GOLD2  0xFFE09A1F
#define C_GREEN  0xFF4CC38A
#define C_AMBER  0xFFF0A23B
#define C_RED    0xFFEF6461
#define C_BTN    0xFF223050
#define C_BTNHOT 0xFF2D3F68
#define RGBOF(argb) RGB(((argb) >> 16) & 255, ((argb) >> 8) & 255, (argb) & 255)

static wchar_t g_root[MAX_PATH];        /* raiz do projeto, sem barra no fim */
static wchar_t g_exefs[MAX_PATH], g_romfs[MAX_PATH];      /* onde está o dump da pessoa (config\launcher.ini) */
static HWND g_wnd, g_log;
static HANDLE g_job;                    /* job do build em andamento */
static volatile LONG g_building, g_playing;
static int g_dpi = 96;                  /* pontos por polegada da tela; 96 = escala de 100% */
#define S(x) MulDiv((x), g_dpi, 96)     /* converte uma medida pensada para 100% na medida real desta tela */
static HFONT g_f_title, g_f_h, g_f, g_f_small, g_f_btn, g_f_play, g_mono;
static HBRUSH g_log_brush;
static int g_progress;                  /* 0..100 */
static wchar_t g_stage[64] = L"";       /* etapa do build em andamento ("compile") */
static int g_sel_fps = -1, g_sel_res = -1, g_sel_ren = 0;
static const wchar_t *const k_fps[3] = {L"60", L"120", L"144"};
static const wchar_t *const k_res[3] = {L"1080p", L"1440p", L"4K"};
static const wchar_t *const k_res_val[3] = {L"1.0", L"1.333", L"2.0"};
static const wchar_t *const k_ren[2] = {L"Vulkan", L"OpenGL"};

/* ------------------------------------------------------------------------------------------------ arquivos */
static int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static int file_exists(const wchar_t *rel) {
    wchar_t p[MAX_PATH * 2];
    swprintf(p, MAX_PATH * 2, L"%ls\\%ls", g_root, rel);
    return exists(p);
}
static int in_dir(const wchar_t *dir, const wchar_t *rel) {
    wchar_t p[MAX_PATH * 2];
    if (!dir[0]) return 0;
    swprintf(p, MAX_PATH * 2, L"%ls\\%ls", dir, rel);
    return exists(p);
}

/* A lista do passo 1. state: 0 falta, 1 ok, 2 existe mas não serve. */
typedef struct { const wchar_t *name, *what; int state; wchar_t note[96]; } Item;
static Item g_items[6] = {
    {L"exefs \\ main", L"o código do jogo", 0, L""},
    {L"exefs \\ main.npdm", L"ficha do programa", 0, L""},
    {L"exefs \\ rtld", L"carregador", 0, L""},
    {L"exefs \\ sdk", L"biblioteca do sistema", 0, L""},
    {L"exefs \\ subsdk0", L"biblioteca auxiliar", 0, L""},
    {L"romfs \\ Data", L"imagens, sons, textos", 0, L""},
};
static int g_files_ok, g_tool_ok, g_cargo_ok, g_game_ok;

static void check_main(Item *it) {
    wchar_t p[MAX_PATH * 2];
    unsigned char h[0x60];
    DWORD n = 0;
    swprintf(p, MAX_PATH * 2, L"%ls\\main", g_exefs);
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { it->state = 0; wcscpy(it->note, L"falta"); return; }
    ReadFile(f, h, sizeof h, &n, NULL);
    CloseHandle(f);
    if (n < sizeof h || memcmp(h, "NSO0", 4)) { it->state = 2; wcscpy(it->note, L"não é um executável extraído (criptografado?)"); return; }
    if (memcmp(h + 0x40, k_build_id, 16)) { it->state = 2; wcscpy(it->note, L"outra versão do jogo: precisa ser a 1.0.1"); return; }
    it->state = 1; wcscpy(it->note, L"versão 1.0.1 confere");
}
static void check_files(void) {
    static const wchar_t *const k_rel[4] = {L"main.npdm", L"rtld", L"sdk", L"subsdk0"};
    check_main(&g_items[0]);
    for (int i = 0; i < 4; i++) {
        g_items[i + 1].state = in_dir(g_exefs, k_rel[i]);
        wcscpy(g_items[i + 1].note, g_items[i + 1].state ? L"encontrado" : L"falta");
    }
    g_items[5].state = in_dir(g_romfs, L"Data\\boot.config") && in_dir(g_romfs, L"Data\\Managed\\Metadata\\global-metadata.dat");
    wcscpy(g_items[5].note, g_items[5].state ? L"encontrada" : L"falta");
    g_files_ok = 1;
    for (int i = 0; i < 6; i++) if (g_items[i].state != 1) g_files_ok = 0;
    g_tool_ok = file_exists(WTBUILD_EXE);
    { wchar_t tmp[MAX_PATH]; g_cargo_ok = SearchPathW(NULL, L"cargo.exe", NULL, MAX_PATH, tmp, NULL) != 0; }
    g_game_ok = file_exists(GAME_EXE) && file_exists(L"build\\game.dll");
}

/* ---- config\launcher.ini (onde está o dump, renderizador) e config\graphics.ini (quadros, resolução).
 * Os dois são arquivos de texto "chave = valor". ini_get acha a última linha com a chave; ini_set troca o valor
 * dessa linha e mantém o resto do arquivo byte a byte (os comentários do graphics.ini são o manual dele). */
static char *read_all(const wchar_t *rel, DWORD *size) {
    wchar_t p[MAX_PATH * 2];
    swprintf(p, MAX_PATH * 2, L"%ls\\%ls", g_root, rel);
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    char *b = malloc((size_t)n + 1);
    ReadFile(f, b, n, &got, NULL);
    CloseHandle(f);
    b[got] = 0;
    if (size) *size = got;
    return b;
}
/* começo do VALOR da linha `key = ...` que começa em `line` (ou NULL se a linha é outra coisa) */
static char *ini_value(char *line, const char *key) {
    size_t k = strlen(key);
    while (*line == ' ' || *line == '\t') line++;
    if (strncmp(line, key, k)) return NULL;
    line += k;
    while (*line == ' ' || *line == '\t') line++;
    if (*line != '=') return NULL;
    line++;
    while (*line == ' ' || *line == '\t') line++;
    return line;
}
static int ini_get(const wchar_t *rel, const char *key, wchar_t *out, int cap) {
    char *b = read_all(rel, NULL), *p = b;
    int found = 0;
    out[0] = 0;
    while (p && *p) {
        char *v = ini_value(p, key), *e = p + strcspn(p, "\r\n");
        if (v) {
            char tmp[MAX_PATH * 3];
            size_t n = (size_t)(e - v);
            if (n >= sizeof tmp) n = sizeof tmp - 1;
            memcpy(tmp, v, n); tmp[n] = 0;
            MultiByteToWideChar(CP_UTF8, 0, tmp, -1, out, cap);
            found = 1;
        }
        p = *e ? e + 1 : e;
    }
    free(b);
    return found;
}
static void ini_set(const wchar_t *rel, const char *key, const wchar_t *val) {
    DWORD size = 0, wr;
    char *b = read_all(rel, &size), *p = b, *vs = NULL, *ve = NULL, v8[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, val, -1, v8, sizeof v8, NULL, NULL);
    while (p && *p) {
        char *v = ini_value(p, key), *e = p + strcspn(p, "\r\n");
        if (v) { vs = v; ve = e; }
        p = *e ? e + 1 : e;
    }
    wchar_t path[MAX_PATH * 2], dir[MAX_PATH * 2];
    swprintf(dir, MAX_PATH * 2, L"%ls\\config", g_root);
    CreateDirectoryW(dir, NULL);
    swprintf(path, MAX_PATH * 2, L"%ls\\%ls", g_root, rel);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        if (vs) {
            WriteFile(f, b, (DWORD)(vs - b), &wr, NULL);
            WriteFile(f, v8, (DWORD)strlen(v8), &wr, NULL);
            WriteFile(f, ve, (DWORD)(b + size - ve), &wr, NULL);
        } else {
            if (b) WriteFile(f, b, size, &wr, NULL);
            if (b && size && b[size - 1] != '\n') WriteFile(f, "\n", 1, &wr, NULL);
            WriteFile(f, key, (DWORD)strlen(key), &wr, NULL);
            WriteFile(f, " = ", 3, &wr, NULL);
            WriteFile(f, v8, (DWORD)strlen(v8), &wr, NULL);
            WriteFile(f, "\n", 1, &wr, NULL);
        }
        CloseHandle(f);
    }
    free(b);
}
static void load_settings(void) {
    wchar_t v[MAX_PATH];
    ini_get(L"config\\launcher.ini", "exefs", g_exefs, MAX_PATH);
    ini_get(L"config\\launcher.ini", "romfs", g_romfs, MAX_PATH);
    if (!g_exefs[0] && file_exists(DEFAULT_DUMP L"\\exefs\\main")) swprintf(g_exefs, MAX_PATH, L"%ls\\%ls\\exefs", g_root, DEFAULT_DUMP);
    if (!g_romfs[0] && file_exists(DEFAULT_DUMP L"\\romfs\\Data")) swprintf(g_romfs, MAX_PATH, L"%ls\\%ls\\romfs", g_root, DEFAULT_DUMP);
    if (ini_get(L"config\\launcher.ini", "renderer", v, MAX_PATH)) g_sel_ren = !_wcsicmp(v, L"opengl");
    g_sel_fps = 0; g_sel_res = 0;                     /* sem arquivo: os padrões do jogo (60 quadros, 1080p) */
    if (ini_get(L"config\\graphics.ini", "frame_rate", v, MAX_PATH)) { g_sel_fps = -1; for (int i = 0; i < 3; i++) if (_wtoi(v) == _wtoi(k_fps[i])) g_sel_fps = i; }
    if (ini_get(L"config\\graphics.ini", "resolution_scale", v, MAX_PATH)) { g_sel_res = -1; for (int i = 0; i < 3; i++) if (fabs(_wtof(v) - _wtof(k_res_val[i])) < 0.02) g_sel_res = i; }
}

/* Escolher uma pasta com a janela padrão do Windows (IFileOpenDialog em modo "só pastas"). */
static int pick_folder(const wchar_t *title, wchar_t *out) {
    IFileOpenDialog *d;
    int ok = 0;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return 0;
    DWORD o = 0;
    IFileOpenDialog_GetOptions(d, &o);
    IFileOpenDialog_SetOptions(d, o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    IFileOpenDialog_SetTitle(d, title);
    if (SUCCEEDED(IFileOpenDialog_Show(d, g_wnd))) {
        IShellItem *it;
        if (SUCCEEDED(IFileOpenDialog_GetResult(d, &it))) {
            PWSTR p;
            if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &p))) { wcsncpy(out, p, MAX_PATH - 1); out[MAX_PATH - 1] = 0; CoTaskMemFree(p); ok = 1; }
            IShellItem_Release(it);
        }
    }
    IFileOpenDialog_Release(d);
    return ok;
}
/* A pessoa pode apontar a própria pasta (exefs / romfs) ou a pasta de cima (a do dump): aceitamos as duas. */
static void choose(int romfs) {
    wchar_t p[MAX_PATH], sub[MAX_PATH * 2];
    const wchar_t *probe = romfs ? L"Data\\boot.config" : L"main", *leaf = romfs ? L"romfs" : L"exefs";
    if (!pick_folder(romfs ? L"Onde está a pasta romfs do seu dump? (a que tem a pasta Data dentro)"
                           : L"Onde está a pasta exefs do seu dump? (a que tem o arquivo main dentro)", p)) return;
    swprintf(sub, MAX_PATH * 2, L"%ls\\%ls", p, leaf);
    if (!in_dir(p, probe) && in_dir(sub, probe)) {            /* escolheu a pasta do dump: desce um nível */
        wchar_t other[MAX_PATH * 2];
        wcsncpy(p, sub, MAX_PATH - 1);
        /* e aproveita a pasta irmã, se a outra metade ainda não foi apontada */
        *wcsrchr(sub, L'\\') = 0;
        swprintf(other, MAX_PATH * 2, L"%ls\\%ls", sub, romfs ? L"exefs" : L"romfs");
        if (romfs ? (!g_exefs[0] && in_dir(other, L"main")) : (!g_romfs[0] && in_dir(other, L"Data\\boot.config"))) {
            wcsncpy(romfs ? g_exefs : g_romfs, other, MAX_PATH - 1);
            ini_set(L"config\\launcher.ini", romfs ? "exefs" : "romfs", other);
        }
    } else if (!in_dir(p, probe)) {
        MessageBoxW(g_wnd, romfs ? L"Essa pasta não tem Data\\boot.config dentro.\n\nEscolha a pasta romfs extraída do seu jogo (ou a pasta que contém exefs e romfs)."
                                 : L"Essa pasta não tem o arquivo main dentro.\n\nEscolha a pasta exefs extraída do seu jogo (ou a pasta que contém exefs e romfs).",
                    L"Forest Maze", MB_OK | MB_ICONINFORMATION);
        return;
    }
    wcsncpy(romfs ? g_romfs : g_exefs, p, MAX_PATH - 1);
    ini_set(L"config\\launcher.ini", romfs ? "romfs" : "exefs", p);
    check_files();
    InvalidateRect(g_wnd, NULL, FALSE);
}

/* ------------------------------------------------------------------------------------------------ log */
static void log_append(const wchar_t *s) {
    int len = GetWindowTextLengthW(g_log);
    if (len > 400000) {                  /* não deixa a caixa crescer sem limite: corta a metade antiga */
        SendMessageW(g_log, EM_SETSEL, 0, 200000);
        SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)L"");
        len = GetWindowTextLengthW(g_log);
    }
    SendMessageW(g_log, EM_SETSEL, len, len);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)s);
}
static void log_line(const wchar_t *s) { log_append(s); log_append(L"\r\n"); }

/* ------------------------------------------------------------------------------------------------ ambiente
 * As mesmas variáveis que tools/env.sh e jogar.bat montam: onde estão as DLLs e os cabeçalhos das bibliotecas
 * (SDL3, FFmpeg, Vulkan-Headers, glslang) em %USERPROFILE%\.stella-deps. */
static int first_dir(const wchar_t *pattern, wchar_t *out, size_t cap) {       /* primeira pasta que casa com o padrão */
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int ok = 0;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') {
            wchar_t base[MAX_PATH];
            wcsncpy(base, pattern, MAX_PATH - 1); base[MAX_PATH - 1] = 0;
            wchar_t *slash = wcsrchr(base, L'\\');
            if (slash) *slash = 0;
            swprintf(out, cap, L"%ls\\%ls", base, fd.cFileName);
            ok = 1;
        }
    } while (!ok && FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}
static void prepend_path(const wchar_t *dir) {
    static wchar_t cur[32768], neu[32768];
    GetEnvironmentVariableW(L"PATH", cur, 32768);
    swprintf(neu, 32768, L"%ls;%ls", dir, cur);
    SetEnvironmentVariableW(L"PATH", neu);
}
static void setup_environment(void) {
    wchar_t home[MAX_PATH], deps[MAX_PATH], sdl[MAX_PATH] = L"", ff[MAX_PATH] = L"", pat[MAX_PATH], v[4096];
    if (!GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH)) return;
    swprintf(v, 4096, L"%ls\\.cargo\\bin", home);            /* o cargo (Rust), para compilar o wtbuild na primeira vez */
    if (exists(v)) prepend_path(v);
    swprintf(deps, MAX_PATH, L"%ls\\.stella-deps", home);
    swprintf(pat, MAX_PATH, L"%ls\\sdl3-x\\SDL3-*", deps);
    if (first_dir(pat, sdl, MAX_PATH)) { wcscat(sdl, L"\\x86_64-w64-mingw32"); swprintf(v, 4096, L"%ls\\bin", sdl); prepend_path(v); }
    swprintf(pat, MAX_PATH, L"%ls\\ffmpeg-x\\ffmpeg-*", deps);
    if (first_dir(pat, ff, MAX_PATH)) { swprintf(v, 4096, L"%ls\\bin", ff); prepend_path(v); }
    {   /* o compilador (llvm-mingw instalado pelo winget). O instalador grava a pasta no PATH do usuário, mas um
         * programa aberto antes da instalação (ou por um atalho antigo) não a enxerga: por isso procuramos aqui. */
        wchar_t local[MAX_PATH], pkg[MAX_PATH], ver[MAX_PATH];
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) {
            swprintf(pat, MAX_PATH, L"%ls\\Microsoft\\WinGet\\Packages\\MartinStorsjo.LLVM-MinGW.UCRT*", local);
            if (first_dir(pat, pkg, MAX_PATH)) {
                swprintf(pat, MAX_PATH, L"%ls\\llvm-mingw-*", pkg);
                if (first_dir(pat, ver, MAX_PATH)) { swprintf(v, 4096, L"%ls\\bin", ver); prepend_path(v); }
            }
        }
    }
    /* só o build usa as três abaixo (o clang lê CPATH / LIBRARY_PATH; o wtbuild lê WTBUILD_GLSLANG_LIBS) */
    swprintf(v, 4096, L"%ls\\include;%ls\\include;%ls\\vulkan-headers\\include;%ls\\glslang\\include", sdl, ff, deps, deps);
    SetEnvironmentVariableW(L"CPATH", v);
    swprintf(v, 4096, L"%ls\\lib;%ls\\lib;%ls\\glslang\\lib", sdl, ff, deps);
    SetEnvironmentVariableW(L"LIBRARY_PATH", v);
    {   /* todas as bibliotecas estáticas do glslang, no formato que tools/env.sh passa: caminhos com barras normais */
        static wchar_t libs[16384];
        WIN32_FIND_DATAW fd;
        swprintf(pat, MAX_PATH, L"%ls\\glslang\\lib\\*.a", deps);
        HANDLE h = FindFirstFileW(pat, &fd);
        libs[0] = 0;
        if (h != INVALID_HANDLE_VALUE) {
            do { wchar_t one[MAX_PATH]; swprintf(one, MAX_PATH, L"%ls\\glslang\\lib\\%ls ", deps, fd.cFileName); wcscat(libs, one); } while (FindNextFileW(h, &fd));
            FindClose(h);
            for (wchar_t *p = libs; *p; p++) if (*p == L'\\') *p = L'/';
            wcscat(libs, L"-static -lc++");
            SetEnvironmentVariableW(L"WTBUILD_GLSLANG_LIBS", libs);
        }
    }
}

/* ------------------------------------------------------------------------------------------------ processos */
typedef struct { HANDLE read, process; int which; } Watch;

/* Thread: lê a saída do filho e a manda para a janela; no fim avisa com o código de saída. */
static DWORD WINAPI watch_thread(LPVOID arg) {
    Watch *w = arg;
    char buf[4096];
    DWORD n, code = 0;
    while (w->read && ReadFile(w->read, buf, sizeof buf - 1, &n, NULL) && n) {
        buf[n] = 0;
        int need = MultiByteToWideChar(CP_UTF8, 0, buf, (int)n, NULL, 0);
        wchar_t *ws = malloc(((size_t)need * 2 + 2) * sizeof *ws), *o = ws;
        wchar_t *tmp = malloc(((size_t)need + 1) * sizeof *tmp);
        MultiByteToWideChar(CP_UTF8, 0, buf, (int)n, tmp, need);
        for (int i = 0; i < need; i++) {                 /* a caixa de texto do Windows quer \r\n */
            if (tmp[i] == L'\r') continue;
            if (tmp[i] == L'\n') *o++ = L'\r';
            *o++ = tmp[i];
        }
        *o = 0;
        free(tmp);
        PostMessageW(g_wnd, WM_APP_TEXT, 0, (LPARAM)ws);
    }
    WaitForSingleObject(w->process, INFINITE);
    GetExitCodeProcess(w->process, &code);
    if (w->read) CloseHandle(w->read);
    CloseHandle(w->process);
    PostMessageW(g_wnd, WM_APP_DONE, (WPARAM)w->which, (LPARAM)code);
    free(w);
    return 0;
}

/* Inicia `cmdline` em `cwd`. capture = 1: a saída vem para o log; senão vai para o arquivo `logfile`. */
static int start_process(wchar_t *cmdline, const wchar_t *cwd, int which, int capture, const wchar_t *logfile) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd = NULL, wr = NULL;
    if (capture) {
        if (!CreatePipe(&rd, &wr, &sa, 0)) return 0;
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);      /* a ponta de leitura fica só conosco */
    } else {
        wr = CreateFileW(logfile, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (wr == INVALID_HANDLE_VALUE) return 0;
    }
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = NULL;
    /* CREATE_NO_WINDOW: o filho de console não abre uma janela preta; a janela do JOGO é criada por ele mesmo */
    BOOL ok = CreateProcessW(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, cwd, &si, &pi);
    CloseHandle(wr);
    if (!ok) { if (rd) CloseHandle(rd); return 0; }
    if (which == 0) {                                          /* build: num job, para o Parar levar os clang junto */
        g_job = CreateJobObjectW(NULL, NULL);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
        memset(&li, 0, sizeof li);
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof li);
        AssignProcessToJobObject(g_job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    Watch *w = calloc(1, sizeof *w);
    w->read = rd; w->process = pi.hProcess; w->which = which;
    CloseHandle(CreateThread(NULL, 0, watch_thread, w, 0, NULL));
    return 1;
}
static void run_wait(wchar_t *cmdline) {                       /* um comando curto, esperando terminar, sem janela */
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_root, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 15000);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
}

/* O wtbuild quer UMA pasta com exefs e romfs dentro. Se a pessoa as tem lado a lado, é a pasta de cima. Se estão em
 * lugares diferentes, montamos `dump\` na raiz com duas JUNÇÕES (atalhos de pasta do NTFS: nada é copiado). */
static void dump_dir(wchar_t *out) {
    wchar_t a[MAX_PATH], b[MAX_PATH], cmd[MAX_PATH * 4];
    wcscpy(a, g_exefs); wcscpy(b, g_romfs);
    wchar_t *sa = wcsrchr(a, L'\\'), *sb = wcsrchr(b, L'\\');
    if (sa && sb && !_wcsicmp(sa + 1, L"exefs") && !_wcsicmp(sb + 1, L"romfs")) {
        *sa = 0; *sb = 0;
        if (!_wcsicmp(a, b)) { wcscpy(out, a); return; }
    }
    swprintf(out, MAX_PATH, L"%ls\\dump", g_root);
    CreateDirectoryW(out, NULL);
    swprintf(cmd, MAX_PATH * 4, L"%ls\\exefs", out); RemoveDirectoryW(cmd);      /* numa junção, remove só o atalho */
    swprintf(cmd, MAX_PATH * 4, L"%ls\\romfs", out); RemoveDirectoryW(cmd);
    swprintf(cmd, MAX_PATH * 4, L"cmd /c mklink /J \"%ls\\exefs\" \"%ls\"", out, g_exefs); run_wait(cmd);
    swprintf(cmd, MAX_PATH * 4, L"cmd /c mklink /J \"%ls\\romfs\" \"%ls\"", out, g_romfs); run_wait(cmd);
}

static void do_build(void) {
    static wchar_t cmd[MAX_PATH * 8];
    wchar_t dump[MAX_PATH];
    dump_dir(dump);
    if (g_tool_ok) swprintf(cmd, MAX_PATH * 8, L"\"%ls\\%ls\" setup --dump \"%ls\"", g_root, WTBUILD_EXE, dump);
    else           /* primeira vez num clone novo: compila a ferramenta (Rust) e segue para o build */
        swprintf(cmd, MAX_PATH * 8, L"cmd /c \"cd /d \"%ls\\tools\\wtbuild\" && cargo build --release && cd /d \"%ls\" && \"%ls\\%ls\" setup --dump \"%ls\"\"",
                 g_root, g_root, g_root, WTBUILD_EXE, dump);
    SetWindowTextW(g_log, L"");
    log_line(L"Construindo. A primeira vez leva uns 10 a 15 minutos (a etapa \"compile\" é a longa); as seguintes são rápidas.");
    log_line(cmd);
    g_progress = 0; wcscpy(g_stage, L"começando");
    InterlockedExchange(&g_building, 1);
    if (!start_process(cmd, g_root, 0, 1, NULL)) { InterlockedExchange(&g_building, 0); log_line(L"Não consegui iniciar o build."); }
    InvalidateRect(g_wnd, NULL, FALSE);
}
static void do_stop(void) {
    if (g_job) { TerminateJobObject(g_job, 1); CloseHandle(g_job); g_job = NULL; log_line(L"Build interrompido. Construir de novo continua de onde parou."); }
}
static void do_play(void) {
    wchar_t cmd[MAX_PATH * 3], cwd[MAX_PATH], v[MAX_PATH], logf[MAX_PATH];
    int vulkan = g_sel_ren == 0;
    swprintf(cwd, MAX_PATH, L"%ls\\build\\run", g_root);
    CreateDirectoryW(cwd, NULL);
    swprintf(v, MAX_PATH, L"%ls\\targets\\romfs", g_root);
    SetEnvironmentVariableW(L"WT_ROMFS", v);
    /* Vulkan: o renderizador principal; desenha os personagens corretamente. Ainda tem recursos faltando, e
     * WT_VK_MISSING=warn faz ele avisar no log e seguir em vez de parar. OpenGL: o renderizador herdado; não traduz
     * os shaders dos personagens ("warp shuffle"), que saem como silhuetas pretas. */
    SetEnvironmentVariableW(L"WT_RENDERER", vulkan ? NULL : L"gl");
    SetEnvironmentVariableW(L"WT_VK_MISSING", vulkan ? L"warn" : NULL);
    swprintf(cmd, MAX_PATH * 3, L"\"%ls\\%ls\" \"..\\..\\targets\\exefs\\main.elf\"", g_root, GAME_EXE);
    swprintf(logf, MAX_PATH, L"%ls\\build\\jogar.log", g_root);
    log_line(vulkan ? L"Iniciando o jogo (Vulkan). Log em build\\jogar.log" : L"Iniciando o jogo (OpenGL). Log em build\\jogar.log");
    InterlockedExchange(&g_playing, 1);
    if (!start_process(cmd, cwd, 1, 0, logf)) { InterlockedExchange(&g_playing, 0); log_line(L"Não consegui iniciar o jogo."); }
    InvalidateRect(g_wnd, NULL, FALSE);
}

/* Procura "[i/9] nome" no texto que chegou: move a barra e guarda o nome da etapa. */
static void track_progress(const wchar_t *s) {
    for (const wchar_t *p = s; (p = wcschr(p, L'[')) != NULL; p++) {
        int i = 0, n = 0;
        if (swscanf(p, L"[%d/%d]", &i, &n) == 2 && n > 0 && i >= 1 && i <= n) {
            const wchar_t *ok = wcsstr(p, L": ok"), *name = wcschr(p, L']');
            int done = ok != NULL && ok < p + 40;                              /* "[7/9] compile: ok  6m33s" */
            g_progress = ((i - 1) * 100 + (done ? 100 : 30)) / n;
            if (name) {
                int k = 0;
                name++;
                while (*name == L' ') name++;
                while (name[k] && name[k] != L':' && name[k] != L' ' && name[k] != L'\r' && name[k] != L'\n' && k < 40) k++;
                swprintf(g_stage, 64, L"etapa %d de %d: %.*ls", i, n, k, name);
            }
        }
    }
}
static void open_path(const wchar_t *rel) {
    wchar_t p[MAX_PATH * 2];
    swprintf(p, MAX_PATH * 2, L"%ls\\%ls", g_root, rel);
    ShellExecuteW(g_wnd, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

/* ------------------------------------------------------------------------------------------------ desenho */
static GpGraphics *G;                   /* a GDI+ desenhando no bitmap de memória (só no passe 0) */
static HDC g_dc;                        /* o mesmo bitmap, para os textos (passe 1) */
static int g_pass;
typedef struct { RECT r; int id; } Hit;
static Hit g_hits[64];
static int g_nhits, g_hot, g_down;
static RECT g_log_rect, g_header_rect;

static void fill_rect(float x, float y, float w, float h, ARGB c) {
    GpSolidFill *b; GdipCreateSolidFill(c, &b); GdipFillRectangle(G, (GpBrush *)b, x, y, w, h); GdipDeleteBrush((GpBrush *)b);
}
static GpPath *rr_path(float x, float y, float w, float h, float r) {      /* retângulo de cantos redondos */
    GpPath *p;
    float d = r * 2;
    if (d > w) d = w;
    if (d > h) d = h;
    GdipCreatePath(FillModeAlternate, &p);
    GdipAddPathArc(p, x, y, d, d, 180, 90);
    GdipAddPathArc(p, x + w - d, y, d, d, 270, 90);
    GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0, 90);
    GdipAddPathArc(p, x, y + h - d, d, d, 90, 90);
    GdipClosePathFigure(p);
    return p;
}
static void fill_rr(float x, float y, float w, float h, float r, ARGB c) {
    GpPath *p = rr_path(x, y, w, h, r); GpSolidFill *b;
    GdipCreateSolidFill(c, &b); GdipFillPath(G, (GpBrush *)b, p); GdipDeleteBrush((GpBrush *)b); GdipDeletePath(p);
}
static void grad_rr(float x, float y, float w, float h, float r, ARGB top, ARGB bottom) {
    GpPath *p = rr_path(x, y, w, h, r); GpLineGradient *b; GpRectF rc = {x, y - 1, w, h + 2};
    GdipCreateLineBrushFromRect(&rc, top, bottom, LinearGradientModeVertical, WrapModeTileFlipXY, &b);
    GdipFillPath(G, (GpBrush *)b, p); GdipDeleteBrush((GpBrush *)b); GdipDeletePath(p);
}
static void stroke_rr(float x, float y, float w, float h, float r, ARGB c, float width) {
    GpPath *p = rr_path(x, y, w, h, r); GpPen *pen;
    GdipCreatePen1(c, width, UnitPixel, &pen); GdipDrawPath(G, pen, p); GdipDeletePen(pen); GdipDeletePath(p);
}
static void fill_circle(float cx, float cy, float r, ARGB c) {
    GpSolidFill *b; GdipCreateSolidFill(c, &b); GdipFillEllipse(G, (GpBrush *)b, cx - r, cy - r, r * 2, r * 2); GdipDeleteBrush((GpBrush *)b);
}
static void fill_poly(const GpPointF *pts, int n, ARGB c) {
    GpSolidFill *b; GdipCreateSolidFill(c, &b); GdipFillPolygon(G, (GpBrush *)b, pts, n, FillModeWinding); GdipDeleteBrush((GpBrush *)b);
}
static void lines(const GpPointF *pts, int n, ARGB c, float width) {
    GpPen *pen; GdipCreatePen1(c, width, UnitPixel, &pen);
    GdipSetPenStartCap(pen, LineCapRound); GdipSetPenEndCap(pen, LineCapRound); GdipSetPenLineJoin(pen, LineJoinRound);
    GdipDrawLines(G, pen, pts, n); GdipDeletePen(pen);
}
/* estrela de cinco pontas: dez vértices alternando o raio de fora (R) e o de dentro (r) */
static void star(float cx, float cy, float R, float rot, ARGB c) {
    GpPointF p[10];
    for (int i = 0; i < 10; i++) {
        float a = rot + (float)i * 3.14159265f / 5.0f - 3.14159265f / 2.0f, rad = (i & 1) ? R * 0.45f : R;
        p[i].X = cx + cosf(a) * rad; p[i].Y = cy + sinf(a) * rad;
    }
    fill_poly(p, 10, c);
}
static void text(int x, int y, int w, int h, const wchar_t *s, HFONT f, ARGB c, UINT flags) {
    if (g_pass != 1) return;
    RECT r = {x, y, x + w, y + h};
    SelectObject(g_dc, f);
    SetTextColor(g_dc, RGBOF(c));
    DrawTextW(g_dc, s, -1, &r, flags | DT_NOPREFIX);
}
static void hit(int x, int y, int w, int h, int id) {
    if (g_pass != 0 || g_nhits >= 64) return;
    g_hits[g_nhits].r = (RECT){x, y, x + w, y + h}; g_hits[g_nhits].id = id; g_nhits++;
}
/* kind: 0 comum, 1 principal (dourado), 2 parar */
static void button(int x, int y, int w, int h, int id, const wchar_t *label, int kind, int enabled, HFONT f) {
    int hot = enabled && g_hot == id, down = hot && g_down == id;
    if (g_pass == 0) {
        float r = (float)S(8), yy = (float)(y + (down ? 1 : 0));
        if (!enabled) { fill_rr((float)x, (float)y, (float)w, (float)h, r, 0xFF1A2336); stroke_rr((float)x, (float)y, (float)w, (float)h, r, 0xFF222D45, 1); }
        else if (kind == 1) {
            fill_rr((float)x, yy + (float)S(3), (float)w, (float)h, r, 0x55000000);                 /* sombra */
            grad_rr((float)x, yy, (float)w, (float)h, r, hot ? 0xFFFFD766 : C_GOLD, hot ? 0xFFF0AC2C : C_GOLD2);
            stroke_rr((float)x + 1, yy + 1, (float)w - 2, (float)h - 2, r, 0x66FFFFFF, 1);          /* brilho na borda */
        } else {
            fill_rr((float)x, yy, (float)w, (float)h, r, kind == 2 ? (hot ? 0xFF6B2F35 : 0xFF4A242B) : hot ? C_BTNHOT : C_BTN);
            stroke_rr((float)x, yy, (float)w, (float)h, r, kind == 2 ? 0xFF8A3A40 : 0xFF34466E, 1);
        }
        if (enabled) hit(x, y, w, h, id);
    }
    text(x, y + (down ? 1 : 0), w, h, label, f, !enabled ? 0xFF55617A : kind == 1 ? 0xFF2A1C00 : C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
/* grupo de opções em que uma fica marcada ("60 | 120 | 144") */
static void chips(int x, int y, int w, int h, int base, const wchar_t *const *labels, int n, int sel) {
    int cw = w / n;
    if (g_pass == 0) { fill_rr((float)x, (float)y, (float)w, (float)h, (float)S(8), 0xFF0F1626); stroke_rr((float)x, (float)y, (float)w, (float)h, (float)S(8), C_LINE, 1); }
    for (int i = 0; i < n; i++) {
        int cx = x + i * cw, on = i == sel, hot = g_hot == base + i;
        if (g_pass == 0) {
            if (on) fill_rr((float)cx + 3, (float)y + 3, (float)cw - 6, (float)h - 6, (float)S(6), 0xFF2F4270);
            else if (hot) fill_rr((float)cx + 3, (float)y + 3, (float)cw - 6, (float)h - 6, (float)S(6), 0xFF1B2640);
            hit(cx, y, cw, h, base + i);
        }
        text(cx, y, cw, h, labels[i], on ? g_f_btn : g_f, on ? C_TEXT : C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}
/* cartão de um passo. state: 0 ainda não, 1 é o passo da vez, 2 feito */
static void card(int x, int y, int w, int h, int number, const wchar_t *title, int state) {
    if (g_pass == 0) {
        fill_rr((float)x, (float)y, (float)w, (float)h, (float)S(12), C_CARD);
        stroke_rr((float)x, (float)y, (float)w, (float)h, (float)S(12), state == 1 ? 0xAAF6C644 : C_LINE, state == 1 ? 1.5f : 1.0f);
        if (number) {
            float cx = (float)(x + S(28)), cy = (float)(y + S(27)), r = (float)S(13);
            fill_circle(cx, cy, r, state == 2 ? C_GREEN : state == 1 ? C_GOLD : 0xFF2A3654);
            if (state == 2) { GpPointF p[3] = {{cx - r * 0.45f, cy}, {cx - r * 0.1f, cy + r * 0.38f}, {cx + r * 0.5f, cy - r * 0.35f}}; lines(p, 3, 0xFF0B2A1C, (float)S(2) + 0.5f); }
        }
    }
    if (number && state != 2) { wchar_t n[4]; swprintf(n, 4, L"%d", number); text(x + S(15), y + S(14), S(26), S(26), n, g_f_btn, state == 1 ? 0xFF2A1C00 : C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
    text(x + (number ? S(52) : S(18)), y + S(14), w - S(70), S(26), title, g_f_h, C_TEXT, DT_VCENTER | DT_SINGLELINE);
}

/* Gerador de números "aleatórios" simples e repetível: as estrelas e os pinheiros caem sempre no mesmo lugar. */
static unsigned g_seed;
static float rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return (float)((g_seed >> 8) & 0xFFFF) / 65535.0f; }

static void header(int W, int Hh) {
    if (g_pass == 0) {
        double t = (double)GetTickCount64() / 1000.0;
        GpLineGradient *sky; GpRectF rc = {0, 0, (float)W, (float)Hh};
        GdipCreateLineBrushFromRect(&rc, 0xFF070B1E, 0xFF16405A, LinearGradientModeVertical, WrapModeTileFlipXY, &sky);
        GdipFillRectangle(G, (GpBrush *)sky, 0, 0, (float)W, (float)Hh);
        GdipDeleteBrush((GpBrush *)sky);
        g_seed = 7;
        for (int i = 0; i < 90; i++) {                         /* estrelinhas: o brilho de cada uma oscila no seu ritmo */
            float x = rnd() * (float)W, y = rnd() * (float)Hh * 0.8f, r = 0.6f + rnd() * 1.4f, sp = 0.6f + rnd() * 2.0f, ph = rnd() * 6.28f;
            int a = 60 + (int)(170.0 * (0.5 + 0.5 * sin(t * sp + ph)));
            fill_circle(x, y, r * (float)g_dpi / 96.0f, ((ARGB)a << 24) | 0xFFF4D6);
        }
        for (int i = 0; i < 7; i++) {                          /* algumas estrelas de cinco pontas, girando devagar */
            float x = (0.34f + rnd() * 0.64f) * (float)W, y = (0.1f + rnd() * 0.45f) * (float)Hh, R = (float)S(5) + rnd() * (float)S(7), ph = rnd() * 6.28f;
            int a = 130 + (int)(120.0 * (0.5 + 0.5 * sin(t * 1.3 + ph)));
            star(x, y, R, (float)(t * 0.25) + ph, ((ARGB)a << 24) | 0xF6C644);
        }
        static const ARGB k_tree[3] = {0xFF14463F, 0xFF0E332F, 0xFF09211F};
        for (int layer = 0; layer < 3; layer++) {              /* três fileiras de pinheiros, da mais distante à mais próxima */
            float step = (float)S(34 + layer * 14), x = -step * rnd();
            while (x < (float)W + step) {
                float h = (float)S(34 + layer * 16) * (0.7f + rnd() * 0.6f), w = h * 0.52f, base = (float)Hh + (float)S(2);
                for (int k = 0; k < 3; k++) {                  /* um pinheiro = três triângulos empilhados */
                    float top = base - h + h * 0.27f * (float)k, bot = base - h + h * (0.5f + 0.25f * (float)k), ww = w * (0.55f + 0.225f * (float)k);
                    GpPointF p[3] = {{x, top}, {x - ww / 2, bot}, {x + ww / 2, bot}};
                    fill_poly(p, 3, k_tree[layer]);
                }
                x += step * (0.6f + rnd() * 0.8f);
            }
        }
        {   /* a estrela grande ao lado do título, com um halo */
            float cx = (float)S(62), cy = (float)S(62);
            for (int i = 5; i >= 1; i--) fill_circle(cx, cy, (float)S(20 + i * 7), 0x10F6C644);
            star(cx, cy, (float)S(30), (float)(sin(t * 0.8) * 0.08), C_GOLD2);
            star(cx, cy - (float)S(1), (float)S(26), (float)(sin(t * 0.8) * 0.08), 0xFFFFDD6E);
        }
        fill_rect(0, (float)Hh - 1, (float)W, 1, 0xFF050D0E);
    }
    text(S(112), S(26), W - S(380), S(46), L"Forest Maze", g_f_title, 0xFFFFFFFF, DT_VCENTER | DT_SINGLELINE);
    text(S(114), S(74), W - S(380), S(24), L"Super Mario RPG recompilado para PC, a partir do seu próprio jogo", g_f, 0xFFC9D6EA, DT_VCENTER | DT_SINGLELINE);
    {   /* o estado geral, numa pílula à direita */
        const wchar_t *s = g_building ? L"Construindo…" : g_playing ? L"Jogo aberto" : !g_files_ok ? L"Passo 1: seus arquivos" : !g_game_ok ? L"Passo 2: construir" : L"Pronto para jogar";
        ARGB c = g_building ? C_GOLD : g_playing ? C_GREEN : !g_files_ok || !g_game_ok ? C_AMBER : C_GREEN;
        int pw = S(232), px = W - pw - S(22), py = S(26);
        if (g_pass == 0) { fill_rr((float)px, (float)py, (float)pw, (float)S(32), (float)S(16), 0xB00A1020); stroke_rr((float)px, (float)py, (float)pw, (float)S(32), (float)S(16), (c & 0xFFFFFF) | 0x99000000, 1); fill_circle((float)(px + S(18)), (float)(py + S(16)), (float)S(5), c); }
        text(px + S(32), py, pw - S(40), S(32), s, g_f_btn, C_TEXT, DT_VCENTER | DT_SINGLELINE);
    }
}

static void scene(int W, int H) {
    int m = S(16), hh = S(124), lw = (W - 3 * m) * 54 / 100, rw = W - 3 * m - lw, lx = m, rx = lx + lw + m, y;
    if (g_pass == 0) { g_nhits = 0; fill_rect(0, 0, (float)W, (float)H, C_BG); }
    header(W, hh);
    g_header_rect = (RECT){0, 0, W, hh};

    /* ---- passo 1: os arquivos */
    y = hh + m;
    int row = S(27), h1 = S(86) + 6 * row + S(58);
    card(lx, y, lw, h1, 1, L"Seus arquivos do jogo", g_files_ok ? 2 : 1);
    text(lx + S(18), y + S(46), lw - S(36), S(36), L"O jogo não vem aqui. Extraia o exefs e o romfs da sua própria cópia (versão 1.0.1) e aponte as duas pastas.", g_f_small, C_MUTED, DT_WORDBREAK);
    for (int i = 0; i < 6; i++) {
        Item *it = &g_items[i];
        int ry = y + S(88) + i * row;
        float cx = (float)(lx + S(29)), cy = (float)(ry + row / 2), r = (float)S(8);
        if (g_pass == 0) {
            if (i) fill_rect((float)(lx + S(18)), (float)ry, (float)(lw - S(36)), 1, 0xFF1E2940);
            if (it->state == 1) { fill_circle(cx, cy, r, C_GREEN); GpPointF p[3] = {{cx - r * 0.45f, cy}, {cx - r * 0.1f, cy + r * 0.38f}, {cx + r * 0.5f, cy - r * 0.35f}}; lines(p, 3, 0xFF0B2A1C, (float)S(2)); }
            else if (it->state == 2) { fill_circle(cx, cy, r, C_RED); fill_rect(cx - 1, cy - r * 0.55f, 2, r * 0.65f, 0xFFFFFFFF); fill_rect(cx - 1, cy + r * 0.3f, 2, 2, 0xFFFFFFFF); }
            else { GpPen *pen; GdipCreatePen1(C_AMBER, 1.6f, UnitPixel, &pen); GdipDrawEllipse(G, pen, cx - r + 1, cy - r + 1, r * 2 - 2, r * 2 - 2); GdipDeletePen(pen); }
        }
        text(lx + S(48), ry, S(150), row, it->name, g_mono, C_TEXT, DT_VCENTER | DT_SINGLELINE);
        text(lx + S(200), ry, S(150), row, it->what, g_f_small, C_MUTED, DT_VCENTER | DT_SINGLELINE);
        text(lx + S(340), ry, lw - S(358), row, it->note, g_f_small, it->state == 1 ? C_GREEN : it->state == 2 ? C_RED : C_AMBER, DT_VCENTER | DT_SINGLELINE | DT_RIGHT | DT_END_ELLIPSIS);
    }
    {
        int by = y + h1 - S(50), bw = (lw - S(36) - S(10)) / 2;
        int need_e = g_items[0].state != 1 || g_items[1].state != 1 || g_items[2].state != 1 || g_items[3].state != 1 || g_items[4].state != 1;
        button(lx + S(18), by, bw, S(36), B_EXEFS, g_exefs[0] ? L"Trocar pasta exefs…" : L"Escolher pasta exefs…", need_e, !g_building, g_f_btn);
        button(lx + S(18) + bw + S(10), by, bw, S(36), B_ROMFS, g_romfs[0] ? L"Trocar pasta romfs…" : L"Escolher pasta romfs…", !need_e && g_items[5].state != 1, !g_building, g_f_btn);
    }

    /* ---- passo 2: construir */
    y += h1 + m;
    int h2 = H - y - m;
    card(lx, y, lw, h2, 2, L"Construir", g_game_ok && !g_building ? 2 : g_files_ok ? 1 : 0);
    {
        const wchar_t *s = !g_files_ok ? L"Complete o passo 1 primeiro."
                         : g_building ? L"Traduzindo o código do jogo para o seu processador e compilando. Pode levar de 10 a 15 minutos."
                         : !g_tool_ok && !g_cargo_ok ? L"Falta a ferramenta de build e não achei o Rust (cargo) para compilá-la. Veja o README, seção de requisitos."
                         : g_game_ok ? L"Jogo construído. Construir de novo só refaz o que mudou (por exemplo, depois de atualizar o projeto)."
                         : L"Traduz o código do jogo para o seu processador. Só na primeira vez demora: de 10 a 15 minutos.";
        text(lx + S(18), y + S(46), lw - S(36), S(38), s, g_f_small, C_MUTED, DT_WORDBREAK);
        int py = y + S(92), pw = lw - S(36);
        if (g_pass == 0) {
            fill_rr((float)(lx + S(18)), (float)py, (float)pw, (float)S(10), (float)S(5), 0xFF0F1626);
            int p = g_building ? g_progress : g_game_ok ? 100 : 0;
            if (p > 0) grad_rr((float)(lx + S(18)), (float)py, (float)pw * (float)p / 100.0f, (float)S(10), (float)S(5), g_building ? C_GOLD : C_GREEN, g_building ? C_GOLD2 : 0xFF2F9C68);
        }
        text(lx + S(18), py + S(14), pw, S(20), g_building ? g_stage : L"", g_f_small, C_GOLD, DT_SINGLELINE);
        int by = y + h2 - S(52);
        if (by < py + S(36)) by = py + S(36);
        button(lx + S(18), by, S(190), S(38), B_BUILD, g_game_ok ? L"Construir de novo" : L"Construir", !g_game_ok, g_files_ok && (g_tool_ok || g_cargo_ok) && !g_building && !g_playing, g_f_btn);
        if (g_building) button(lx + S(18) + S(200), by, S(110), S(38), B_STOP, L"Parar", 2, 1, g_f_btn);
    }

    /* ---- passo 3: jogar (coluna da direita) */
    y = hh + m;
    int h3 = S(266);
    card(rx, y, rw, h3, 3, L"Jogar", g_game_ok && g_files_ok && !g_building ? 1 : 0);
    {
        int can = g_game_ok && !g_building && !g_playing, bx = rx + S(18), bw = rw - S(36), by = y + S(52), bh = S(58);
        button(bx, by, bw, bh, B_PLAY, g_playing ? L"Jogo aberto" : L"     JOGAR", 1, can, g_f_play);
        if (g_pass == 0 && can) {                               /* o triângulo de "tocar", desenhado ao lado do texto */
            float cx = (float)(bx + bw / 2 - S(56)), cy = (float)(by + bh / 2 + (g_down == B_PLAY && g_hot == B_PLAY ? 1 : 0)), r = (float)S(11);
            GpPointF p[3] = {{cx - r * 0.7f, cy - r}, {cx - r * 0.7f, cy + r}, {cx + r, cy}};
            fill_poly(p, 3, 0xFF2A1C00);
        }
        int ly = by + bh + S(18), lbl = S(96), ch = S(32);
        text(bx, ly, lbl, ch, L"Quadros/s", g_f_small, C_MUTED, DT_VCENTER | DT_SINGLELINE);
        chips(bx + lbl, ly, bw - lbl, ch, C_FPS, k_fps, 3, g_sel_fps);
        ly += ch + S(10);
        text(bx, ly, lbl, ch, L"Resolução", g_f_small, C_MUTED, DT_VCENTER | DT_SINGLELINE);
        chips(bx + lbl, ly, bw - lbl, ch, C_RES, k_res, 3, g_sel_res);
        ly += ch + S(10);
        text(bx, ly, lbl, ch, L"Renderizador", g_f_small, C_MUTED, DT_VCENTER | DT_SINGLELINE);
        chips(bx + lbl, ly, bw - lbl, ch, C_REN, k_ren, 2, g_sel_ren);
    }

    /* ---- atalhos */
    y += h3 + m;
    {
        int bw = (rw - S(10) * 2) / 3, bh = S(34);
        button(rx, y, bw, bh, B_MODS, L"Mods", 0, 1, g_f_btn);
        button(rx + bw + S(10), y, bw, bh, B_PADS, L"Controles", 0, 1, g_f_btn);
        button(rx + 2 * (bw + S(10)), y, rw - 2 * (bw + S(10)), bh, B_GFX, L"Opções gráficas", 0, 1, g_f_btn);
        y += bh + S(10);
        button(rx, y, bw, bh, B_LOGS, L"Logs", 0, 1, g_f_btn);
        button(rx + bw + S(10), y, rw - bw - S(10), bh, B_GUIDE, L"Guia de mods e traduções", 0, 1, g_f_btn);
        y += bh + m;
    }

    /* ---- detalhes (a caixa de texto com a saída do build fica por cima deste cartão) */
    {
        int hd = H - y - m;
        if (hd < S(60)) hd = S(60);
        card(rx, y, rw, hd, 0, L"Detalhes", 0);
        g_log_rect = (RECT){rx + S(12), y + S(44), rx + rw - S(12), y + hd - S(12)};
    }
}

static void paint(HWND h) {
    PAINTSTRUCT ps;
    RECT rc;
    HDC dc = BeginPaint(h, &ps);
    GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom), old = SelectObject(mem, bmp);
    g_dc = mem;
    GdipCreateFromHDC(mem, &G);
    GdipSetSmoothingMode(G, SmoothingModeAntiAlias);
    g_pass = 0; scene(rc.right, rc.bottom);
    GdipDeleteGraphics(G); G = NULL;                           /* a GDI+ termina antes de a GDI escrever os textos */
    SetBkMode(mem, TRANSPARENT);
    g_pass = 1; scene(rc.right, rc.bottom);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
    EndPaint(h, &ps);
    /* a caixa de log acompanha o lugar que a cena reservou para ela */
    RECT cur; GetWindowRect(g_log, &cur); MapWindowPoints(NULL, h, (POINT *)&cur, 2);
    if (!EqualRect(&cur, &g_log_rect)) MoveWindow(g_log, g_log_rect.left, g_log_rect.top, g_log_rect.right - g_log_rect.left, g_log_rect.bottom - g_log_rect.top, TRUE);
}

static int hit_at(int x, int y) {
    POINT p = {x, y};
    for (int i = g_nhits - 1; i >= 0; i--) if (PtInRect(&g_hits[i].r, p)) return g_hits[i].id;
    return B_NONE;
}
static void command(int id) {
    wchar_t d[MAX_PATH * 2];
    switch (id) {
    case B_EXEFS: choose(0); break;
    case B_ROMFS: choose(1); break;
    case B_BUILD: do_build(); break;
    case B_STOP: do_stop(); break;
    case B_PLAY: do_play(); break;
    case B_MODS:                              /* instalar um mod = copiar a pasta dele para mods\ (guia: docs\MODS.md) */
        swprintf(d, MAX_PATH * 2, L"%ls\\mods", g_root);
        CreateDirectoryW(d, NULL);
        open_path(L"mods");
        break;
    case B_PADS:
        if (!file_exists(L"config\\controllers.ini")) MessageBoxW(g_wnd, L"O arquivo de controles é criado na primeira vez que o jogo abre.\n\nAbra o jogo uma vez e volte aqui.", L"Forest Maze", MB_OK | MB_ICONINFORMATION);
        else open_path(L"config\\controllers.ini");
        break;
    case B_GFX:
        if (!file_exists(L"config\\graphics.ini")) MessageBoxW(g_wnd, L"O arquivo de opções gráficas completo é criado na primeira vez que o jogo abre.\n\nQuadros por segundo e resolução já podem ser escolhidos aqui no launcher.", L"Forest Maze", MB_OK | MB_ICONINFORMATION);
        else open_path(L"config\\graphics.ini");
        break;
    case B_LOGS: swprintf(d, MAX_PATH * 2, L"%ls\\build", g_root); CreateDirectoryW(d, NULL); open_path(L"build"); break;
    case B_GUIDE: open_path(L"docs\\MODS.md"); break;
    default:
        if (id >= C_FPS && id < C_FPS + 3) { g_sel_fps = id - C_FPS; ini_set(L"config\\graphics.ini", "frame_rate", k_fps[g_sel_fps]); }
        else if (id >= C_RES && id < C_RES + 3) { g_sel_res = id - C_RES; ini_set(L"config\\graphics.ini", "resolution_scale", k_res_val[g_sel_res]); }
        else if (id >= C_REN && id < C_REN + 2) { g_sel_ren = id - C_REN; ini_set(L"config\\launcher.ini", "renderer", g_sel_ren ? L"opengl" : L"vulkan"); }
    }
    InvalidateRect(g_wnd, NULL, FALSE);
}

/* O ícone da janela: a mesma estrela dourada, desenhada num bitmap de 32 bits com transparência. */
static HICON make_icon(int size) {
    BITMAPINFO bi;
    void *bits;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = size; bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP color = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0), mask = CreateBitmap(size, size, 1, 1, NULL);
    GpBitmap *b;
    GdipCreateBitmapFromScan0(size, size, size * 4, PixelFormat32bppPARGB, bits, &b);
    GdipGetImageGraphicsContext((GpImage *)b, &G);
    GdipSetSmoothingMode(G, SmoothingModeAntiAlias);
    fill_rr(0, 0, (float)size, (float)size, (float)size * 0.22f, 0xFF10283A);
    star((float)size / 2, (float)size * 0.53f, (float)size * 0.42f, 0, C_GOLD2);
    star((float)size / 2, (float)size * 0.51f, (float)size * 0.36f, 0, 0xFFFFDD6E);
    GdipDeleteGraphics(G); G = NULL;
    GdipDisposeImage((GpImage *)b);
    ICONINFO ii = {TRUE, 0, 0, mask, color};
    HICON ic = CreateIconIndirect(&ii);
    DeleteObject(color); DeleteObject(mask); DeleteDC(dc);
    return ic;
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_wnd = h;
        { HDC dc = GetDC(h); g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(h, dc); }
        { BOOL dark = TRUE; DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark); }      /* barra de título escura */
        g_f_title = CreateFontW(-S(38), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_h = CreateFontW(-S(18), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_small = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_btn = CreateFontW(-S(14), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_f_play = CreateFontW(-S(22), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_mono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
        g_log_brush = CreateSolidBrush(RGBOF(0xFF0F1626));
        g_log = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 0, 0, 10, 10, h, NULL, GetModuleHandleW(NULL), NULL);
        SendMessageW(g_log, WM_SETFONT, (WPARAM)g_mono, TRUE);
        SendMessageW(g_log, EM_SETLIMITTEXT, 0x7ffffffe, 0);
        SetWindowTheme(g_log, L"DarkMode_Explorer", NULL);       /* barra de rolagem escura */
        load_settings();
        check_files();
        log_line(L"Teclado no jogo (com a janela do jogo em foco):");
        log_line(L"  setas = analógico esquerdo    I J K L = direcional");
        log_line(L"  Z X C V = A B X Y    Q E = L R    A S = ZL ZR");
        log_line(L"  Enter = +    Backspace = -    F1 = menu do runtime");
        log_line(L"Controles reconhecidos pelo SDL3 funcionam direto.");
        SetTimer(h, 1, 66, NULL);                                /* 15 vezes por segundo: o piscar das estrelas */
        return 0;
    }
    case WM_TIMER: if (!IsIconic(h)) InvalidateRect(h, &g_header_rect, FALSE); return 0;
    case WM_ACTIVATE: if (LOWORD(wp) != WA_INACTIVE && !g_building) { check_files(); InvalidateRect(h, NULL, FALSE); } return 0;      /* a pessoa pode ter copiado arquivos por fora */
    case WM_ERASEBKGND: return 1;                                /* a cena cobre tudo: apagar antes só faria piscar */
    case WM_PAINT: paint(h); return 0;
    case WM_SIZE: InvalidateRect(h, NULL, FALSE); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO *)lp)->ptMinTrackSize.x = S(1000); ((MINMAXINFO *)lp)->ptMinTrackSize.y = S(700); return 0;
    case WM_CTLCOLORSTATIC:                                      /* a caixa de log (somente leitura) pede as cores aqui */
    case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, RGBOF(0xFFB9C4D9)); SetBkColor((HDC)wp, RGBOF(0xFF0F1626)); return (LRESULT)g_log_brush;
    case WM_MOUSEMOVE: {
        int id = hit_at(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        if (id != g_hot) { g_hot = id; InvalidateRect(h, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE: if (g_hot) { g_hot = 0; InvalidateRect(h, NULL, FALSE); } return 0;
    case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) { SetCursor(LoadCursorW(NULL, g_hot ? IDC_HAND : IDC_ARROW)); return TRUE; } break;
    case WM_LBUTTONDOWN: g_down = hit_at(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); if (g_down) { SetCapture(h); InvalidateRect(h, NULL, FALSE); } return 0;
    case WM_LBUTTONUP: {
        int id = hit_at(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)), was = g_down;
        g_down = 0;
        ReleaseCapture();
        InvalidateRect(h, NULL, FALSE);
        if (was && id == was) command(id);                       /* só vale se soltou em cima do mesmo botão */
        return 0;
    }
    case WM_KEYDOWN: if (wp == VK_RETURN && g_game_ok && !g_building && !g_playing) do_play(); return 0;
    case WM_APP_TEXT: {
        wchar_t *s = (wchar_t *)lp;
        track_progress(s);
        log_append(s);
        free(s);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_APP_DONE: {
        wchar_t t[160];
        if (wp == 0) {
            InterlockedExchange(&g_building, 0);
            if (g_job) { CloseHandle(g_job); g_job = NULL; }
            swprintf(t, 160, lp == 0 ? L"\r\nBuild concluído. Pode jogar." : L"\r\nO build terminou com código %ld. Veja a mensagem acima.", (long)lp);
        } else {
            InterlockedExchange(&g_playing, 0);
            swprintf(t, 160, L"O jogo terminou (código %ld). Log: build\\jogar.log", (long)lp);
        }
        log_line(t);
        check_files();
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_CLOSE:
        if (g_building && MessageBoxW(h, L"Há um build em andamento. Interromper e sair?", L"Forest Maze", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        do_stop();
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show) {
    (void)prev; (void)cmdline;
    /* a raiz do projeto é a pasta deste .exe */
    GetModuleFileNameW(NULL, g_root, MAX_PATH);
    wchar_t *slash = wcsrchr(g_root, L'\\');
    if (slash) *slash = 0;
    SetCurrentDirectoryW(g_root);
    setup_environment();
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);              /* a janela de escolher pasta é um objeto COM */
    GdiplusStartupInput gsi = {1, NULL, FALSE, FALSE};
    ULONG_PTR gtoken;
    GdiplusStartup(&gtoken, &gsi, NULL);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"StellaLauncher";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = make_icon(48); wc.hIconSm = make_icon(16);
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(0, L"StellaLauncher", L"Forest Maze", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1060, 740, NULL, NULL, inst, NULL);
    if (!w) return 1;
    SetWindowPos(w, NULL, 0, 0, S(1060), S(740), SWP_NOMOVE | SWP_NOZORDER);      /* g_dpi foi lido em WM_CREATE */
    ShowWindow(w, show);
    UpdateWindow(w);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    GdiplusShutdown(gtoken);
    CoUninitialize();
    return 0;
}
