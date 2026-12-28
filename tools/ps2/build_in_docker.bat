@echo off
REM Compila ctr_ps2.elf usando la imagen oficial Docker de ps2dev (sin compilar el toolchain)
REM Requisito: Docker Desktop instalado y corriendo en Windows.
echo [CTR PS2] Compilando ctr_ps2.elf via ghcr.io/ps2dev/ps2dev:latest ...
docker run --rm -v "%CD%:/src" -w /src ghcr.io/ps2dev/ps2dev:latest make -f Makefile.ps2 %*
if %ERRORLEVEL% neq 0 (
    echo [CTR PS2] Error de compilacion. Revisa la salida arriba.
    exit /b %ERRORLEVEL%
)
echo [CTR PS2] Listo! Generado: ctr_ps2.elf
