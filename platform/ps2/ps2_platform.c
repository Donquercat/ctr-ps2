/*
 * PlayStation 2 platform lifecycle, VBlank pacing, and filesystem helpers.
 * Replaces platform/native_platform.c (SDL3) with native PS2SDK / GS VSync.
 */

#include <platform.h>
#include <macros.h>

#include "platform/native_audio.h"
#include "platform/native_gpu.h"
#include "platform/native_input.h"
#include "platform/native_log.h"
#include "platform/native_perf.h"
#include "platform/native_renderer.h"

#include <kernel.h>
#include <timer.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Forward declarations from ps2_renderer.c */
void PS2Renderer_WaitVSync(void);
void PS2Renderer_ApplyDispBufferFromISR(void);
void PS2Renderer_WaitPendingFlip(void);

int g_dbg_polygonSelected = 0;

extern int g_cfg_bilinearFiltering;
extern int g_dbg_emulatorPaused;
extern int g_dbg_texturelessMode;
extern int g_dbg_wireframeMode;
extern int g_windowHeight;
extern int g_windowWidth;

global_variable int s_platformInitialized = 0;
global_variable int s_platformBeginScene = 0;
global_variable int s_pinnedVramDisplayFrames = 0;
global_variable int s_pinnedVramDisplayCustomRect = 0;
global_variable int s_pinnedVramDisplayX = 0;
global_variable int s_pinnedVramDisplayY = 0;
global_variable int s_pinnedVramDisplayW = 0;
global_variable int s_pinnedVramDisplayH = 0;
global_variable int s_nativeVBlankCount = 0;

/* Hardware PS2 VBlank Start interrupt (INTC_VBLANK_S, 59.94 Hz) for true PS1-style background VBlank counting */
global_variable volatile s32 s_hwVBlankCount = 0;
global_variable volatile s32 s_waitingForVBlank = 0;
global_variable s32 s_vblankSemaId = -1;
global_variable s32 s_vblankHandlerId = -1;
global_variable s32 s_emittedHWVBlanks = 0;
global_variable int s_vblankTimerReady = 0;

internal int PS2_VBlankISR(int cause)
{
	(void)cause;
	s_hwVBlankCount++;
	PS2Renderer_ApplyDispBufferFromISR();
	if (s_waitingForVBlank)
	{
		s_waitingForVBlank = 0;
		iSignalSema(s_vblankSemaId);
	}
	ExitHandler();
	return 0;
}

internal void PS2_InitVBlankISR(void)
{
	if (s_vblankHandlerId >= 0)
	{
		return;
	}
	ee_sema_t sema;
	memset(&sema, 0, sizeof(sema));
	sema.init_count = 0;
	sema.max_count = 1;
	sema.option = 0;
	s_vblankSemaId = CreateSema(&sema);
	DIntr();
	s_vblankHandlerId = AddIntcHandler(INTC_VBLANK_S, PS2_VBlankISR, -1);
	EnableIntc(INTC_VBLANK_S);
	EIntr();
}

internal void PS2_ShutdownVBlankISR(void)
{
	if (s_vblankHandlerId >= 0)
	{
		DIntr();
		DisableIntc(INTC_VBLANK_S);
		RemoveIntcHandler(INTC_VBLANK_S, s_vblankHandlerId);
		s_vblankHandlerId = -1;
		EIntr();
	}
	if (s_vblankSemaId >= 0)
	{
		DeleteSema(s_vblankSemaId);
		s_vblankSemaId = -1;
	}
}

/* EE hardware cycle profiler (294.912 MHz CP0 Count) */
extern u32 g_ps2StatTris;
extern u32 g_ps2StatSplits;
extern u32 g_ps2StatTPageUploads;
extern u32 g_ps2StatClutUploads;
extern u64 g_ps2ProfTexUpTicks;
u64 g_ps2ProfParseTicks = 0;
u64 g_ps2ProfLogicTicks = 0;
u64 g_ps2ProfInstTicks = 0;
u64 g_ps2ProfLevTicks = 0;
global_variable u32 s_profLastFrameTick = 0;
global_variable u32 s_profSceneStartTick = 0;
global_variable u32 s_profFrameCount = 0;
global_variable u64 s_profAccumFrameTicks = 0;
global_variable u64 s_profAccumSceneTicks = 0;
global_variable u64 s_profAccumParseTicks = 0;
global_variable u64 s_profAccumTexUpTicks = 0;
global_variable u64 s_profAccumLogicTicks = 0;
global_variable u64 s_profAccumInstTicks = 0;
global_variable u64 s_profAccumLevTicks = 0;
global_variable u64 s_profAccumAudioTicks = 0;
global_variable u64 s_profAccumVsyncTicks = 0;
global_variable u64 s_profAccumSwapTicks = 0;
global_variable u32 s_profAccumTris = 0;
global_variable u32 s_profAccumSplits = 0;
global_variable u32 s_profAccumTpUp = 0;
global_variable u32 s_profAccumClutUp = 0;

