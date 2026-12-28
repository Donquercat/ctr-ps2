# CTR Native — Port Nativo para PlayStation 2 (640×480)

Este proyecto es una copia de trabajo de `CTR-tools/ctr-native` con un nuevo backend nativo de **PS2SDK** en `platform/ps2/`.

## Qué se implementó en este primer hito (Fases 1–3)

- `platform/ps2/ps2_main.c`: Arranque IOP/SIF, carga de módulos `SIO2MAN`, `PADMAN`, `MCMAN`, `MCSERV`, `LIBSD`, `freesd.irx` y `audsrv.irx` embebidos, detección de ruta base (`host:` / `mass:` / `cdrom0:`) y llamada a `CTR_Main()`.
- `platform/ps2/ps2_platform.c`: Ciclo de vida de plataforma, VSync real por hardware del GS, temporización VBlank y helpers de archivos PS2SDK.
- `platform/ps2/ps2_input.c`: Driver nativo `libpad` (DualShock 2 en modo analógico `0x73` + vibración, mapeo directo al formato PS1).
- `platform/ps2/ps2_renderer.c`: Renderer nativo del **Graphics Synthesizer (`gsKit`)** a **640×480** (`GS_PSM_CT16` doble buffer, sin Z-buffer → ~2.8 MiB de eDRAM libre), escalado 3D real desde `DISPENV` PS1 a `640×480`, caché LRU de TPages (`GS_PSM_T4` / `T8` / `CT16`) y CLUTs (`GS_PSM_CT32` con swizzle CSM1), semitransparencia PS1 en registro `ALPHA` del GS, scissor escalado y `PresentVRAMRect`.
- `platform/native_audio.c`: Backend `audsrv` (44.1 kHz, 16-bit estéreo) bajo `#if defined(CTR_PS2)`.
- `platform/native_memory.c`: Scratchpad de 1 KiB mapeado al **Scratchpad hardware de 16 KiB del Emotion Engine (`0x70000000`)**.
- `Makefile.ps2`: Compilación estándar con `ee-gcc` + `gsKit` + `ps2sdk`.

## Cómo compilar `ctr_ps2.elf`

### Opción A (La más rápida — 2 minutos): Docker Desktop + imagen oficial `ps2dev`
1. Instala **Docker Desktop** en Windows.
2. En esta carpeta (`C:\Users\Ringo\.gemini\antigravity\scratch\ctr-ps2`), ejecuta:
   ```cmd
   tools\ps2\build_in_docker.bat
   ```
   Para modo **480p progresivo**:
   ```cmd
   tools\ps2\build_in_docker.bat PS2_480P=1
   ```

### Opción B: WSL2 Ubuntu
1. En PowerShell como Administrador:
   ```powershell
   wsl --install -d Ubuntu
   ```
2. Dentro de Ubuntu, navega a `/mnt/c/Users/Ringo/.gemini/antigravity/scratch/ctr-ps2` y ejecuta:
   ```bash
   bash tools/ps2/setup_ps2dev_wsl.sh
   ```

## Cómo probar en PCSX2
1. Coloca tu imagen retail NTSC-U (`MODE2/2352`) en `assets/ctr-u.bin` junto a `ctr_ps2.elf`.
2. En PCSX2, habilita **Host Filesystem (`host:`)** apuntando a esta carpeta y ejecuta `ctr_ps2.elf`.

## Siguientes pasos una vez que compile el primer `.ELF`
1. Corregir cualquier ajuste de símbolos/headers reportado por `ee-gcc` en la primera compilación real.
2. Verificar en PCSX2 el arranque, menús, pistas y `StoreFrameBuffer` (captura del menú de pausa `ElimBG`).
3. **Fase 4 (60 FPS):** Portear los parches `USE_60FPS` sobre `game/` y perfilar GTE (optimización VU0 macro mode) + audio (`SPU2`).
