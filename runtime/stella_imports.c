/* [stella] Imports do main de Super Mario RPG (Unity 2021.3 / IL2CPP, nnSdk 14.3.1) que o runtime herdado do
 * Witch-Time não tinha. Registrado por boot.c depois de b3_imports.c (registros posteriores substituem os anteriores).
 *
 * Arquivo PRÓPRIO do stella-recomp (GPL-3.0, como o resto). Cada handler diz o que modela e por que apareceu.
 * Convenção de chamada (AArch64): argumentos inteiros em x0..x7, de ponto flutuante em v0..v7; o retorno vai em x0
 * (ou v0). Um nn::Result igual a 0 significa sucesso.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define D0 (c->v[0].df[0])
#define D1 (c->v[1].df[0])

/* ------------------------------------------------------------------------------------------------------------------
 * nn::os — memória por endereço virtual
 *
 * Primeiro crash do boot depois do nninitStartup: um construtor estático (o alocador de memória virtual da Unity)
 * chama AllocateAddressRegion; sem handler, voltava 0 e o jogo escrevia no "endereço" 0xfffe0.
 *
 * O modelo do console: o jogo RESERVA uma faixa grande de endereços (sem memória por trás) e depois COMPROMETE
 * páginas dentro dela conforme precisa. É exatamente o par MEM_RESERVE / MEM_COMMIT do VirtualAlloc.
 * ------------------------------------------------------------------------------------------------------------------ */

/* bool nn::os::IsVirtualAddressMemoryEnabled()
 * Respondemos FALSO de propósito. Com verdadeiro, o nninitStartup do jogo (main 0x710062de90) chama
 * StandardAllocator::Initialize(nullptr, 0xc8600000) — o modo em que o próprio alocador do SDK reserva endereços — e o
 * alocador do runtime (r2_imports.c) para com "buffer too small". Com falso ele segue o caminho clássico
 * SetMemoryHeapSize + AllocateMemoryBlock, que o runtime já modela. A Unity usa AllocateAddressRegion e companhia de
 * qualquer forma (ela não consulta esta função antes), então as funções abaixo continuam necessárias. */
static void os_IsVirtualAddressMemoryEnabled(Ctx *c) { RET(0); }

/* Result nn::os::AllocateAddressRegion(uintptr_t *outAddress, size_t size) */
static void os_AllocateAddressRegion(Ctx *c) {
    void *p = VirtualAlloc(NULL, (SIZE_T)A1, MEM_RESERVE, PAGE_NOACCESS);
    trace_printf("     os AllocateAddressRegion(%#llx) -> %p\n", (unsigned long long)A1, p);
    if (!p) { fprintf(stderr, "nn::os::AllocateAddressRegion(%#llx): sem espaco de enderecos\n", (unsigned long long)A1); RET(1); return; }
    wr64(A0, (uint64_t)(uintptr_t)p);
    RET(0);
}

/* Result nn::os::FreeAddressRegion(uintptr_t address) — devolve a reserva inteira */
static void os_FreeAddressRegion(Ctx *c) {
    RET(VirtualFree((void *)(uintptr_t)A0, 0, MEM_RELEASE) ? 0 : 1);
}

/* Result nn::os::AllocateMemoryPages(uintptr_t address, size_t size) — compromete páginas (zeradas) na reserva */
static void os_AllocateMemoryPages(Ctx *c) {
    void *p = VirtualAlloc((void *)(uintptr_t)A0, (SIZE_T)A1, MEM_COMMIT, PAGE_READWRITE);
    if (!p) fprintf(stderr, "nn::os::AllocateMemoryPages(%#llx, %#llx): falhou (erro %lu)\n",
                    (unsigned long long)A0, (unsigned long long)A1, GetLastError());
    RET(p ? 0 : 1);
}

/* Result nn::os::FreeMemoryPages(uintptr_t address, size_t size) — descompromete; a reserva continua */
static void os_FreeMemoryPages(Ctx *c) {
    RET(VirtualFree((void *)(uintptr_t)A0, (SIZE_T)A1, MEM_DECOMMIT) ? 0 : 1);
}

/* void nn::os::SetMemoryPermission(uintptr_t address, size_t size, MemoryPermission p)
 * MemoryPermission: 0 = None, 1 = ReadOnly, 2 = WriteOnly, 3 = ReadWrite (cabeçalhos públicos do SDK). */
static void os_SetMemoryPermission(Ctx *c) {
    DWORD old, prot = A2 == 0 ? PAGE_NOACCESS : A2 == 1 ? PAGE_READONLY : PAGE_READWRITE;
    if (!VirtualProtect((void *)(uintptr_t)A0, (SIZE_T)A1, prot, &old))
        trace_printf("     os SetMemoryPermission(%#llx, %#llx, %d): VirtualProtect falhou\n",
                     (unsigned long long)A0, (unsigned long long)A1, (int)A2);
}

/* ------------------------------------------------------------------------------------------------------------------
 * nn::os::detail::InternalCriticalSectionImplByHorizon — a trava mais básica do SDK
 *
 * No nnSdk 14 o SdkRecursiveMutexType (que os construtores estáticos do jogo usam) é código traduzido do próprio sdk
 * (lifter/sdklift_roots.txt) e chama estas funções. No console elas guardam numa palavra de 32 bits o "handle" da
 * thread dona e, havendo disputa, pedem ao kernel para dormir (svc ArbitrateLock). Aqui não há kernel do Switch, então
 * modelamos a mesma palavra no host: 0 = livre, senão o id da thread do Windows que a detém.
 * A contagem de recursão NÃO é nossa: quem conta é o SdkRecursiveMutexType traduzido, que só pergunta
 * IsLockedByCurrentThread antes de entrar.
 * Atalho (igual ao sdkmutex de b3_imports.c): espera girando com Sleep(0) em vez de uma fila de espera.
 * ------------------------------------------------------------------------------------------------------------------ */
