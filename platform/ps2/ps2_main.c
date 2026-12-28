/*
 * PlayStation 2 (PS2SDK) entrypoint for CTR Native.
 *
 * Keeps the same unity-build structure as main.c, swapping only the 4 host
 * platform modules (platform, renderer, input, audio output) to PS2SDK
 * (gsKit 640x480, libpad, audsrv, IOP/SIF/IRX).
 */

#define CTR_PS2 1

#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <libpad.h>
#include <audsrv.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define _EnterCriticalSection(x)
#define EnterCriticalSection(x)
#define ExitCriticalSection()

#include "platform/native_assets.h"
#include "platform/native_log.h"
#include "platform/native_memory.h"
#include "platform/native_perf.h"
#include "platform/native_savestate.h"

#include <platform.h>

#include "game/game_unity.h"

#undef RECT

/* Portable PS1 emulation & asset modules (zero SDL / zero OpenGL) */
#include "platform/native_disc_image.c"
#include "platform/native_assets.c"
#include "platform/native_audio.c"
#include "platform/native_memory.c"
#include "platform/native_cd.c"
#include "platform/native_gpu_links.c"
#include "platform/native_gpu.c"
#include "platform/native_gte_core.c"
#include "platform/native_inline_c.c"
#include "platform/native_libapi.c"
#include "platform/native_libetc.c"
#include "platform/gte_matrix.c"
#include "platform/native_libgte.c"
#include "platform/native_libgpu.c"
#include "platform/native_libpad.c"
#include "platform/native_libspu.c"
#include "platform/native_log.c"
#include "platform/native_memcard.c"
#include "platform/native_memcard_adapter.c"
#include "platform/native_perf.c"
#include "platform/native_str.c"

/* PS2-specific platform modules (GS 640x480, libpad, VSync/timers) */
#include "platform/ps2/ps2_input.c"
#include "platform/ps2/ps2_renderer.c"
#include "platform/ps2/ps2_platform.c"

#ifndef CTR_NATIVE_VERSION
#define CTR_NATIVE_VERSION "1.0.0-ps2-dev"
#endif

#ifndef CTR_NATIVE_BUILD_ID
#define CTR_NATIVE_BUILD_ID "ps2sdk"
#endif

/* Embedded IRX modules linked via bin2c / ps2sdk (audsrv) when available */
#if defined(CTR_PS2_EMBED_IRX)
extern unsigned char freesd_irx[];
extern unsigned int size_freesd_irx;
extern unsigned char audsrv_irx[];
extern unsigned int size_audsrv_irx;
#endif

static void PS2_InitIOP(void)
{
	int ret;

	SifInitRpc(0);
#if !defined(CTR_PS2_NO_IOP_RESET)
	while (!SifIopReset("", 0))
	{
	}
	while (!SifIopSync())
	{
	}
	SifInitRpc(0);
#endif

	SifLoadFileInit();
	SifInitIopHeap();
	sbv_patch_enable_lmb();
	sbv_patch_disable_prefix_check();

	/* Standard ROM modules for controllers and memory cards */
	ret = SifLoadModule("rom0:SIO2MAN", 0, NULL);
	printf("[CTR PS2] Load rom0:SIO2MAN -> %d\n", ret);

	ret = SifLoadModule("rom0:PADMAN", 0, NULL);
	printf("[CTR PS2] Load rom0:PADMAN -> %d\n", ret);

	ret = SifLoadModule("rom0:MCMAN", 0, NULL);
	printf("[CTR PS2] Load rom0:MCMAN -> %d\n", ret);

	ret = SifLoadModule("rom0:MCSERV", 0, NULL);
	printf("[CTR PS2] Load rom0:MCSERV -> %d\n", ret);

	ret = SifLoadModule("rom0:LIBSD", 0, NULL);
	printf("[CTR PS2] Load rom0:LIBSD -> %d\n", ret);

#if defined(CTR_PS2_EMBED_IRX)
	ret = SifExecModuleBuffer(freesd_irx, size_freesd_irx, 0, NULL, NULL);
	printf("[CTR PS2] Exec freesd.irx -> %d\n", ret);

	ret = SifExecModuleBuffer(audsrv_irx, size_audsrv_irx, 0, NULL, NULL);
	printf("[CTR PS2] Exec audsrv.irx -> %d\n", ret);
#else
	ret = SifLoadModule("host:irx/audsrv.irx", 0, NULL);
	if (ret < 0)
	{
		ret = SifLoadModule("mass:irx/audsrv.irx", 0, NULL);
	}
	printf("[CTR PS2] Load audsrv.irx -> %d\n", ret);
#endif
}

static const char *PS2_DetectBasePath(int argc, char *argv[])
{
	static char basePath[256];

	if ((argc > 0) && (argv != NULL) && (argv[0] != NULL) && (argv[0][0] != '\0'))
	{
		const char *lastSlash = strrchr(argv[0], '/');
		const char *lastColon = strrchr(argv[0], ':');
		const char *cut = lastSlash;

		if ((lastColon != NULL) && ((cut == NULL) || (lastColon > cut)))
		{
			cut = lastColon;
		}

		if (cut != NULL)
		{
			size_t len = (size_t)(cut - argv[0]) + 1;
			if (len < sizeof(basePath))
			{
				memcpy(basePath, argv[0], len);
				basePath[len] = '\0';
				return basePath;
			}
		}
	}

	/* Default fallback for PCSX2 hostfs testing */
	return "host:";
}

int main(int argc, char *argv[])
{
	const char *basePath;
	int result;

	PS2_InitIOP();

	printf("[CTR PS2] Crash Team Racing Native PS2 Port %s (%s)\n", CTR_NATIVE_VERSION, CTR_NATIVE_BUILD_ID);
	printf("[CTR PS2] Target video: 640x480 (%s)\n",
#if defined(CTR_PS2_480P)
	       "480p progressive"
#else
	       "480i NTSC"
#endif
	);

	basePath = PS2_DetectBasePath(argc, argv);
	printf("[CTR PS2] Base path: %s\n", basePath);

	if (!NativeAssets_Init(basePath))
	{
		fprintf(stderr, "[CTR PS2] Failed to initialize asset paths at '%s'.\n", basePath);
		SleepThread();
		return 1;
	}

	printf("[CTR PS2] Assets dir: %s\n", NativeAssets_GetAssetDir());

	if (!NativeAssets_Validate())
	{
		fprintf(stderr, "[CTR PS2] Missing assets/ctr-u.bin (MODE2/2352 NTSC-U).\n");
		SleepThread();
		return 1;
	}

	if (!Platform_Init("Crash Team Racing PS2", 640, 480))
	{
		fprintf(stderr, "[CTR PS2] Platform_Init failed.\n");
		SleepThread();
		return 1;
	}

	Platform_InitScratchpad();
	Platform_RepairResidentPointers(0);

	result = CTR_Main();

	Platform_Shutdown();
	printf("[CTR PS2] Exited with code %d\n", result);
	SleepThread();
	return result;
}