void PS2Platform_WaitNextHWVBlank(void)
{
	u32 tv0 = cpu_ticks();
	if (s_vblankHandlerId < 0)
	{
		PS2Renderer_WaitVSync();
		s_profAccumVsyncTicks += (u32)(cpu_ticks() - tv0);
		return;
	}
	DIntr();
	s_waitingForVBlank = 1;
	EIntr();
	WaitSema(s_vblankSemaId);
	s_profAccumVsyncTicks += (u32)(cpu_ticks() - tv0);
}

int Platform_Init(const char *title, int width, int height)
{
	Platform_Log("[CTR PS2] Initialising platform (%dx%d)\n", width, height);

	s_platformInitialized = 1;

	if (!NativeRenderer_InitialiseRender((char *)title, width, height, 1))
	{
		Platform_LogError("[CTR PS2] Failed to initialise GS renderer\n");
		Platform_Shutdown();
		return 0;
	}

	if (!NativeRenderer_InitialisePSX())
	{
		Platform_LogError("[CTR PS2] Failed to initialise PSX renderer state\n");
		Platform_Shutdown();
		return 0;
	}

	PS2_InitVBlankISR();
	Platform_InputInit();
	return 1;
}

void Platform_Shutdown(void)
{
	if (s_platformInitialized == 0)
	{
		return;
	}

	s_platformInitialized = 0;
	PS2_ShutdownVBlankISR();
	Platform_InputShutdown();
	NativeAudio_Shutdown();
	NativeRenderer_Shutdown();
	Platform_LogShutdown();
}

void Platform_BeginFrame(void)
{
}

int Platform_BeginScene(void)
{
	if (s_platformBeginScene)
	{
		return 0;
	}

	/* Wait for any pending VBlank flip BEFORE starting the scene timer so idle wait is counted in vsync, not gs! */
	PS2Renderer_WaitPendingFlip();
	s_profSceneStartTick = cpu_ticks();
	NativeRenderer_BeginScene();

	if (activeDrawEnv.isbg)
	{
		const RECT16 clipenv = activeDrawEnv.clip;
		const u8 r = activeDrawEnv.r0;
		const u8 g = activeDrawEnv.g0;
		const u8 b = activeDrawEnv.b0;

		NativeRenderer_Clear(clipenv.x, clipenv.y, clipenv.w, clipenv.h, r, g, b);
	}

	s_platformBeginScene = 1;
	return 1;
}