static void ics_Initialize(Ctx *c) { wr32(A0, 0); }
static void ics_Enter(Ctx *c) {
    volatile LONG *w = (volatile LONG *)(uintptr_t)A0;
    LONG me = (LONG)GetCurrentThreadId();
    while (InterlockedCompareExchange(w, me, 0) != 0) Sleep(0);
}
static void ics_Leave(Ctx *c) { InterlockedExchange((volatile LONG *)(uintptr_t)A0, 0); }
static void ics_IsLockedByCurrentThread(Ctx *c) { RET(rd32(A0) == (uint32_t)GetCurrentThreadId()); }

static void ics_Ctor(Ctx *c) { wr32(A0, 0); }       /* construtor C1: a palavra começa livre */

/* ------------------------------------------------------------------------------------------------------------------
 * Primeiro lote do nnMain (o player da Unity se apresentando ao sistema). Cada um apareceu no log como
 * "import ... was called without a handler"; sem handler a chamada devolvia 0 e o jogo abortava logo depois.
 * ------------------------------------------------------------------------------------------------------------------ */

/* nn::os::Tick nn::os::GetSystemTickOrdered(): o mesmo relógio de GetSystemTick (nnsdk.c), com a garantia extra de
 * nunca andar para trás entre threads — o QueryPerformanceCounter do Windows já é monotônico. */
#define STELLA_TICK_HZ 19200000ull     /* frequência do contador do Switch; igual ao TICK_HZ de nnsdk.c */
static void os_GetSystemTickOrdered(Ctx *c) {
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    RET((uint64_t)((double)now.QuadPart * (double)STELLA_TICK_HZ / (double)freq.QuadPart));
}

/* pthread_key_*: chaves de dados por thread. A libc do console (musl) guarda um vetor por thread; aqui cada chave é
 * um slot de TLS do Windows. Atalho: o destrutor passado a pthread_key_create não é chamado quando a thread termina. */
static void pt_key_create(Ctx *c) {            /* (pthread_key_t *key, void (*destructor)(void *)) -> 0 */
    DWORD k = TlsAlloc();
    if (k == TLS_OUT_OF_INDEXES) { RET(11 /* EAGAIN */); return; }
    wr32(A0, k);
    RET(0);
}
static void pt_getspecific(Ctx *c) { RET((uint64_t)(uintptr_t)TlsGetValue((DWORD)A0)); }
static void pt_setspecific(Ctx *c) { RET(TlsSetValue((DWORD)A0, (void *)(uintptr_t)A1) ? 0 : 22 /* EINVAL */); }

/* Prioridade de thread. O runtime (os_threads.c) já escolhe prioridades do host; aqui só respondemos de forma coerente.
 * Atalho: ChangeThreadPriority não muda nada e GetThreadPriority devolve sempre a padrão do main.npdm (44). */
static void os_ChangeThreadPriority(Ctx *c) { RET(44); }      /* devolve a prioridade anterior */
static void os_GetThreadPriority(Ctx *c) { RET(44); }

/* nn::time::StandardUserSystemClock::GetSystemClockContext(SystemClockContext *out) -> Result
 * O "contexto" (0x20 bytes: offset + id da fonte) só muda quando o usuário acerta o relógio do console; zeros servem. */
static void time_GetSystemClockContext(Ctx *c) { memset((void *)(uintptr_t)A0, 0, 0x20); RET(0); }

/* nn::fs::SetAllocator(alloc, free), EnableGlobalFileDataCache(buf, size), nn::ro::Initialize():
 * configuram a biblioteca do console; o sistema de arquivos do host (nnfs.c) não precisa de nenhum deles. */
static void nada(Ctx *c) { (void)c; }
static void ret0(Ctx *c) { RET(0); }

/* nn::os::GetHostArgc / GetHostArgv: linha de comando do processo. Um argumento só, o nome do programa. */
static char g_arg0[] = "main";
static char *g_argv[] = {g_arg0, NULL};
static void os_GetHostArgc(Ctx *c) { RET(1); }
static void os_GetHostArgv(Ctx *c) { RET((uint64_t)(uintptr_t)g_argv); }

/* ------------------------------------------------------------------------------------------------------------------
 * libm que o jogo importa do sdk e o runtime não tinha: funções puras, a do host serve.
 * (double entra em v0/v1 e sai em v0; a parte alta do registrador é zerada, como faz uma escrita em d0.)
 * ------------------------------------------------------------------------------------------------------------------ */
#define MATH1(name) static void m_##name(Ctx *c) { double r = name(D0); vzero(&c->v[0]); D0 = r; }
MATH1(acos) MATH1(asin) MATH1(atan) MATH1(cosh) MATH1(sinh) MATH1(tanh)
/* libm que só o código TRADUZIDO DO SDK chama (o jogo não importa estes nomes): o construtor de
 * nn::hid::VibrationConverter, liftado, usa logb. register_imports guarda handlers de nomes não importados para isso. */
MATH1(logb) MATH1(log2) MATH1(exp2) MATH1(log1p) MATH1(expm1) MATH1(cbrt)
static void m_hypot(Ctx *c) { double r = hypot(D0, D1); vzero(&c->v[0]); D0 = r; }
static void m_scalbn(Ctx *c) { double r = scalbn(D0, (int)A0); vzero(&c->v[0]); D0 = r; }      /* (double, int): o int vai em x0 */
static void m_ilogb(Ctx *c) { RET((int64_t)ilogb(D0)); }
static void m_atan2(Ctx *c) { double r = atan2(D0, D1); vzero(&c->v[0]); D0 = r; }
/* double modf(double x, double *iptr): o ponteiro é o primeiro argumento INTEIRO, logo x0 */
static void m_modf(Ctx *c) { double ip, r = modf(D0, &ip); memcpy((void *)(uintptr_t)A0, &ip, sizeof ip); vzero(&c->v[0]); D0 = r; }

