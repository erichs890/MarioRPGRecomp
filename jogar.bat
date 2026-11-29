@echo off
rem jogar.bat — inicia o jogo recompilado numa janela, sem limite de tempo.
rem
rem Pre-requisito: o pipeline ja ter rodado ate o "link" (existe build\mario-rpg-recomp.exe).
rem
rem Teclado (jogador 1; vale so com a janela do jogo em foco):
rem   setas = direcional analogico esquerdo      I J K L = direcional digital
rem   Z = A    X = B    C = X    V = Y    Q = L    E = R    A = ZL    S = ZR
rem   Enter = +    Backspace = -    F1 = menu de opcoes do runtime
rem Controles reconhecidos pelo SDL3 funcionam direto; os mapeamentos ficam em config\controllers.ini.
rem
rem Renderizador: por enquanto o OpenGL herdado (WT_RENDERER=gl). O Vulkan ainda nao desenha este jogo
rem (docs\STATUS.md). Para tentar o Vulkan: apague a linha "set WT_RENDERER=gl" abaixo.
setlocal
set "RAIZ=%~dp0"

rem As DLLs do SDL3 e do FFmpeg ficam em %USERPROFILE%\.stella-deps (instaladas na preparacao do ambiente).
for /d %%D in ("%USERPROFILE%\.stella-deps\sdl3-x\SDL3-*") do set "PATH=%%D\x86_64-w64-mingw32\bin;%PATH%"
for /d %%D in ("%USERPROFILE%\.stella-deps\ffmpeg-x\ffmpeg-*") do set "PATH=%%D\bin;%PATH%"

if not exist "%RAIZ%build\mario-rpg-recomp.exe" (
    echo Nao achei build\mario-rpg-recomp.exe. Rode antes o pipeline ate o link ^(veja o README^).
    pause
    exit /b 1
)
if not exist "%RAIZ%build\run" mkdir "%RAIZ%build\run"

set "WT_ROMFS=%RAIZ%targets\romfs"
set WT_RENDERER=gl
cd /d "%RAIZ%build\run"
rem O log completo fica em build\jogar.log (util para relatar um problema).
"..\mario-rpg-recomp.exe" "..\..\targets\exefs\main.elf" > "..\jogar.log" 2>&1
echo O jogo terminou com codigo %errorlevel%. Log: build\jogar.log
endlocal