void Platform_EndScene(void)
{
	if (!s_platformBeginScene)
	{
		return;
	}

	s_platformBeginScene = 0;
	NativeRenderer_EndScene();

	if (s_pinnedVramDisplayFrames > 0)
	{
		if (s_pinnedVramDisplayCustomRect)
		{
			NativeRenderer_PresentVRAMRect(s_pinnedVramDisplayX, s_pinnedVramDisplayY, s_pinnedVramDisplayW, s_pinnedVramDisplayH);
		}
		else
		{
			NativeRenderer_PresentVRAMDisplay();
		}
		NativeRenderer_EndGpuFrame();
		NativeRenderer_SwapWindow();
		s_pinnedVramDisplayFrames--;
		if (s_pinnedVramDisplayFrames <= 0)
		{
			s_pinnedVramDisplayCustomRect = 0;
		}
		return;
	}

	{
		u32 tBeforeSwap = cpu_ticks();
		s_profAccumSceneTicks += (u32)(tBeforeSwap - s_profSceneStartTick);
		NativeRenderer_EndGpuFrame();
		NativeRenderer_SwapWindow();
		u32 tAfterSwap = cpu_ticks();
		s_profAccumSwapTicks += (u32)(tAfterSwap - tBeforeSwap);

		if (s_profLastFrameTick != 0)
		{
			s_profAccumFrameTicks += (u32)(tAfterSwap - s_profLastFrameTick);
			s_profAccumParseTicks += g_ps2ProfParseTicks;
			s_profAccumTexUpTicks += g_ps2ProfTexUpTicks;
			s_profAccumLogicTicks += g_ps2ProfLogicTicks;
			s_profAccumInstTicks += g_ps2ProfInstTicks;
			s_profAccumLevTicks += g_ps2ProfLevTicks;
			s_profAccumTris += g_ps2StatTris;
			s_profAccumSplits += g_ps2StatSplits;
			s_profAccumTpUp += g_ps2StatTPageUploads;
			s_profAccumClutUp += g_ps2StatClutUploads;
			s_profFrameCount++;

			if (s_profFrameCount >= 30)
			{
				const float ticksPerMs = 294912.0f;
				const float denom = ticksPerMs * (float)s_profFrameCount;
				float avgFrameMs = (float)s_profAccumFrameTicks / denom;
				float avgSceneMs = (float)s_profAccumSceneTicks / denom;
				float avgParseMs = (float)s_profAccumParseTicks / denom;
				float avgTexUpMs = (float)s_profAccumTexUpTicks / denom;
				float avgLogicMs = (float)s_profAccumLogicTicks / denom;
				float avgInstMs = (float)s_profAccumInstTicks / denom;
				float avgLevMs = (float)s_profAccumLevTicks / denom;
				float avgGsMs = avgSceneMs - avgParseMs - avgTexUpMs;
				if (avgGsMs < 0.0f) avgGsMs = 0.0f;
				float avgAudioMs = (float)s_profAccumAudioTicks / denom;
				float avgVsyncMs = (float)s_profAccumVsyncTicks / denom;
				float avgSwapMs = (float)s_profAccumSwapTicks / denom;
				float fps = (avgFrameMs > 0.01f) ? (1000.0f / avgFrameMs) : 0.0f;
				float avgGameMs = avgFrameMs - avgSceneMs - avgAudioMs - avgVsyncMs - avgSwapMs;
				if (avgGameMs < 0.0f) avgGameMs = 0.0f;
				local_persist int s_perfFileOpened = 0;
				{
					FILE *pf = fopen("host:ps2_perf.txt", s_perfFileOpened ? "a" : "w");
					if (pf != NULL)
					{
						s_perfFileOpened = 1;
						fprintf(pf, "[CTR PS2 PERF] fps=%.1f | frame=%.1fms (game=%.1f[log=%.1f inst=%.1f lev=%.1f] parse=%.1f gs=%.1f texUp=%.1f audio=%.1f vsync=%.1f) | tris=%u splits=%u tpUp=%u clutUp=%u\n",
						        fps, avgFrameMs, avgGameMs, avgLogicMs, avgInstMs, avgLevMs, avgParseMs, avgGsMs, avgTexUpMs, avgAudioMs, avgVsyncMs,
						        (unsigned)(s_profAccumTris / s_profFrameCount),
						        (unsigned)(s_profAccumSplits / s_profFrameCount),
						        (unsigned)(s_profAccumTpUp / s_profFrameCount),
						        (unsigned)(s_profAccumClutUp / s_profFrameCount));
						fclose(pf);
					}
				}
				s_profFrameCount = 0;
				s_profAccumFrameTicks = 0;
				s_profAccumSceneTicks = 0;
				s_profAccumParseTicks = 0;
				s_profAccumTexUpTicks = 0;
				s_profAccumLogicTicks = 0;
				s_profAccumInstTicks = 0;
				s_profAccumLevTicks = 0;
				s_profAccumAudioTicks = 0;
				s_profAccumVsyncTicks = 0;
				s_profAccumSwapTicks = 0;
				s_profAccumTris = 0;
				s_profAccumSplits = 0;
				s_profAccumTpUp = 0;
				s_profAccumClutUp = 0;
			}
		}
		s_profLastFrameTick = tAfterSwap;
		g_ps2ProfParseTicks = 0;
		g_ps2ProfTexUpTicks = 0;
		g_ps2ProfLogicTicks = 0;
		g_ps2ProfInstTicks = 0;
		g_ps2ProfLevTicks = 0;
		g_ps2StatTris = 0;
		g_ps2StatSplits = 0;
		g_ps2StatTPageUploads = 0;
		g_ps2StatClutUploads = 0;
	}
}

void Platform_EndFrame(void)
{
	Platform_EndScene();
}

void Platform_PresentVRAMDisplay(void)
{
	Platform_PinVRAMDisplayFrames(1);
	Platform_BeginScene();
	Platform_EndFrame();
}

void Platform_PinVRAMDisplayFrames(int frameCount)
{
	if (frameCount > s_pinnedVramDisplayFrames)
	{
		s_pinnedVramDisplayFrames = frameCount;
		s_pinnedVramDisplayCustomRect = 0;
	}
}

void Platform_PinVRAMDisplayRect(int x, int y, int w, int h, int frameCount)
{
	if ((frameCount <= 0) || (w <= 0) || (h <= 0))
	{
		return;
	}

	s_pinnedVramDisplayX = x;
	s_pinnedVramDisplayY = y;
	s_pinnedVramDisplayW = w;
	s_pinnedVramDisplayH = h;
	s_pinnedVramDisplayCustomRect = 1;
	if (frameCount > s_pinnedVramDisplayFrames)
	{
		s_pinnedVramDisplayFrames = frameCount;
	}
}

void Platform_PollHostEvents(void)
{
	Platform_InputUpdate();
}

int Platform_PollInput(void)
{
	Platform_InputUpdate();
	return 0;
}

int NikoGetEnterKey(void)
{
	return 0;
}