/* ------------------------------------------------------------------------------------------------------------------
 * Segundo lote: libc simples (o leitor de boot.config da Unity chama isspace centenas de vezes), funções puras em C.
 * Onde a função do host tem a mesma semântica da musl do console, ela é usada diretamente.
 * ------------------------------------------------------------------------------------------------------------------ */
#include <ctype.h>
#include <malloc.h>
#include <wctype.h>
#define S0 (c->v[0].f[0])
#define STRP(n) ((char *)(uintptr_t)c->x[n])
static void c_isspace(Ctx *c) { int ch = (int)A0; RET(ch == ' ' || (ch >= '\t' && ch <= '\r')); }       /* locale "C" */
static void c_isalpha(Ctx *c) { int ch = (int)A0 | 32; RET(ch >= 'a' && ch <= 'z'); }
static void c_towlower(Ctx *c) { RET((uint32_t)towlower((wint_t)A0)); }
static void c_strlcpy(Ctx *c) {                 /* (dst, src, size) -> strlen(src); sempre termina dst se size > 0 */
    size_t n = strlen(STRP(1)), size = (size_t)A2;
    if (size) { size_t k = n < size - 1 ? n : size - 1; memcpy(STRP(0), STRP(1), k); STRP(0)[k] = 0; }
    RET(n);
}
static void c_strpbrk(Ctx *c) { RET((uint64_t)(uintptr_t)strpbrk(STRP(0), STRP(1))); }
static void c_strtod(Ctx *c) {                  /* (nptr, char **endptr) -> double em v0 */
    char *end; double r = strtod(STRP(0), &end);
    if (A1) wr64(A1, (uint64_t)(uintptr_t)end);
    vzero(&c->v[0]); D0 = r;
}
/* Memória devolvida ao jogo tem de vir do alocador DO JOGO: o main exporta seus próprios malloc / aligned_alloc / free
 * (sobre nn::mem::StandardAllocator), e é esse free que ele chama depois. Uma primeira versão usava _aligned_malloc do
 * host e o jogo parou com "StandardAllocator::Free: ... is not a live block". Mesmo padrão de runtime/libcxx.c. */
#include "image_layout.h"
static uint64_t game_aligned_alloc(Ctx *c, uint64_t align, uint64_t size) {
    uint64_t save[4] = {c->x[1], c->x[2], c->x[3], c->x[30]}, p;
    c->x[0] = align < 16 ? 16 : align; c->x[1] = size ? size : 1;
    call_guest(c, GUEST_BASE + GAME_ALIGNED_ALLOC_OFF);
    p = c->x[0];
    c->x[1] = save[0]; c->x[2] = save[1]; c->x[3] = save[2]; c->x[30] = save[3];
    return p;
}
static void c_strdup(Ctx *c) {
    const char *src = STRP(0);
    size_t n = strlen(src) + 1;
    uint64_t d = game_aligned_alloc(c, 16, n);
    if (d) memcpy((void *)(uintptr_t)d, src, n);
    RET(d);
}
static void c_posix_memalign(Ctx *c) {          /* (void **out, alignment, size) -> 0 ou ENOMEM (12) */
    uint64_t out = A0, p = game_aligned_alloc(c, A1, A2);
    if (!p) { RET(12); return; }
    wr64(out, p); RET(0);
}
/* void *memalign(alignment, size). Quem chama é o coletor de lixo do IL2CPP (Boehm): o "GET_MEM" dele no Switch é
 * memalign(0x1000, bytes) [main 0x62cec0], e é assim que ele obtém o heap gerenciado inteiro. O handler herdado
 * devolvia memória do malloc do Windows: fora do alocador do jogo e com lixo antigo dentro. O GC interpretou o lixo
 * como descritores de objeto e varreu memória até sair do heap do host (HOST EXCEPTION lendo página reservada).
 * HIPÓTESE (não conferida no SDK): no console o memalign do SDK termina no aligned_alloc exportado pelo main, como
 * malloc/free; por isso encaminhamos para ele. */
static void c_memalign(Ctx *c) { RET(game_aligned_alloc(c, A0, A1)); }
/* ------------------------------------------------------------------------------------------------------------------
 * API C do nn::os (nnosXxx). No sdk cada nnosXxx é só um salto para a função C++ de mesmos argumentos (observação do
 * runtime herdado, nnmisc.c), então o handler apenas repassa para o handler do nome C++. Quem usa esta API no jogo é
 * código C de terceiros dentro do player (chamadas a partir de main 0x710106ed98..., perto do nnsslInitialize).
 * FWD procura o handler na primeira chamada; se o nome C++ não tiver handler, para com uma mensagem clara. */
