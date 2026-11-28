/*
 * desinstalar.c — remove do PC tudo o que foi instalado para o stella-recomp.
 *
 * Compilar (gera um .exe estático, que continua funcionando depois que o
 * próprio compilador for desinstalado):
 *     clang -O2 -static tools/desinstalar/desinstalar.c -o desinstalar-stella.exe
 *
 * Uso:
 *     desinstalar-stella.exe            pergunta antes de cada parte
 *     desinstalar-stella.exe --simular  só mostra os comandos, não executa nada
 *
 * O que remove:
 *   Parte 1 (ferramentas, ~5 GB):
 *     - llvm-mingw (clang/lld), CMake, Ninja          -> winget uninstall
 *     - Rust (rustup, cargo, toolchains)              -> rustup self uninstall + winget
 *     - %USERPROFILE%\.stella-deps (SDL3, FFmpeg dev, Vulkan-Headers, glslang)
 *   Parte 2 (arquivos gerados dentro da pasta do projeto, ~8 GB, opcional):
 *     - build\, targets\, analysis\, reference\, runtime\gen\, e as pastas target\ do cargo
 *
 * O que NUNCA é tocado: o dump do jogo (0100BC0018138000\), o código-fonte e a
 * documentação do projeto, e os programas que já existiam antes (Python, Git, FFmpeg).
 *
 * Observação: targets\romfs contém "hard links" para os arquivos do dump. Apagar
 * um hard link remove só aquele nome; o arquivo original no dump continua lá.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int g_simular = 0;

/* Executa (ou só mostra) um comando do cmd.exe. */
static void rodar(const char *cmd) {
    printf("  > %s\n", cmd);
    if (!g_simular) {
        int r = system(cmd);
        if (r != 0) printf("    (terminou com codigo %d - pode ja ter sido removido)\n", r);
    }
}

/* Apaga uma pasta inteira, se existir. */
static void apagar_pasta(const char *pasta) {
    char cmd[2048];
    DWORD attr = GetFileAttributesA(pasta);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        printf("  (nao existe: %s)\n", pasta);
        return;
    }
    snprintf(cmd, sizeof cmd, "rmdir /s /q \"%s\"", pasta);
    rodar(cmd);
}

static int perguntar(const char *texto) {
    char linha[32];
    printf("%s [s/N] ", texto);
    fflush(stdout);
    if (!fgets(linha, sizeof linha, stdin)) return 0;
    return linha[0] == 's' || linha[0] == 'S';
}

int main(int argc, char **argv) {
    char perfil[MAX_PATH], projeto[MAX_PATH], caminho[2 * MAX_PATH], cmd[4 * MAX_PATH];
    const char *winget[] = {"MartinStorsjo.LLVM-MinGW.UCRT", "Kitware.CMake", "Ninja-build.Ninja"};
    const char *gerados[] = {"build", "targets", "analysis", "reference", "runtime\\gen", "prebuilt", "deps",
                             "tools\\wtbuild\\target", "tools\\lifter-check\\target"};

    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1 && strcmp(argv[1], "--simular") == 0) g_simular = 1;

    if (!GetEnvironmentVariableA("USERPROFILE", perfil, sizeof perfil)) {
        printf("USERPROFILE nao definido; abortando.\n");
        return 1;
    }
    /* A pasta do projeto é a pasta onde este .exe está. */
    GetModuleFileNameA(NULL, projeto, sizeof projeto);
    *strrchr(projeto, '\\') = 0;

    printf("Desinstalador do ambiente stella-recomp%s\n", g_simular ? "  [SIMULACAO: nada sera executado]" : "");
    printf("Pasta do projeto: %s\n\n", projeto);

    /* Trava de segurança: só mexe na pasta do projeto se ela parecer mesmo o projeto. */
    snprintf(caminho, sizeof caminho, "%s\\tools\\stella.py", projeto);
    int eh_projeto = GetFileAttributesA(caminho) != INVALID_FILE_ATTRIBUTES;

    /* ------------------------------------------------------------ parte 1 */
    printf("PARTE 1 - ferramentas instaladas: llvm-mingw (clang), CMake, Ninja, Rust,\n");
    printf("          e a pasta %s\\.stella-deps (SDL3, FFmpeg dev, Vulkan-Headers, glslang).\n", perfil);
    printf("          Python, Git e o seu FFmpeg NAO sao removidos.\n");
    if (g_simular || perguntar("Remover as ferramentas?")) {
        for (int i = 0; i < 3; i++) {
            snprintf(cmd, sizeof cmd, "winget uninstall -e --id %s --disable-interactivity", winget[i]);
            rodar(cmd);
        }
        /* O rustup remove a si mesmo, as toolchains (~\.rustup) e o cargo (~\.cargo). */
        snprintf(cmd, sizeof cmd, "\"%s\\.cargo\\bin\\rustup.exe\" self uninstall -y", perfil);
        rodar(cmd);
        rodar("winget uninstall -e --id Rustlang.Rustup --disable-interactivity");
        snprintf(caminho, sizeof caminho, "%s\\.rustup", perfil);
        apagar_pasta(caminho);
        snprintf(caminho, sizeof caminho, "%s\\.cargo", perfil);
        apagar_pasta(caminho);
        snprintf(caminho, sizeof caminho, "%s\\.stella-deps", perfil);
        apagar_pasta(caminho);
    } else {
        printf("  (pulado)\n");
    }

    /* ------------------------------------------------------------ parte 2 */
    printf("\nPARTE 2 - arquivos GERADOS dentro do projeto (codigo traduzido, objetos, ELFs,\n");
    printf("          copia do Witch-Time): build, targets, analysis, reference, runtime\\gen...\n");
    printf("          O dump (0100BC0018138000) e o codigo/documentacao do projeto ficam.\n");
    if (!eh_projeto) {
        printf("  Este .exe nao esta na pasta do projeto (falta tools\\stella.py): parte 2 ignorada.\n");
    } else if (g_simular || perguntar("Remover os arquivos gerados?")) {
        for (int i = 0; i < (int)(sizeof gerados / sizeof gerados[0]); i++) {
            snprintf(caminho, sizeof caminho, "%s\\%s", projeto, gerados[i]);
            apagar_pasta(caminho);
        }
    } else {
        printf("  (pulado)\n");
    }

    printf("\nPronto. Feche e reabra os terminais para o PATH ser atualizado.\n");
    if (!g_simular) {
        printf("Pressione Enter para sair.");
        getchar();
    }
    return 0;
}
