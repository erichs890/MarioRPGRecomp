/*
 * launcher.c — janela única para verificar o dump, construir e jogar o stella-recomp.
 *
 * É o equivalente, para este projeto, do launcher do Witch-Time (que é C++ com SDL3 + RmlUi + FreeType). Este aqui
 * é código próprio, em C puro sobre a API do Windows, para não exigir nenhuma biblioteca a mais: os controles
 * (botões, lista, barra de progresso) são os do próprio sistema.
 *
 * Compilar (tools/launcher/build.sh faz isto):
 *     windres launcher.rc -O coff -o launcher.res
 *     clang -O2 -municode -mwindows -static launcher.c launcher.res -o ../../mario-rpg-launcher.exe -lcomctl32
 *
 * O que faz:
 *   - mostra o estado: dump encontrado? ferramenta de build compilada? jogo construído?
 *   - "Construir": roda `wtbuild setup --dump <pasta do dump>` e mostra a saída ao vivo. O wtbuild imprime uma linha
 *     "[i/9] etapa ..." por etapa (verify, convert, tables, lift, compile, link...), que alimenta a barra de progresso.
 *     É retomável: o que já está pronto não é refeito.
 *   - "Jogar": inicia build\mario-rpg-recomp.exe com o ambiente certo (as mesmas variáveis de jogar.bat).
 *   - opções: renderizador, e atalhos para o arquivo de opções gráficas e para os logs.
 *
 * Como um programa de janela conversa com um programa de console (o wtbuild):
 *   CreatePipe cria um "cano"; o processo filho recebe a ponta de escrita como stdout/stderr, e uma thread nossa lê a
 *   outra ponta. A thread NÃO mexe nos controles (só a thread da janela pode): ela manda o texto para a janela com
 *   PostMessage, e a janela o acrescenta à caixa de texto. O filho entra num "job object", para que "Parar" encerre
 *   também os processos que ele criou (o wtbuild dispara vários clang).
 *
 * O launcher acha a pasta do projeto a partir de onde ele próprio está (a raiz do repositório).
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define DUMP_DIR L"0100BC0018138000"
#define GAME_EXE L"build\\mario-rpg-recomp.exe"
#define WTBUILD_EXE L"tools\\wtbuild\\target\\release\\wtbuild.exe"

enum { ID_BUILD = 100, ID_STOP, ID_PLAY, ID_RENDERER, ID_GFX, ID_LOGS, ID_REFRESH, ID_LOG, ID_PROGRESS, ID_STATUS, ID_HELP, ID_MODS, ID_PADS };
#define WM_APP_TEXT (WM_APP + 1)        /* lParam = wchar_t* (malloc) a acrescentar ao log */
#define WM_APP_DONE (WM_APP + 2)        /* wParam = 0 build / 1 jogo; lParam = código de saída */

static wchar_t g_root[MAX_PATH];        /* raiz do projeto, sem barra no fim */
static HWND g_wnd, g_log, g_progress, g_status, g_build, g_stop, g_play, g_renderer;
static HANDLE g_job;                    /* job do build em andamento */
static volatile LONG g_building, g_playing;
static HFONT g_font, g_mono;
static int g_dpi = 96;                 /* pontos por polegada da tela; 96 = escala de 100% */
#define S(x) MulDiv((x), g_dpi, 96)     /* converte uma medida pensada para 100% na medida real desta tela */