static ImportFn stella_forward(Ctx *c, const char *name) {
    ImportFn f = import_lookup_any(name);
    if (!f) { printf("stella_imports: falta handler para %s (usado por um nnosXxx)\n", name); guest_trap("nnos wrapper without a C++ handler", c->x[30] - 4); }
    return f;
}
#define FWD(fn, target) static void fn(Ctx *c) { static ImportFn f; if (!f) f = stella_forward(c, target); f(c); }
#define NNOS(n) "_ZN2nn2os" n
FWD(nnos_GetCurrentThread, NNOS("16GetCurrentThreadEv"))
FWD(nnos_GetThreadPriority, NNOS("17GetThreadPriorityEPKNS0_10ThreadTypeE"))
FWD(nnos_CreateThread, NNOS("12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi"))
FWD(nnos_StartThread, NNOS("11StartThreadEPNS0_10ThreadTypeE"))
FWD(nnos_WaitThread, NNOS("10WaitThreadEPNS0_10ThreadTypeE"))
FWD(nnos_DestroyThread, NNOS("13DestroyThreadEPNS0_10ThreadTypeE"))
FWD(nnos_GetThreadCoreMask, NNOS("17GetThreadCoreMaskEPiPmPKNS0_10ThreadTypeE"))
FWD(nnos_SetThreadCoreMask, NNOS("17SetThreadCoreMaskEPNS0_10ThreadTypeEim"))
FWD(nnos_SetThreadNamePointer, NNOS("20SetThreadNamePointerEPNS0_10ThreadTypeEPKc"))
FWD(nnos_SleepThread, NNOS("11SleepThreadENS_8TimeSpanE"))
FWD(nnos_InitializeMutex, NNOS("15InitializeMutexEPNS0_9MutexTypeEbi"))
FWD(nnos_FinalizeMutex, NNOS("13FinalizeMutexEPNS0_9MutexTypeE"))
FWD(nnos_LockMutex, NNOS("9LockMutexEPNS0_9MutexTypeE"))
FWD(nnos_UnlockMutex, NNOS("11UnlockMutexEPNS0_9MutexTypeE"))
FWD(nnos_InitializeEvent, NNOS("15InitializeEventEPNS0_9EventTypeEbNS0_14EventClearModeE"))
FWD(nnos_FinalizeEvent, NNOS("13FinalizeEventEPNS0_9EventTypeE"))
FWD(nnos_SignalEvent, NNOS("11SignalEventEPNS0_9EventTypeE"))
FWD(nnos_WaitEvent, NNOS("9WaitEventEPNS0_9EventTypeE"))

/* nnsslInitialize() -> Result. Biblioteca de SSL do sistema; o jogo a inicializa junto com a rede. Não há rede aqui:
 * devolvemos sucesso para a inicialização seguir. As outras nnssl* continuam sem handler de propósito — se o jogo
 * tentar abrir uma conexão de verdade, queremos ver a parada, não fingir. */
static void ssl_Initialize(Ctx *c) { RET(0); }

/* Result nn::vi::GetDisplayVsyncEvent(nn::os::SystemEventType *outEvent, nn::vi::Display *)
 * O jogo recebe um evento que o sistema sinaliza a cada vsync (60 Hz) e o espera numa thread própria para contar
 * quadros. Criamos o evento no modelo do host e o entregamos ao relógio de refresh de display.c.
 * HIPÓTESE: o evento é de limpeza automática (cada espera consome um sinal), como no runtime herdado. */
void os_init_event(uint64_t key, int autoclear);        /* os_threads.c */
void display_set_vsync_event(uint64_t key);             /* display.c */
static void vi_GetDisplayVsyncEvent(Ctx *c) {
    os_init_event(A0, 1);
    display_set_vsync_event(A0);
    RET(0);
}

/* char *getenv(name). No console não há variáveis de ambiente: a resposta normal é NULL (como o handler herdado).
 * Ajuda de DEPURAÇÃO: WT_GUEST_ENV="NOME=valor;OUTRO=valor" no host faz o jogo enxergar essas variáveis. Serve para
 * ligar as opções de diagnóstico que as bibliotecas dentro do jogo já têm (o GC Boehm do IL2CPP lê GC_DONT_GC,
 * GC_PRINT_STATS, GC_INITIAL_HEAP_SIZE...). Sem WT_GUEST_ENV o comportamento é o do console. */
static void c_getenv(Ctx *c) {
    static char buf[1024]; static int init;
    if (!init) { const char *e = getenv("WT_GUEST_ENV"); if (e) snprintf(buf, sizeof buf - 1, "%s", e); init = 1; }
    const char *name = STRP(0);
    size_t n = strlen(name);
    for (char *p = buf; *p; ) {
        char *end = strchr(p, ';');
        if (strncmp(p, name, n) == 0 && p[n] == '=') {
            /* o valor devolvido precisa continuar válido: copiamos para uma gaveta que nunca é liberada */
            static char vals[8][128]; static int used;
            char *v = vals[used++ & 7];
            size_t len = end ? (size_t)(end - (p + n + 1)) : strlen(p + n + 1);
            if (len > 127) len = 127;
            memcpy(v, p + n + 1, len); v[len] = 0;
            printf("[stella] getenv(%s) -> %s (WT_GUEST_ENV)\n", name, v);
            RET((uint64_t)(uintptr_t)v);
            return;
        }
        if (!end) break;
        p = end + 1;
    }
    RET(0);
}
/* ------------------------------------------------------------------------------------------------------------------
 * int stat(const char *path, struct stat *out) — o IL2CPP (camada de arquivos do C#: File.Exists, Directory.Exists...)
 * pergunta por aqui se um caminho existe e de que tipo é [main 0x403a4]. Reaproveitamos os handlers de nn::fs, que já
 * sabem traduzir "rom:/..." para o dump: GetEntryType diz se existe e se é pasta; OpenFile + GetFileSize dão o tamanho.
 * struct stat da musl para AArch64 (0x80 bytes): st_mode em +0x10 (32 bits), st_nlink +0x14, st_size +0x30,
 * st_blksize +0x38, st_blocks +0x40. Os tempos ficam zerados (o romfs não tem datas).
 * Em erro: devolve -1 e errno = ENOENT (2), que é o que o chamador testa. */
