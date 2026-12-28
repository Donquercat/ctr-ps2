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
#include <sys/stat.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Forward declaration from ps2_renderer.c */
void PS2Renderer_WaitVSync(void);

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
global_variable int s_swapConsumedVSync = 0;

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
		s_swapConsumedVSync = 1;
		s_pinnedVramDisplayFrames--;
		if (s_pinnedVramDisplayFrames <= 0)
		{
			s_pinnedVramDisplayCustomRect = 0;
		}
		return;
	}

	NativeRenderer_EndGpuFrame();
	NativeRenderer_SwapWindow();
	s_swapConsumedVSync = 1;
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

	NativeAudio_StepVBlank();
	s_nativeVBlankCount++;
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
		if (s_swapConsumedVSync)
		{
			s_swapConsumedVSync = 0;
		}
		else
		{
			PS2Renderer_WaitVSync();
		}
		PS2_EmitVBlank();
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
		if (s_swapConsumedVSync)
		{
			s_swapConsumedVSync = 0;
		}
		else
		{
			PS2Renderer_WaitVSync();
		}
		PS2_EmitVBlank();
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