static int file_exists(const wchar_t *rel) {
    wchar_t p[MAX_PATH * 2];
    swprintf(p, MAX_PATH * 2, L"%ls\\%ls", g_root, rel);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* Acrescenta texto ao fim da caixa de log (só pela thread da janela). */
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

/* O estado mostrado no topo e quais botões fazem sentido agora. */
static void refresh_status(void) {
    int dump = file_exists(DUMP_DIR L"\\exefs\\main"), tool = file_exists(WTBUILD_EXE), game = file_exists(GAME_EXE) && file_exists(L"build\\game.dll");
    wchar_t t[600];
    swprintf(t, 600, L"Dump (%ls\\exefs + romfs): %ls\r\nFerramenta de build (wtbuild): %ls\r\nJogo construído: %ls",
             DUMP_DIR, dump ? L"encontrado" : L"NÃO encontrado — copie o seu dump para essa pasta",
             tool ? L"pronta" : L"NÃO compilada — rode `cargo build --release` em tools\\wtbuild (README)",
             game ? L"sim (" GAME_EXE L")" : L"ainda não — use Construir");
    SetWindowTextW(g_status, t);
    EnableWindow(g_build, dump && tool && !g_building && !g_playing);
    EnableWindow(g_stop, g_building != 0);
    EnableWindow(g_play, game && !g_building && !g_playing);
}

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

static void do_build(void) {
    wchar_t cmd[MAX_PATH * 3];
    swprintf(cmd, MAX_PATH * 3, L"\"%ls\\%ls\" setup --dump \"%ls\\%ls\"", g_root, WTBUILD_EXE, g_root, DUMP_DIR);
    SetWindowTextW(g_log, L"");
    log_line(L"Construindo. A primeira vez leva uns 10 a 15 minutos (a etapa \"compile\" é a longa); as seguintes são rápidas.");
    log_line(cmd);
    SendMessageW(g_progress, PBM_SETPOS, 0, 0);
    InterlockedExchange(&g_building, 1);
    if (!start_process(cmd, g_root, 0, 1, NULL)) { InterlockedExchange(&g_building, 0); log_line(L"Não consegui iniciar o wtbuild."); }
    refresh_status();
}
static void do_stop(void) {
    if (g_job) { TerminateJobObject(g_job, 1); CloseHandle(g_job); g_job = NULL; log_line(L"Build interrompido. Construir de novo continua de onde parou."); }
}
static void do_play(void) {
    wchar_t cmd[MAX_PATH * 3], cwd[MAX_PATH], v[MAX_PATH], logf[MAX_PATH];
    int vulkan = SendMessageW(g_renderer, CB_GETCURSEL, 0, 0) == 0;       /* a primeira opção da lista é o Vulkan */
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
    refresh_status();
}

/* Procura "[i/9] nome" no texto que chegou e move a barra. */
static void track_progress(const wchar_t *s) {
    for (const wchar_t *p = s; (p = wcschr(p, L'[')) != NULL; p++) {
        int i = 0, n = 0;
        if (swscanf(p, L"[%d/%d]", &i, &n) == 2 && n > 0 && i >= 1 && i <= n) {
            int done = wcsstr(p, L": ok") != NULL && wcsstr(p, L": ok") < p + 40;      /* "[7/9] compile: ok  6m33s" */
            SendMessageW(g_progress, PBM_SETPOS, (WPARAM)(((i - 1) * 100 + (done ? 100 : 30)) / n), 0);
        }
    }
}

/* ------------------------------------------------------------------------------------------------ janela */
static HWND mk(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(wcscmp(cls, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_wnd, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}
static void layout(int W, int H) {
    int m = S(12), bw = S(130), bh = S(32), gap = S(8);
    MoveWindow(g_status, m, m, W - 2 * m, S(62), TRUE);
    int y = m + S(68), x = m;
    MoveWindow(g_build, x, y, bw, bh, TRUE); x += bw + gap;
    MoveWindow(g_stop, x, y, S(80), bh, TRUE); x += S(80) + gap;
    MoveWindow(g_play, x, y, bw, bh, TRUE); x += bw + 3 * gap;
    MoveWindow(GetDlgItem(g_wnd, ID_HELP), x, y + S(7), S(100), S(22), TRUE); x += S(100) + gap;
    MoveWindow(g_renderer, x, y + S(3), S(290), S(200), TRUE);
    y += bh + gap;
    MoveWindow(g_progress, m, y, W - 2 * m, S(16), TRUE);
    y += S(16) + gap;
    MoveWindow(g_log, m, y, W - 2 * m, H - y - m - bh - gap, TRUE);
    y = H - m - bh; x = m;
    MoveWindow(GetDlgItem(g_wnd, ID_GFX), x, y, S(180), bh, TRUE); x += S(180) + gap;
    MoveWindow(GetDlgItem(g_wnd, ID_LOGS), x, y, S(160), bh, TRUE); x += S(160) + gap;
    MoveWindow(GetDlgItem(g_wnd, ID_MODS), x, y, S(130), bh, TRUE); x += S(130) + gap;
    MoveWindow(GetDlgItem(g_wnd, ID_PADS), x, y, S(140), bh, TRUE); x += S(140) + gap;
    MoveWindow(GetDlgItem(g_wnd, ID_REFRESH), x, y, S(110), bh, TRUE);
}
static void open_path(const wchar_t *rel) {
    wchar_t p[MAX_PATH * 2];
    swprintf(p, MAX_PATH * 2, L"%ls\\%ls", g_root, rel);
    ShellExecuteW(g_wnd, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_wnd = h;
        { HDC dc = GetDC(h); g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(h, dc); }
        g_font = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_mono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
        g_status = mk(L"STATIC", L"", 0, 0, 0, 0, 0, ID_STATUS);
        g_build = mk(L"BUTTON", L"Construir", BS_PUSHBUTTON, 0, 0, 0, 0, ID_BUILD);
        g_stop = mk(L"BUTTON", L"Parar", BS_PUSHBUTTON, 0, 0, 0, 0, ID_STOP);
        g_play = mk(L"BUTTON", L"Jogar", BS_DEFPUSHBUTTON, 0, 0, 0, 0, ID_PLAY);
        mk(L"STATIC", L"Renderizador:", 0, 0, 0, 0, 0, ID_HELP);
        g_renderer = mk(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, ID_RENDERER);
        SendMessageW(g_renderer, CB_ADDSTRING, 0, (LPARAM)L"Vulkan (recomendado)");
        SendMessageW(g_renderer, CB_ADDSTRING, 0, (LPARAM)L"OpenGL (personagens saem em silhueta)");
        SendMessageW(g_renderer, CB_SETCURSEL, 0, 0);
        g_progress = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0, 0, 0, 0, h, (HMENU)(INT_PTR)ID_PROGRESS, GetModuleHandleW(NULL), NULL);
        g_log = mk(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 0, 0, 0, 0, ID_LOG);
        SendMessageW(g_log, WM_SETFONT, (WPARAM)g_mono, TRUE);
        SendMessageW(g_log, EM_SETLIMITTEXT, 0x7ffffffe, 0);
        mk(L"BUTTON", L"Opções gráficas (.ini)", BS_PUSHBUTTON, 0, 0, 0, 0, ID_GFX);
        mk(L"BUTTON", L"Abrir pasta de logs", BS_PUSHBUTTON, 0, 0, 0, 0, ID_LOGS);
        mk(L"BUTTON", L"Pasta de mods", BS_PUSHBUTTON, 0, 0, 0, 0, ID_MODS);
        mk(L"BUTTON", L"Controles (.ini)", BS_PUSHBUTTON, 0, 0, 0, 0, ID_PADS);
        mk(L"BUTTON", L"Atualizar", BS_PUSHBUTTON, 0, 0, 0, 0, ID_REFRESH);
        log_line(L"Teclado no jogo (com a janela do jogo em foco):");
        log_line(L"  setas = analógico esquerdo    I J K L = direcional    Z X C V = A B X Y");
        log_line(L"  Q E = L R    A S = ZL ZR    Enter = +    Backspace = -    F1 = menu do runtime");
        log_line(L"Controles reconhecidos pelo SDL3 funcionam direto (config\\controllers.ini).");
        log_line(L"");
        refresh_status();
        return 0;
    }
    case WM_SIZE: layout(LOWORD(lp), HIWORD(lp)); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO *)lp)->ptMinTrackSize.x = S(860); ((MINMAXINFO *)lp)->ptMinTrackSize.y = S(480); return 0;
    case WM_CTLCOLORSTATIC: SetBkMode((HDC)wp, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_BUILD: do_build(); break;
        case ID_STOP: do_stop(); break;
        case ID_PLAY: do_play(); break;
        case ID_GFX: open_path(L"config\\graphics.ini"); break;
        case ID_LOGS: open_path(L"build"); break;
        case ID_MODS: {                      /* instalar um mod = copiar a pasta dele para mods\ (guia: docs\MODS.md) */
            wchar_t d[MAX_PATH * 2];
            swprintf(d, MAX_PATH * 2, L"%ls\\mods", g_root);
            CreateDirectoryW(d, NULL);
            open_path(L"mods");
            break; }
        case ID_PADS: open_path(L"config\\controllers.ini"); break;   /* teclas e icones de botao (button_prompts) */
        case ID_REFRESH: refresh_status(); break;
        }
        return 0;
    case WM_APP_TEXT: {
        wchar_t *s = (wchar_t *)lp;
        track_progress(s);
        log_append(s);
        free(s);
        return 0;
    }
    case WM_APP_DONE: {
        wchar_t t[160];
        if (wp == 0) {
            InterlockedExchange(&g_building, 0);
            if (g_job) { CloseHandle(g_job); g_job = NULL; }
            if (lp == 0) SendMessageW(g_progress, PBM_SETPOS, 100, 0);
            swprintf(t, 160, lp == 0 ? L"\r\nBuild concluído. Pode jogar." : L"\r\nO build terminou com código %ld. Veja a mensagem acima.", (long)lp);
        } else {
            InterlockedExchange(&g_playing, 0);
            swprintf(t, 160, L"O jogo terminou (código %ld). Log: build\\jogar.log", (long)lp);
        }
        log_line(t);
        refresh_status();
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

    INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"StellaLauncher";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(0, L"StellaLauncher", L"Forest Maze — launcher", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 980, 640, NULL, NULL, inst, NULL);
    if (!w) return 1;
    SetWindowPos(w, NULL, 0, 0, S(980), S(640), SWP_NOMOVE | SWP_NOZORDER);      /* g_dpi foi lido em WM_CREATE */
    ShowWindow(w, show);
    UpdateWindow(w);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(w, &m)) continue;       /* Tab entre os botões, Enter no botão padrão */
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