static uint64_t call_handler3(Ctx *c, const char *name, uint64_t a0, uint64_t a1, uint64_t a2) {
    ImportFn f = stella_forward(c, name);
    uint64_t save[3] = {c->x[0], c->x[1], c->x[2]}, r;
    c->x[0] = a0; c->x[1] = a1; c->x[2] = a2;
    f(c);
    r = c->x[0];
    c->x[0] = save[0]; c->x[1] = save[1]; c->x[2] = save[2];
    return r;
}
static void c_stat(Ctx *c) {
    uint64_t path = A0, out = A1;
    uint32_t type = 0;                               /* nn::fs::DirectoryEntryType: 0 = pasta, 1 = arquivo */
    uint64_t handle = 0, size = 0;
    uint32_t r = (uint32_t)call_handler3(c, "_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc", (uint64_t)(uintptr_t)&type, path, 0);
    trace_printf("     stat(%s) -> %s\n", (const char *)(uintptr_t)path, r ? "nao existe" : type ? "arquivo" : "pasta");
    if (r) {
        uint64_t e = call_handler3(c, "__errno_location", 0, 0, 0);
        if (e) wr32(e, 2);                           /* ENOENT */
        RET((uint64_t)-1);
        return;
    }
    if (type == 1 && (uint32_t)call_handler3(c, "_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", (uint64_t)(uintptr_t)&handle, path, 1) == 0) {
        call_handler3(c, "_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", (uint64_t)(uintptr_t)&size, handle, 0);
        call_handler3(c, "_ZN2nn2fs9CloseFileENS0_10FileHandleE", handle, 0, 0);
    }
    memset((void *)(uintptr_t)out, 0, 0x80);
    wr32(out + 0x10, type == 1 ? 0100444u : 0040555u);   /* S_IFREG ou S_IFDIR, somente leitura */
    wr32(out + 0x14, 1);
    wr64(out + 0x30, size);
    wr32(out + 0x38, 4096);
    wr64(out + 0x40, (size + 511) / 512);
    RET(0);
}

/* int nn::diag::GetBacktrace(uintptr_t *out, int count) — endereços de retorno da pilha de chamadas atual.
 * A Unity usa para montar o texto de "stack trace" de um log ou exceção. No AArch64 cada função guarda, no início do
 * seu quadro, o par (x29 anterior, x30 de retorno); x29 aponta para esse par, formando uma lista ligada que seguimos.
 * Como o código traduzido mantém x29 e a pilha do jogo iguais aos do console, a lista existe de verdade aqui.
 * Cada passo confere se o endereço é legível, porque um quadro corrompido não pode derrubar o programa. */
static int readable16(uint64_t a) {
    MEMORY_BASIC_INFORMATION mi;
    return a > 0x10000 && !(a & 7) && VirtualQuery((void *)(uintptr_t)a, &mi, sizeof mi) && mi.State == MEM_COMMIT &&
           !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && (uint64_t)(uintptr_t)mi.BaseAddress + mi.RegionSize >= a + 16;
}
static void diag_GetBacktrace(Ctx *c) {
    uint64_t out = A0, fp = c->x[29];
    int max = (int)A1, n = 0;
    if (max > 0) wr64(out + 8ull * n++, c->x[30]);   /* quem chamou GetBacktrace */
    while (n < max && readable16(fp)) {
        uint64_t next = rd64(fp), lr = rd64(fp + 8);
        if (!lr) break;
        wr64(out + 8ull * n++, lr);
        if (next <= fp) break;                       /* a pilha cresce para baixo: o quadro anterior fica acima */
        fp = next;
    }
    RET((uint64_t)n);
}

/* nn::TimeSpan nn::oe::GetProgramTotalActiveTime() — há quanto tempo o programa está em primeiro plano, em
 * nanossegundos. Aqui: tempo desde a primeira chamada (o jogo só usa diferenças). */
static void oe_GetProgramTotalActiveTime(Ctx *c) {
    static LARGE_INTEGER t0, fq;
    LARGE_INTEGER now;
    if (!fq.QuadPart) { QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t0); }
    QueryPerformanceCounter(&now);
    RET((uint64_t)((double)(now.QuadPart - t0.QuadPart) * 1e9 / (double)fq.QuadPart));
}

/* ------------------------------------------------------------------------------------------------------------------
 * setjmp / longjmp do jogo — a explicação do desenho está em rt_stella.h (macro STELLA_SETJMP).
 * Aqui fica a lista de registros de cada thread. Um registro vale enquanto a função do jogo que chamou setjmp estiver
 * viva. Não há aviso quando ela retorna, então a limpeza é feita no setjmp seguinte: a pilha do jogo cresce para
 * BAIXO, logo um registro feito com sp MENOR que o sp atual pertence a uma função que já retornou.
 * (Só comparamos pilhas próximas, 64 MB, para não confundir pilhas diferentes numa thread que troca de fibra.) */
#include "rt_ext.h"
static _Thread_local StellaJmp **t_jmps;
static _Thread_local int t_jmp_n, t_jmp_cap;
int os_gc_in_host(void);            /* os_threads.c */
void os_gc_leave_host(void);

