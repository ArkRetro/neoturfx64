@echo off
rem build.bat: kof98.z64 on Windows, by running build.sh (Linux) in WSL or,
rem without WSL, in Docker (docs/BUILD.md).
rem
rem   build.bat kof98.zip neogeo.zip
rem
rem WSL: an Ubuntu 24.04 distribution set up once with
rem   wsl -u root -e sh tools/setup_wsl.sh      (from this folder)
rem Docker: Docker Desktop running; the first run builds the image of
rem tools\docker\Dockerfile (toolchain, MAME 0.264: about an hour).
rem The log is build\build.log; kof98.z64 is written in this folder.
setlocal
if "%~2"=="" (
  echo uso: build.bat kof98.zip neogeo.zip
  exit /b 2
)
if not exist "%~f1" ( echo no existe: %~f1 & exit /b 2 )
if not exist "%~f2" ( echo no existe: %~f2 & exit /b 2 )
set "REPO=%~dp0."
set "KOF=%~f1"
set "NEO=%~f2"

if /i "%KOF98_BUILD%"=="docker" goto docker
where wsl >nul 2>nul || goto docker
wsl -e true >nul 2>nul || goto docker

:wsl
echo Compilando en WSL...
for /f "usebackq delims=" %%p in (`wsl -e wslpath -a "%REPO%"`) do set "WREPO=%%p"
for /f "usebackq delims=" %%p in (`wsl -e wslpath -a "%KOF%"`) do set "WKOF=%%p"
for /f "usebackq delims=" %%p in (`wsl -e wslpath -a "%NEO%"`) do set "WNEO=%%p"
wsl -e sh -c "cd \"$1\" && N64_INST=${N64_INST:-/opt/libdragon} MAME_SRC=${MAME_SRC:-/opt/mame0264} ./build.sh \"$2\" \"$3\"" sh "%WREPO%" "%WKOF%" "%WNEO%"
exit /b %errorlevel%

:docker
where docker >nul 2>nul || (
  echo Hace falta WSL ^(Ubuntu 24.04^) o Docker Desktop: docs\BUILD.md
  exit /b 1
)
echo Compilando en Docker...
docker image inspect kof98x64-build >nul 2>nul || (
  docker build -t kof98x64-build -f "%REPO%\tools\docker\Dockerfile" "%REPO%\tools" || exit /b 1
)
set "KDIR=%~dp1."
set "NDIR=%~dp2."
docker run --rm -v "%REPO%:/src" -v "%KDIR%:/roms/a:ro" -v "%NDIR%:/roms/b:ro" -w /src kof98x64-build ./build.sh "/roms/a/%~nx1" "/roms/b/%~nx2"
exit /b %errorlevel%