internal void PS2_EmitVBlank(void)
{
	NativeRCnt_EmitVBlank();
	Platform_InputUpdate();

	if (vsync_callback != NULL)
	{
		vsync_callback();
	}

	{
		u32 tAudio0 = cpu_ticks();
		NativeAudio_StepVBlank();
		s_profAccumAudioTicks += (u32)(cpu_ticks() - tAudio0);
	}
	s_nativeVBlankCount++;
}

internal void PS2_WaitAndAdvanceOneVBlank(void)
{
	if (s_vblankHandlerId < 0)
	{
		u32 tv0 = cpu_ticks();
		PS2Renderer_WaitVSync();
		s_profAccumVsyncTicks += (u32)(cpu_ticks() - tv0);
		PS2_EmitVBlank();
		return;
	}

	if (!s_vblankTimerReady)
	{
		s_emittedHWVBlanks = s_hwVBlankCount;
		s_vblankTimerReady = 1;
	}

	DIntr();
	s32 behind = s_hwVBlankCount - s_emittedHWVBlanks;
	if (behind <= 0)
	{
		s_waitingForVBlank = 1;
		EIntr();
		u32 tv0 = cpu_ticks();
		WaitSema(s_vblankSemaId);
		s_profAccumVsyncTicks += (u32)(cpu_ticks() - tv0);
		s_emittedHWVBlanks = s_hwVBlankCount;
	}
	else
	{
		EIntr();
		/* Rebase after long stalls (e.g. disc loading > 8 VBlanks), otherwise catch up 1 VBlank without sleeping! */
		if (behind > 8)
		{
			s_emittedHWVBlanks = s_hwVBlankCount;
		}
		else
		{
			s_emittedHWVBlanks++;
		}
	}

	PS2_EmitVBlank();
}

int VSync(int mode)
{
	int requestedVBlanks;

	if (mode < 0)
	{
		return s_nativeVBlankCount;
	}

	requestedVBlanks = (mode == 0) ? 1 : mode;

	for (s32 i = 0; i < requestedVBlanks; i++)
	{
		PS2_WaitAndAdvanceOneVBlank();
	}

	return s_nativeVBlankCount;
}

int Platform_GetVBlankCount(void)
{
	return s_nativeVBlankCount;
}

void Platform_WaitUntilVBlank(int targetVBlank)
{
	while (s_nativeVBlankCount < targetVBlank)
	{
		PS2_WaitAndAdvanceOneVBlank();
	}
}

s32 NativePlatform_PathExists(const char *path)
{
	struct stat st;

	if ((path == NULL) || (path[0] == '\0'))
	{
		return 0;
	}

	return stat(path, &st) == 0;
}

s32 NativePlatform_FileExists(const char *path)
{
	struct stat st;

	if ((path == NULL) || (path[0] == '\0'))
	{
		return 0;
	}

	if (stat(path, &st) == 0)
	{
		return S_ISREG(st.st_mode) ? 1 : 0;
	}

	/* Some PS2 drivers (e.g. host: / cdrom0:) may fail stat() on files; fallback to fopen */
	{
		FILE *f = fopen(path, "rb");
		if (f != NULL)
		{
			fclose(f);
			return 1;
		}
	}

	return 0;
}

s32 NativePlatform_DirectoryExists(const char *path)
{
	struct stat st;

	if ((path == NULL) || (path[0] == '\0'))
	{
		return 0;
	}

	if (stat(path, &st) == 0)
	{
		return S_ISDIR(st.st_mode) ? 1 : 0;
	}

	/* Device roots like "host:" or "mass:" are valid directories even if stat() fails */
	{
		size_t len = strlen(path);
		if ((len > 0) && (path[len - 1] == ':'))
		{
			return 1;
		}
	}

	return 0;
}

s32 NativePlatform_MakeDir(const char *path)
{
	if ((path == NULL) || (path[0] == '\0'))
	{
		return 0;
	}

	if (NativePlatform_DirectoryExists(path))
	{
		return 1;
	}

	return (mkdir(path, 0777) == 0) || (errno == EEXIST);
}

s32 NativePlatform_CreateDirs(const char *path)
{
	char tmp[512];
	size_t len;

	if ((path == NULL) || (path[0] == '\0'))
	{
		return 0;
	}

	len = strlen(path);
	if (len >= sizeof(tmp))
	{
		return 0;
	}

	memcpy(tmp, path, len + 1);

	for (size_t i = 1; i < len; i++)
	{
		if ((tmp[i] == '/') || (tmp[i] == '\\'))
		{
			char saved = tmp[i];
			tmp[i] = '\0';
			if ((i > 0) && (tmp[i - 1] != ':'))
			{
				NativePlatform_MakeDir(tmp);
			}
			tmp[i] = saved;
		}
	}

	return NativePlatform_MakeDir(tmp);
}