StellaJmp *stella_jmp_record(Ctx *c) {
    uint64_t buf = c->x[0], sp = c->x[31];
    int keep = 0;
    for (int i = 0; i < t_jmp_n; i++) {
        StellaJmp *r = t_jmps[i];
        int dead = r->buf == buf || (r->x[12] < sp && sp - r->x[12] < (64ull << 20));
        if (dead) _aligned_free(r); else t_jmps[keep++] = r;
    }
    t_jmp_n = keep;
    if (t_jmp_n == t_jmp_cap) t_jmps = realloc(t_jmps, (size_t)(t_jmp_cap = t_jmp_cap ? t_jmp_cap * 2 : 16) * sizeof *t_jmps);
    StellaJmp *r = _aligned_malloc(sizeof *r, 16);
    memset(r, 0, sizeof *r);
    r->buf = buf;
    for (int i = 0; i < 12; i++) r->x[i] = c->x[19 + i];
    r->x[12] = sp;
    for (int i = 0; i < 8; i++) r->d[i] = c->v[8 + i].d[0];
    r->in_import = c->in_import;
    r->import_from = c->import_from;
    t_jmps[t_jmp_n++] = r;
    return r;
}
void stella_jmp_landed(Ctx *c, StellaJmp *r) {
    for (int i = 0; i < 12; i++) c->x[19 + i] = r->x[i];
    c->x[31] = r->x[12];
    for (int i = 0; i < 8; i++) { c->v[8 + i].d[0] = r->d[i]; c->v[8 + i].d[1] = 0; }
    c->x[0] = r->value;
    c->in_import = r->in_import;
    c->import_from = r->import_from;
    /* o longjmp saiu de dentro de um handler (o do próprio longjmp) sem passar pelo fim dele: para o coletor de lixo
     * a thread ainda constava como "dentro do host". Voltamos a código do jogo, então desfazemos isso aqui. */
    if (os_gc_in_host()) os_gc_leave_host();
}
/* void longjmp(jmp_buf buf, int value) — não retorna. */
static void c_longjmp(Ctx *c) {
    uint64_t buf = A0;
    for (int i = t_jmp_n - 1; i >= 0; i--) {
        StellaJmp *r = t_jmps[i];
        if (r->buf != buf) continue;
        r->value = (uint32_t)A1 ? (uint32_t)A1 : 1;      /* longjmp(buf, 0) faz o setjmp devolver 1 (regra do C) */
        longjmp(r->host, 1);
    }
    printf("stella_imports: longjmp para um jmp_buf (%llx) sem setjmp ativo nesta thread\n", (unsigned long long)buf);
    guest_trap("longjmp without an active setjmp", c->x[30] - 4);
}

/* std::chrono::system_clock::now() (libc++): devolve um time_point cujo valor e o numero de MICROSSEGUNDOS desde
 * 1970-01-01 UTC, num inteiro de 64 bits (em x0). FILETIME do Windows conta intervalos de 100 ns desde 1601-01-01. */
static void chrono_system_clock_now(Ctx *c) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    RET((t - 116444736000000000ull) / 10);
}
static void c_puts(Ctx *c) { printf("[jogo] %s\n", STRP(0)); RET(0); }
static void c_fputc(Ctx *c) { putchar((int)A0); RET(A0 & 0xff); }
static void m_ldexp(Ctx *c) { double r = ldexp(D0, (int)A0); vzero(&c->v[0]); D0 = r; }
#define MATHF1(name) static void m_##name(Ctx *c) { float r = name(S0); vzero(&c->v[0]); S0 = r; }
MATHF1(ceilf) MATHF1(fabsf) MATHF1(floorf) MATHF1(nearbyintf)
static void m_ldexpf(Ctx *c) { float r = (float)ldexp((double)S0, (int)A0); vzero(&c->v[0]); S0 = r; }
/* lrand48 / srand48: gerador congruente linear de 48 bits da especificação POSIX (a = 0x5DEECE66D, c = 0xB). */
static uint64_t g_rand48 = 0x1234ABCD330Eull;
static void c_srand48(Ctx *c) { g_rand48 = ((A0 & 0xffffffffull) << 16) | 0x330E; }
static void c_lrand48(Ctx *c) { g_rand48 = (g_rand48 * 0x5DEECE66Dull + 0xB) & 0xFFFFFFFFFFFFull; RET(g_rand48 >> 17); }
/* ordem de bytes de rede (big-endian) */
static void c_swap32(Ctx *c) { RET(bswap32((uint32_t)A0)); }
static void c_swap16(Ctx *c) { RET((uint16_t)((A0 >> 8 & 0xff) | (A0 << 8 & 0xff00))); }
/* __udivti3: divisão sem sinal de 128 bits (compiler-rt). Dividendo em x1:x0, divisor em x3:x2, quociente em x1:x0. */
static void c_udivti3(Ctx *c) {
    unsigned __int128 a = ((unsigned __int128)c->x[1] << 64) | c->x[0], b = ((unsigned __int128)c->x[3] << 64) | c->x[2];
    unsigned __int128 q = b ? a / b : 0;
    c->x[0] = (uint64_t)q; c->x[1] = (uint64_t)(q >> 64);
}
/* fenv: o modo de arredondamento do host fica como está (arredondar para o mais próximo, o padrão dos dois lados) */
/* API em C do SDK para nn::Result (um u32: módulo nos 9 bits baixos, descrição nos 13 seguintes; 0 = sucesso) */
static void r_IsSuccess(Ctx *c) { RET((uint32_t)A0 == 0); }
static void r_IsFailure(Ctx *c) { RET((uint32_t)A0 != 0); }
static void r_GetModule(Ctx *c) { RET((uint32_t)A0 & 0x1ff); }
static void r_GetDescription(Ctx *c) { RET(((uint32_t)A0 >> 9) & 0x1fff); }

/* nn::fs::GetRamDiskBufferSize(size_t ramDiskSize) -> tamanho do buffer de trabalho. boot.config traz
 * ram-disk-space-size=0. HIPÓTESE (sem o SDK para conferir): tamanho pedido + uma margem de metadados. */
static void fs_GetRamDiskBufferSize(Ctx *c) { RET(A0 + 0x4000); }
/* nn::diag::detail::NotNullImpl(uintptr_t p): usado por macros de assert do SDK. HIPÓTESE: devolve se p != 0
 * (com o stub devolvendo 0 o jogo chamava AbortImpl em seguida, main 0x710062e814). */
static void diag_NotNullImpl(Ctx *c) { RET(A0 != 0); }

/* ------------------------------------------------------------------------------------------------------------------
 * Terceiro lote: o que o nnMain pede antes de montar o romfs.
 * ------------------------------------------------------------------------------------------------------------------ */
/* nn::socket::Initialize(void *pool, size_t poolSize, size_t allocPoolSize, int concurrency) -> Result.
 * A Unity inicializa a rede sempre; o jogo é offline. Sucesso, sem fazer nada. */
/* char *setlocale(int category, const char *locale): só existe o locale "C". */
static char g_locale_c[] = "C";
static void c_setlocale(Ctx *c) { RET((uint64_t)(uintptr_t)g_locale_c); }
/* bool nn::fs::IsMounted(const char *name)
 * O trace mostra a ordem real: o nnMain chama MountRom("rom", ...) cedo (main 0x710062e0bc) e, mais tarde, a camada
 * de arquivos da Unity pergunta IsMounted("rom") antes de abrir "rom:/Data/Managed/Metadata/global-metadata.dat".
 * Com "não" o libil2cpp desistia: "ERROR: Could not open rom:/...". O runtime (nnfs.c) não exporta a tabela de
 * montagens, então por ora: "rom" está sempre montado (o MountRom do runtime não falha), o resto não.
 * A FAZER quando o save for implementado: consultar as montagens de verdade. */
static void fs_IsMounted(Ctx *c) {
    int yes = !strcmp(STRP(0), "rom");
    trace_printf("     fs IsMounted(\"%s\") -> %d\n", STRP(0), yes);
    RET(yes);
}
/* open / write POSIX da musl: a Unity escreve o log do player num descritor. Não há arquivos POSIX aqui:
 * open falha (-1) e write em 1/2 (stdout/stderr) vai para o nosso console. */
static void c_open(Ctx *c) {
    /* visto no boot: open("/dev/stdout", O_RDWR) — a Unity abre o próprio stdout para o log do player e aborta se falhar */
    int fd = !strcmp(STRP(0), "/dev/stdout") ? 1 : !strcmp(STRP(0), "/dev/stderr") ? 2 : -1;
    trace_printf("     open(\"%s\", %#x) -> %d\n", STRP(0), (unsigned)A1, fd);
    RET((uint64_t)(int64_t)fd);
}
static void c_write(Ctx *c) {
    if (A0 == 1 || A0 == 2) { fwrite((void *)(uintptr_t)A1, 1, (size_t)A2, stdout); RET(A2); }
    else RET((uint64_t)-1);
}

/* ------------------------------------------------------------------------------------------------------------------
 * Quarto lote: o que o IL2CPP pede ao iniciar o coletor de lixo (GC).
 * ------------------------------------------------------------------------------------------------------------------ */
/* int clock_gettime(clockid_t id, struct timespec *ts): ts = {int64 segundos, int64 nanossegundos}.
 * CLOCK_REALTIME (0) = relógio de parede; os demais (MONOTONIC = 1, ...) = tempo desde o início, monotônico. */
static void c_clock_gettime(Ctx *c) {
    uint64_t ts = A1;
    if ((int)A0 == 0) {
        FILETIME ft; GetSystemTimeAsFileTime(&ft);                         /* unidades de 100 ns desde 1601 */
        uint64_t t = (((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - 116444736000000000ull;
        wr64(ts, t / 10000000ull); wr64(ts + 8, (t % 10000000ull) * 100);
    } else {
        LARGE_INTEGER now, freq;
        QueryPerformanceCounter(&now); QueryPerformanceFrequency(&freq);
        wr64(ts, (uint64_t)(now.QuadPart / freq.QuadPart));
        wr64(ts + 8, (uint64_t)((now.QuadPart % freq.QuadPart) * 1000000000ll / freq.QuadPart));
    }
    RET(0);
}
/* int _setjmp(jmp_buf env)
 * O GC (Boehm) chama setjmp só para DESPEJAR os registradores numa área que ele depois varre atrás de ponteiros para
 * objetos. Numa recompilação os registradores do jogo vivem em Ctx (memória do host, que o GC não vê), então este
 * handler faz exatamente o que o GC espera: copia os registradores preservados (x19..x30, sp, d8..d15, o layout do
 * jmp_buf da musl em AArch64) para o buffer do jogo e devolve 0.
 * LIMITAÇÃO: longjmp de volta para cá não é suportado (o runtime tem outro mecanismo para o setjmp do código do SDK,
 * sdklift_rt.c). Se o jogo chamar longjmp com um buffer destes, vai aparecer como import sem handler. */
static void c_setjmp_spill(Ctx *c) {
    uint64_t env = A0;
    for (int i = 0; i < 12; i++) wr64(env + 8 * (uint64_t)i, c->x[19 + i]);
    wr64(env + 96, c->x[31]);
    for (int i = 0; i < 8; i++) wr64(env + 104 + 8 * (uint64_t)i, c->v[8 + i].d[0]);
    RET(0);
}

static const ImportDef stella_imports[] = {
    {"_ZN2nn2os29IsVirtualAddressMemoryEnabledEv", os_IsVirtualAddressMemoryEnabled},
    {"_ZN2nn2os21AllocateAddressRegionEPmm", os_AllocateAddressRegion},
    {"_ZN2nn2os17FreeAddressRegionEm", os_FreeAddressRegion},
    {"_ZN2nn2os19AllocateMemoryPagesEmm", os_AllocateMemoryPages},
    {"_ZN2nn2os15FreeMemoryPagesEmm", os_FreeMemoryPages},
    {"_ZN2nn2os19SetMemoryPermissionEmmNS0_16MemoryPermissionE", os_SetMemoryPermission},
#define ICS(n) "_ZN2nn2os6detail36InternalCriticalSectionImplByHorizon" n
    {ICS("10InitializeEv"), ics_Initialize}, {ICS("5EnterEv"), ics_Enter}, {ICS("5LeaveEv"), ics_Leave},
    {"_ZNK2nn2os6detail36InternalCriticalSectionImplByHorizon23IsLockedByCurrentThreadEv", ics_IsLockedByCurrentThread},
    {ICS("C1Ev"), ics_Ctor}, {ICS("C2Ev"), ics_Ctor},
    {"_ZN2nn2os20GetSystemTickOrderedEv", os_GetSystemTickOrdered},
    {"pthread_key_create", pt_key_create}, {"pthread_getspecific", pt_getspecific}, {"pthread_setspecific", pt_setspecific},
    {"_ZN2nn2os20ChangeThreadPriorityEPNS0_10ThreadTypeEi", os_ChangeThreadPriority},
    {"_ZN2nn2os17GetThreadPriorityEPKNS0_10ThreadTypeE", os_GetThreadPriority},
    {"_ZN2nn4time23StandardUserSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", time_GetSystemClockContext},
    {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", nada},
    {"_ZN2nn2fs25EnableGlobalFileDataCacheEPvm", ret0},
    {"_ZN2nn2ro10InitializeEv", nada},
    {"_ZN2nn2os11GetHostArgcEv", os_GetHostArgc}, {"_ZN2nn2os11GetHostArgvEv", os_GetHostArgv},
    {"logb", m_logb}, {"log2", m_log2}, {"exp2", m_exp2}, {"log1p", m_log1p}, {"expm1", m_expm1}, {"cbrt", m_cbrt},
    {"hypot", m_hypot}, {"scalbn", m_scalbn}, {"ilogb", m_ilogb},
    {"isspace", c_isspace}, {"isalpha", c_isalpha}, {"towlower", c_towlower}, {"strlcpy", c_strlcpy},
    {"strpbrk", c_strpbrk}, {"strtod", c_strtod}, {"strdup", c_strdup}, {"posix_memalign", c_posix_memalign}, {"memalign", c_memalign},
    {"nnosGetCurrentThread", nnos_GetCurrentThread}, {"nnosGetThreadPriority", nnos_GetThreadPriority},
    {"nnosCreateThread", nnos_CreateThread}, {"nnosStartThread", nnos_StartThread}, {"nnosWaitThread", nnos_WaitThread},
    {"nnosDestroyThread", nnos_DestroyThread}, {"nnosGetThreadCoreMask", nnos_GetThreadCoreMask},
    {"nnosSetThreadCoreMask", nnos_SetThreadCoreMask}, {"nnosSetThreadNamePointer", nnos_SetThreadNamePointer},
    {"nnosSleepThread", nnos_SleepThread}, {"nnosInitializeMutex", nnos_InitializeMutex}, {"nnosFinalizeMutex", nnos_FinalizeMutex},
    {"nnosLockMutex", nnos_LockMutex}, {"nnosUnlockMutex", nnos_UnlockMutex}, {"nnosInitializeEvent", nnos_InitializeEvent},
    {"nnosFinalizeEvent", nnos_FinalizeEvent}, {"nnosSignalEvent", nnos_SignalEvent}, {"nnosWaitEvent", nnos_WaitEvent},
    {"nnsslInitialize", ssl_Initialize}, {"getenv", c_getenv}, {"stat", c_stat}, {"_ZNSt3__16chrono12system_clock3nowEv", chrono_system_clock_now}, {"longjmp", c_longjmp},
    {"_ZN2nn4diag12GetBacktraceEPmi", diag_GetBacktrace}, {"_ZN2nn2oe25GetProgramTotalActiveTimeEv", oe_GetProgramTotalActiveTime},
    {"_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE", vi_GetDisplayVsyncEvent},
    {"puts", c_puts}, {"fputc", c_fputc}, {"ldexp", m_ldexp}, {"ldexpf", m_ldexpf},
    {"ceilf", m_ceilf}, {"fabsf", m_fabsf}, {"floorf", m_floorf}, {"nearbyintf", m_nearbyintf},
    {"srand48", c_srand48}, {"lrand48", c_lrand48},
    {"htonl", c_swap32}, {"ntohl", c_swap32}, {"htons", c_swap16}, {"ntohs", c_swap16},
    {"nnsocketInetHtonl", c_swap32}, {"nnsocketInetNtohl", c_swap32}, {"nnsocketInetHtons", c_swap16}, {"nnsocketInetNtohs", c_swap16},
    {"__udivti3", c_udivti3},
    {"fegetenv", ret0}, {"fesetenv", ret0}, {"fesetround", ret0},
    {"nnResultIsSuccess", r_IsSuccess}, {"nnResultIsFailure", r_IsFailure},
    {"nnResultGetModule", r_GetModule}, {"nnResultGetDescription", r_GetDescription},
    {"_ZN2nn2fs20GetRamDiskBufferSizeEm", fs_GetRamDiskBufferSize},
    {"_ZN2nn4diag6detail11NotNullImplEm", diag_NotNullImpl},
    {"_ZN2nn6socket10InitializeEPvmmi", ret0}, {"setlocale", c_setlocale}, {"_ZN2nn2fs9IsMountedEPKc", fs_IsMounted},
    {"open", c_open}, {"write", c_write},
    {"clock_gettime", c_clock_gettime}, {"_setjmp", c_setjmp_spill},
    {"acos", m_acos}, {"asin", m_asin}, {"atan", m_atan}, {"atan2", m_atan2},
    {"cosh", m_cosh}, {"sinh", m_sinh}, {"tanh", m_tanh}, {"modf", m_modf},
};

void register_stella_imports(void) {
    register_imports(stella_imports, (int)(sizeof stella_imports / sizeof stella_imports[0]));
}
