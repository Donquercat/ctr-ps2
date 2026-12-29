/*
 * PlayStation 2 Graphics Synthesizer (GS) 640x480 renderer for CTR Native.
 *
 * Implements include/platform/native_renderer.h using PS2SDK gsKit + dmaKit.
 *
 * Key design choices for 640x480 @ 60 FPS target:
 * - Framebuffer: 640x480 double-buffered GS_PSM_CT16 (1.17 MiB eDRAM).
 *   CTR sorts geometry with PS1 Ordering Tables (painter's algorithm), so the
 *   GS Z-buffer is disabled, leaving ~2.8 MiB of eDRAM for textures & CLUTs.
 * - Geometry: GrVertex coordinates from PS1 DISPENV (e.g. 512x216) are scaled
 *   directly to 640x480 in floating-point before GS submission -> crisp 640x480
 *   3D rendering instead of a blurred 240p upscale.
 * - VRAM & Texture Cache: Keeps the 1 MiB PS1 VRAM mirror (1024x512x16-bit) in
 *   EE main RAM with per-TPage (32) and per-CLUT-row (512) generation counters.
 *   Native GS_PSM_T4 (4bpp), GS_PSM_T8 (8bpp), and GS_PSM_CT16 (16bpp) pages +
 *   GS_PSM_CT32 CLUTs (with CSM1 swizzle for 8-bit) are cached in GS eDRAM.
 * - PS1 color modulation (0x80 = 1.0x, 0xFF = 2.0x) matches GS TFX_MODULATE
 *   natively, and all 4 PS1 semi-transparency modes map directly to GS ALPHA.
 */

#include <platform/native_renderer.h>
#include <platform/native_log.h>
#include <platform/native_gpu.h>
#include <macros.h>

#include <gsKit.h>
#include <dmaKit.h>
#include <gsInline.h>
#include <kernel.h>
#include <timer.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PS2_SCREEN_WIDTH             640
#define PS2_SCREEN_HEIGHT            480

#define PS2_WHITE_TEXTURE_ID         1u
#define PS2_VRAM_TEXTURE_ID          2u

#define PS2_TPAGE_COUNT              32
#define PS2_TPAGE8_CACHE_SLOTS       16
#define PS2_TPAGE16_CACHE_SLOTS      4
#define PS2_CLUT4_CACHE_SLOTS        512
#define PS2_CLUT8_CACHE_SLOTS        128
#define PS2_TPAGE_MAX_BYTES          (256 * 256 / 2) /* 32 KiB for 4bpp/8bpp/16bpp PS1 TPage */

/* Globals referenced by shared native_gpu.c / platform code */
int g_cfg_bilinearFiltering = 0;
extern int g_dbg_emulatorPaused;
int g_dbg_texturelessMode = 0;
int g_dbg_wireframeMode = 0;
int g_windowWidth = PS2_SCREEN_WIDTH;
int g_windowHeight = PS2_SCREEN_HEIGHT;

typedef struct
{
	u32 vramAddr;       /* GS eDRAM byte address (allocated once at init) */
	u64 tex0Part;       /* Pre-packed GS TEX0 texture fields (TBP/TBW/PSM/TW/TH/TCC=1) */
	u32 validGlobalGen; /* Matches s_vramGenCounter for O(1) zero-check hit */
	s16 page;           /* 0..31, or -1 if unused */
	u8 texFormat;       /* TexFormat: TF_4_BIT, TF_8_BIT, TF_16_BIT */
	u8 valid;
	u32 gen;            /* Snapshot of s_tpageGen[page] when uploaded */
	u32 lastUsed;       /* LRU frame/draw counter */
	u32 queuedBatch;    /* GIF batch ID when last referenced in unflushed queue */
} PS2TPageSlot;

typedef struct
{
	u32 vramAddr;       /* GS eDRAM byte address (256 B or 1 KiB slot) */
	u64 tex0Part;       /* Pre-packed GS TEX0 CLUT fields (CBP/CPSM/CLD=1) */
	u32 validGlobalGen; /* Matches s_vramGenCounter for O(1) zero-check hit */
	s16 clut;           /* PS1 CLUT word, or -1 if unused */
	u8 texFormat;       /* TF_4_BIT or TF_8_BIT */
	u8 semiPass;        /* 0 = normal, 1 = opaque-only, 2 = STP-only, 3 = single-pass BM_AVERAGE */
	u8 stpFlags;        /* bit 0 = has opaque non-zero texels, bit 1 = has STP texels */
	u32 gen;            /* Snapshot of s_clutZoneGen[clutY] */
	u32 lastUsed;
	u32 queuedBatch;    /* GIF batch ID when last referenced in unflushed queue */
} PS2ClutSlot;

static GSGLOBAL *s_gs = NULL;

/* 1 MiB PS1 VRAM mirror in EE RAM (64-byte aligned for DMA) */
static u16 s_ps1Vram[VRAM_WIDTH * VRAM_HEIGHT] __attribute__((aligned(64)));
static u32 s_tpageGen[PS2_TPAGE_COUNT];
/* Bitmask of PS1 TPages that actually received LoadImage/MoveImage pixel data (excludes empty draw buffers) */
static u32 s_tpageHasImageData = 0;
/* Track CLUT dirty generations per (row, 256px horizontal band) so framebuffer clears
 * in x=0..511 NEVER invalidate CLUTs living in x=512..1023! */
static u32 s_clutZoneGen[VRAM_HEIGHT][4];
static u32 s_vramGenCounter = 1;

/* Staging buffers in EE RAM (64-byte aligned, flushed via SyncDCache before DMA) */
static u8 s_tpageStaging[PS2_TPAGE_MAX_BYTES] __attribute__((aligned(64)));
static u16 s_tpage16Staging[256 * 256] __attribute__((aligned(64)));
static u32 s_clutStaging[256] __attribute__((aligned(64)));
static u16 s_presentStaging[512 * 256] __attribute__((aligned(64)));
static u32 s_presentVramAddr = 0;

/* Direct-mapped 32 T4 slots (1.0 MiB) + 16 T8 slots (512 KiB) + 4 wide 256x256 CT16 slots (512 KiB) */
static PS2TPageSlot s_tpage4Cache[PS2_TPAGE_COUNT];
static PS2TPageSlot s_tpage8Cache[PS2_TPAGE8_CACHE_SLOTS];
static s8 s_tpage8Map[PS2_TPAGE_COUNT];
static PS2TPageSlot s_tpage16Cache[PS2_TPAGE16_CACHE_SLOTS];
/* 512 4-bit CLUT slots (128 KiB) + 128 8-bit CLUT slots (128 KiB) -> zero race thrashing!
 * Direct O(1) lookup tables [semiPass 0..3][clut 0..32767] avoid linear-probe clustering! */
static PS2ClutSlot s_clut4Cache[PS2_CLUT4_CACHE_SLOTS];
static PS2ClutSlot s_clut8Cache[PS2_CLUT8_CACHE_SLOTS];
static s16 s_clut4Map[4][32768];
static s16 s_clut8Map[4][32768];
static u32 s_clut4EvictCursor = 0;
static u32 s_clut8EvictCursor = 0;
static u32 s_lruTick = 1;
static u32 s_gifBatchId = 1;

/* Hardware VBlank ISR display-buffer flip state (zero tearing, zero VSync stall in SwapWindow!) */
static volatile s32 s_pendingDispBuf = -1;
static u32 s_dispFbBase[2] = {0, 0};
static u32 s_dispFbWidth = 10;
static u32 s_dispFbPsm = GS_PSM_CT16;

/* Forward declaration from ps2_platform.c */
void PS2Platform_WaitNextHWVBlank(void);

/* Cached GS register state to avoid redundant GIF packets */
static int s_lastScissorX0 = -1, s_lastScissorX1 = -1, s_lastScissorY0 = -1, s_lastScissorY1 = -1;
static int s_lastClipEnable = -1;
static RECT16 s_lastClipRect;
static RECT16 s_lastClipDisp;
static int s_lastEnableBlend = -1;
static int s_lastAlphaCutout = -1;
static u64 s_lastAlphaReg = ~0ULL;
static u64 s_lastPrimReg = ~0ULL;
static u64 s_lastTex0Reg = ~0ULL;
static u32 s_lastBoundClutAddr = 0xffffffffu;
static int s_texBaseSetupDone = 0;
static s16 s_lastDrawPage = -1;
static s16 s_lastDrawClut = -1;
static int s_lastDrawFmt = -1;
static int s_lastDrawSemiPass = -1;
static int s_lastDrawSkip = 0;

/* Active draw state set by native_gpu.c */
static const GrVertex *s_vertexPtr = NULL;
static int s_vertexCount = 0;

static TextureID s_boundTexture = PS2_WHITE_TEXTURE_ID;
static TexFormat s_boundTexFormat = TF_16_BIT;
static BlendMode s_blendMode = BM_NONE;
static int s_semiTransPass = 0;
static int s_offscreen = 0;

static float s_scaleX = (float)PS2_SCREEN_WIDTH / 512.0f;
static float s_scaleY = (float)PS2_SCREEN_HEIGHT / 216.0f;
static s32 s_scaleXFix = (s32)((((s64)PS2_SCREEN_WIDTH << 14) + 256) / 512);
static s32 s_scaleYFix = (s32)((((s64)PS2_SCREEN_HEIGHT << 14) + 108) / 216);
static int s_projW = 512;
static int s_projH = 216;

/* Per-frame stats for EE profiler */
u32 g_ps2StatTris = 0;
u32 g_ps2StatSplits = 0;
u32 g_ps2StatTPageUploads = 0;
u32 g_ps2StatClutUploads = 0;
u64 g_ps2ProfTexUpTicks = 0;

/* 512 KiB aligned direct GIF DMA command buffer (zero gsKit_heap_alloc / zero memcpy per poly!) */
#define PS2_GIF_BUF_QWORDS 32768u
#define PS2_GIF_BUF_U64    (PS2_GIF_BUF_QWORDS * 2u)
static u64 s_gifBuf[PS2_GIF_BUF_U64] __attribute__((aligned(64)));
static u64 *s_gifPtr = s_gifBuf;
static u64 *s_gifOpenTag = NULL;
static int s_gifOpenVerts = 0;
static int s_gifOpenTextured = 0;
static int s_directTextured = -1;
static BlendMode s_directBlend = BM_NONE;
static TexFormat s_directFmt = TF_4_BIT;
static s16 s_directPage = -1;
static s16 s_directClut = -1;
static int s_directSemiPass = 0;
static int s_directSkip = 0;
static int s_directClipValid = 0;
static int s_directClipDrawable = 0;
static u64 s_directClipPacked = 0;
static u64 s_directDispPacked = 0;
static int s_directDfe = -1;
static s32 s_directOfsX16 = 0;
static s32 s_directOfsY16 = 0;
static s16 s_directOfsRawX = 0;
static s16 s_directOfsRawY = 0;
static s32 s_directBiasX = 0;
static s32 s_directBiasY = 0;
static u32 s_directStateKey = 0xFFFFFFFFu;
static u64 *s_gifFastLimit = NULL;
u8 g_ps2DrawEnvDirty = 1;

void PS2Renderer_InvalidateDrawEnv(void)
{
	g_ps2DrawEnvDirty = 1;
	s_directStateKey = 0xFFFFFFFFu;
}

void PS2Renderer_DirectFlush(void);

internal inline void PS2Renderer_FlushQueue(void)
{
	if (s_gs != NULL)
	{
		gsKit_queue_exec(s_gs);
		s_gifBatchId++;
	}
}

static int s_rendererInit = 0;

/* Wait for hardware GS VSync (fallback if ISR not installed) */
void PS2Renderer_WaitVSync(void)
{
	if (s_gs != NULL)
	{
		gsKit_vsync_wait();
	}
}

/* Called from INTC_VBLANK_S ISR: flip GS DISPFB2 cleanly during vertical blank (zero tearing!) */
void PS2Renderer_ApplyDispBufferFromISR(void)
{
	s32 buf = s_pendingDispBuf;
	if (buf >= 0)
	{
		GS_SET_DISPFB2(s_dispFbBase[buf & 1], s_dispFbWidth, s_dispFbPsm, 0, 0);
		s_pendingDispBuf = -1;
	}
}

internal u16 PS2Renderer_PackRGB24ToPSX15(u8 r, u8 g, u8 b)
{
	return (u16)(((r >> 3) & 0x1f) | (((g >> 3) & 0x1f) << 5) | (((b >> 3) & 0x1f) << 10));
}

internal u32 PS2Renderer_PSX15ToGS32(u16 c, int semiPass)
{
	/* PS1 0x0000 is always fully transparent cutout */
	if (c == 0)
	{
		return 0x00000000u;
	}

	u32 stp = (c >> 15) & 1u;
	if ((semiPass == 1) && (stp != 0))
	{
		/* Opaque-only pass: discard STP texels */
		return 0x00000000u;
	}
	if ((semiPass == 2) && (stp == 0))
	{
		/* Semi-trans-only pass: discard non-STP texels */
		return 0x00000000u;
	}

	u32 r = (c & 0x1fu) << 3;
	u32 g = ((c >> 5) & 0x1fu) << 3;
	u32 b = ((c >> 10) & 0x1fu) << 3;
	/* semiPass == 3 (single-pass BM_AVERAGE): STP=1 -> alpha 0x40 (50/50), STP=0 -> alpha 0x80 (opaque!) */
	u32 a = ((semiPass == 3) && (stp != 0)) ? 0x40u : 0x80u;
	return r | (g << 8) | (b << 16) | (a << 24);
}

internal void PS2Renderer_MarkVRAMDirty(int x, int y, int w, int h)
{
	if ((w <= 0) || (h <= 0))
	{
		return;
	}
	if (x < 0)
	{
		w += x;
		x = 0;
	}
	if (y < 0)
	{
		h += y;
		y = 0;
	}
	if (x + w > VRAM_WIDTH)
	{
		w = VRAM_WIDTH - x;
	}
	if (y + h > VRAM_HEIGHT)
	{
		h = VRAM_HEIGHT - y;
	}
	if ((w <= 0) || (h <= 0))
	{
		return;
	}

	s_vramGenCounter++;
	if (s_gifPtr != s_gifBuf)
	{
		PS2Renderer_DirectFlush();
	}
	s_lastDrawPage = -1;
	s_directPage = -1;
	s_directStateKey = 0xFFFFFFFFu;

	/* Mark overlapping CLUT zones (4 horizontal bands of 256 halfwords each) */
	int z0 = x >> 8;
	int z1 = (x + w - 1) >> 8;
	if (z1 > 3)
	{
		z1 = 3;
	}
	for (int row = y; row < y + h; row++)
	{
		for (int z = z0; z <= z1; z++)
		{
			s_clutZoneGen[row][z] = s_vramGenCounter;
		}
	}

	/* Mark overlapping PS1 TPages (16 cols x 2 rows of 64x256 16-bit halfwords) */
	int col0 = x >> 6;
	int col1 = (x + w - 1) >> 6;
	int row0 = y >> 8;
	int row1 = (y + h - 1) >> 8;
	if (col1 > 15)
	{
		col1 = 15;
	}
	if (row1 > 1)
	{
		row1 = 1;
	}

	for (int ty = row0; ty <= row1; ty++)
	{
		for (int tx = col0; tx <= col1; tx++)
		{
			s_tpageGen[ty * 16 + tx] = s_vramGenCounter;
		}
	}
}

internal u64 PS2Renderer_GetGSAlphaReg(BlendMode mode)
{
	/* GS ALPHA formula: ((A - B) * C) >> 7 + D
	 * 0 = Cs (source), 1 = Cd (dest), 2 = 0 (zero)
	 * C: 0 = As, 1 = Ad, 2 = FIX
	 */
	switch (mode)
	{
	case BM_AVERAGE:
		/* 0.5*Cs + 0.5*Cd = (Cs - Cd) * 0.5 + Cd */
		return GS_SETREG_ALPHA(0, 1, 2, 1, 0x40);
	case BM_ADD:
		/* Cs + Cd = (Cs - 0) * 1.0 + Cd */
		return GS_SETREG_ALPHA(0, 2, 2, 1, 0x80);
	case BM_SUBTRACT:
		/* Cd - Cs = (Cd - Cs) * 1.0 + 0 */
		return GS_SETREG_ALPHA(1, 0, 2, 2, 0x80);
	case BM_ADD_QUATER_SOURCE:
		/* 0.25*Cs + Cd = (Cs - 0) * 0.25 + Cd */
		return GS_SETREG_ALPHA(0, 2, 2, 1, 0x20);
	case BM_NONE:
	default:
		return GS_SETREG_ALPHA(0, 1, 0, 1, 0x80);
	}
}

internal void PS2Renderer_SetScissor(int x0, int x1, int y0, int y1)
{
	if (s_gs == NULL)
	{
		return;
	}

	if ((x0 == s_lastScissorX0) && (x1 == s_lastScissorX1) && (y0 == s_lastScissorY0) && (y1 == s_lastScissorY1))
	{
		return;
	}
	s_lastScissorX0 = x0;
	s_lastScissorX1 = x1;
	s_lastScissorY0 = y0;
	s_lastScissorY1 = y1;

	/* bsize=16 (1 A+D register pair); gsKit_heap_alloc adds 16 bytes for the GIFTag header */
	u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, 1, 16, GIF_AD);
	if (p_data != NULL)
	{
		*p_data++ = GIF_TAG_AD(1);
		*p_data++ = GIF_AD;
		*p_data++ = GS_SETREG_SCISSOR(x0, x1, y0, y1);
		*p_data++ = GS_SCISSOR_1;
	}
}

internal void PS2Renderer_TexFlush(void)
{
	if (s_gs == NULL)
	{
		return;
	}

	s_lastTex0Reg = ~0ULL;
	s_lastBoundClutAddr = 0xffffffffu;
	s_lastDrawPage = -1;

	u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, 1, 16, GIF_AD);
	if (p_data != NULL)
	{
		*p_data++ = GIF_TAG_AD(1);
		*p_data++ = GIF_AD;
		*p_data++ = 0;
		*p_data++ = GS_TEXFLUSH;
	}
}

internal void PS2Renderer_BindPS1TextureFast(u32 vramAddr, u32 tbw, u32 psm, int tw, int th, u32 clutAddr)
{
	if (s_gs == NULL)
	{
		return;
	}

	const u32 tbp = vramAddr >> 8;
	const int hasClut = (psm != GS_PSM_CT16);
	const u32 cbp = hasClut ? (clutAddr >> 8) : 0u;
	const u32 cpsm = hasClut ? (u32)GS_PSM_CT32 : 0u;
	const u32 cld = (hasClut && (clutAddr != s_lastBoundClutAddr)) ? 1u : 0u;

	const u64 tex0 = GS_SETREG_TEX0(
	    tbp,  /* TBP0 */
	    tbw,  /* TBW */
	    psm,  /* PSM */
	    tw,   /* TW (log2 width) */
	    th,   /* TH (log2 height) */
	    1,    /* TCC = 1 (RGBA — honor CLUT/texture alpha!) */
	    0,    /* TFX = 0 (MODULATE: 0x80 = 1.0x, 0xFF = ~2.0x) */
	    cbp,  /* CBP */
	    cpsm, /* CPSM */
	    0,    /* CSM = 0 (CSM1) */
	    0,    /* CSA = 0 */
	    cld   /* CLD = 1 only when CLUT address changed */
	);

	if ((tex0 == s_lastTex0Reg) && s_texBaseSetupDone)
	{
		return;
	}
	s_lastTex0Reg = tex0;
	if (hasClut)
	{
		s_lastBoundClutAddr = clutAddr;
	}

	if (!s_texBaseSetupDone)
	{
		const int flt = g_cfg_bilinearFiltering ? GS_FILTER_LINEAR : GS_FILTER_NEAREST;
		u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, 3, 3 * 16, GIF_AD);
		if (p_data != NULL)
		{
			*p_data++ = GIF_TAG_AD(3);
			*p_data++ = GIF_AD;
			*p_data++ = GS_SETREG_TEX1(1, 0, flt, flt, 0, 0, 0);
			*p_data++ = GS_TEX1_1;
			*p_data++ = GS_SETREG_TEXA(0x80, 1, 0x80);
			*p_data++ = GS_TEXA;
			*p_data++ = tex0;
			*p_data++ = GS_TEX0_1;
		}
		s_texBaseSetupDone = 1;
	}
	else
	{
		u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, 1, 16, GIF_AD);
		if (p_data != NULL)
		{
			*p_data++ = GIF_TAG_AD(1);
			*p_data++ = GIF_AD;
			*p_data++ = tex0;
			*p_data++ = GS_TEX0_1;
		}
	}
}

internal void PS2Renderer_SetPrimReg(int textured, int enableBlend)
{
	if (s_gs == NULL)
	{
		return;
	}

	const u64 primVal = GS_SETREG_PRIM(
	    GS_PRIM_PRIM_TRIANGLE,
	    1,                   /* IIP = Gouraud */
	    textured ? 1 : 0,    /* TME */
	    0,                   /* FGE = off */
	    enableBlend ? 1 : 0, /* ABE */
	    0,                   /* AA1 = off */
	    textured ? 1 : 0,    /* FST = UV texels */
	    0,                   /* CTXT = 0 (Context 1) */
	    0                    /* FIX = 0 */
	);

	if (primVal == s_lastPrimReg)
	{
		return;
	}
	s_lastPrimReg = primVal;

	u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, 1, 16, GIF_AD);
	if (p_data != NULL)
	{
		*p_data++ = GIF_TAG_AD(1);
		*p_data++ = GIF_AD;
		*p_data++ = primVal;
		*p_data++ = GS_PRIM;
	}
}

internal void PS2Renderer_ApplyAlphaAndTest(int enableBlend, int enableAlphaCutout)
{
	if (s_gs == NULL)
	{
		return;
	}

	BlendMode activeBlend = enableBlend ? s_blendMode : BM_NONE;
	u64 alphaReg = (enableBlend && (activeBlend == BM_AVERAGE) && (s_semiTransPass == 3))
	                   ? GS_SETREG_ALPHA(0, 1, 0, 1, 0x00) /* (Cs - Cd) * As + Cd: As=0x80 opaque, As=0x40 50/50 */
	                   : PS2Renderer_GetGSAlphaReg(activeBlend);
	if ((enableBlend != s_lastEnableBlend) || (alphaReg != s_lastAlphaReg))
	{
		gsKit_set_primalpha(s_gs, alphaReg, 0);
		s_gs->PrimAlphaEnable = enableBlend ? GS_SETTING_ON : GS_SETTING_OFF;
		s_lastEnableBlend = enableBlend;
		s_lastAlphaReg = alphaReg;
	}

	if (enableAlphaCutout != s_lastAlphaCutout)
	{
		/* GS TEST.ATST: 0=NEVER, 1=ALWAYS, 2=LESS, 3=LEQUAL, 4=EQUAL, 5=GEQUAL, 6=GREATER, 7=NOTEQUAL */
		s_gs->Test->ATE = enableAlphaCutout ? 1 : 0;
		s_gs->Test->ATST = enableAlphaCutout ? 6 : 1; /* 6 = GREATER (alpha > 0), 1 = ALWAYS */
		s_gs->Test->AREF = 0x00;
		s_gs->Test->AFAIL = 0; /* KEEP */
		s_gs->Test->ZTE = 1;
		s_gs->Test->ZTST = 1; /* ALWAYS (Ordering Table sorted) */
		gsKit_set_test(s_gs, enableAlphaCutout ? GS_ATEST_ON : GS_ATEST_OFF);
		s_lastAlphaCutout = enableAlphaCutout;
	}
}

/* Upload PS1 TPage into separate T4 (32 direct), T8 (16 LRU), or CT16 (256x256 wide) GS eDRAM slots */
internal PS2TPageSlot *PS2Renderer_GetOrUploadTPage(s16 page, TexFormat fmt)
{
	int p = page & 31;

	if (fmt == TF_4_BIT)
	{
		u32 curGen = s_tpageGen[p];
		PS2TPageSlot *slot = &s_tpage4Cache[p];
		if (slot->valid && (slot->gen == curGen))
		{
			slot->validGlobalGen = s_vramGenCounter;
			slot->queuedBatch = s_gifBatchId;
			return slot;
		}
		if (s_gifPtr != s_gifBuf)
		{
			PS2Renderer_DirectFlush();
		}
		u32 tUp0 = cpu_ticks();
		if (slot->valid && (slot->queuedBatch == s_gifBatchId))
		{
			PS2Renderer_FlushQueue();
		}
		int vramX = (p & 15) * 64;
		int vramY = ((p >> 4) & 1) * 256;
		for (int row = 0; row < 256; row++)
		{
			memcpy(s_tpageStaging + row * 128, &s_ps1Vram[(vramY + row) * VRAM_WIDTH + vramX], 128);
		}
		SyncDCache(s_tpageStaging, s_tpageStaging + PS2_TPAGE_MAX_BYTES);
		gsKit_texture_send((u32 *)s_tpageStaging, 256, 256, slot->vramAddr, GS_PSM_T4, 4, GS_CLUT_TEXTURE);
		PS2Renderer_TexFlush();
		g_ps2ProfTexUpTicks += (u32)(cpu_ticks() - tUp0);
		g_ps2StatTPageUploads++;
		slot->page = (s16)p;
		slot->texFormat = TF_4_BIT;
		slot->valid = 1;
		slot->gen = curGen;
		slot->validGlobalGen = s_vramGenCounter;
		slot->tex0Part = GS_SETREG_TEX0(slot->vramAddr >> 8, 4u, GS_PSM_T4, 8, 8, 1, 0, 0, 0, 0, 0, 0);
		slot->queuedBatch = s_gifBatchId;
		return slot;
	}

	if (fmt == TF_8_BIT)
	{
		u32 curGen = s_tpageGen[p];
		int bestIdx = 0;
		int mappedIdx = (int)s_tpage8Map[p];
		if ((mappedIdx >= 0) && s_tpage8Cache[mappedIdx].valid && (s_tpage8Cache[mappedIdx].page == p))
		{
			PS2TPageSlot *slot = &s_tpage8Cache[mappedIdx];
			slot->lastUsed = ++s_lruTick;
			if (slot->gen == curGen)
			{
				slot->validGlobalGen = s_vramGenCounter;
				slot->queuedBatch = s_gifBatchId;
				return slot;
			}
			bestIdx = mappedIdx;
			goto upload8_with_idx;
		}
		u32 oldestTick = 0xffffffffu;
		for (int i = 0; i < PS2_TPAGE8_CACHE_SLOTS; i++)
		{
			if (!s_tpage8Cache[i].valid)
			{
				bestIdx = i;
				oldestTick = 0;
				break;
			}
			else if (s_tpage8Cache[i].lastUsed < oldestTick)
			{
				oldestTick = s_tpage8Cache[i].lastUsed;
				bestIdx = i;
			}
		}
	upload8_with_idx:
		{
			PS2TPageSlot *slot = &s_tpage8Cache[bestIdx];
			if (s_gifPtr != s_gifBuf)
			{
				PS2Renderer_DirectFlush();
			}
			u32 tUp0 = cpu_ticks();
			if (slot->valid && (slot->queuedBatch == s_gifBatchId))
			{
				PS2Renderer_FlushQueue();
			}
			if (slot->valid && (slot->page >= 0) && (slot->page < PS2_TPAGE_COUNT))
			{
				s_tpage8Map[slot->page] = -1;
			}
			int vramX = (p & 15) * 64;
			int vramY = ((p >> 4) & 1) * 256;
			for (int row = 0; row < 256; row++)
			{
				memcpy(s_tpageStaging + row * 128, &s_ps1Vram[(vramY + row) * VRAM_WIDTH + vramX], 128);
			}
			SyncDCache(s_tpageStaging, s_tpageStaging + PS2_TPAGE_MAX_BYTES);
			gsKit_texture_send((u32 *)s_tpageStaging, 128, 256, slot->vramAddr, GS_PSM_T8, 2, GS_CLUT_TEXTURE);
			PS2Renderer_TexFlush();
			g_ps2ProfTexUpTicks += (u32)(cpu_ticks() - tUp0);
			g_ps2StatTPageUploads++;
			slot->page = (s16)p;
			slot->texFormat = TF_8_BIT;
			slot->valid = 1;
			slot->gen = curGen;
			slot->validGlobalGen = s_vramGenCounter;
			slot->tex0Part = GS_SETREG_TEX0(slot->vramAddr >> 8, 2u, GS_PSM_T8, 7, 8, 1, 0, 0, 0, 0, 0, 0);
			slot->lastUsed = ++s_lruTick;
			slot->queuedBatch = s_gifBatchId;
			s_tpage8Map[p] = (s8)bestIdx;
			return slot;
		}
	}

	/* TF_16_BIT: upload full 256x256 (4 adjacent TPages wide) using 4-slot LRU cache */
	{
		int baseCol = p & 15;
		int baseRow = (p >> 4) & 1;
		u32 maxGen = 0;
		u32 hasDataMask = 0;
		for (int c = 0; c < 4; c++)
		{
			int col = (baseCol + c) & 15;
			int tp = baseRow * 16 + col;
			u32 g = s_tpageGen[tp];
			if (g > maxGen) maxGen = g;
			hasDataMask |= (1u << tp);
		}
		/* Skip unpopulated framebuffer-feedback TF_16_BIT uploads (e.g. heat-warp sampling empty PS1 draw buffer) */
		if ((baseCol < 8) && ((s_tpageHasImageData & hasDataMask) == 0u))
		{
			return NULL;
		}
		int bestIdx = 0;
		u32 oldestTick = 0xffffffffu;
		for (int i = 0; i < PS2_TPAGE16_CACHE_SLOTS; i++)
		{
			if (s_tpage16Cache[i].valid && (s_tpage16Cache[i].page == p))
			{
				s_tpage16Cache[i].lastUsed = ++s_lruTick;
				if (s_tpage16Cache[i].gen == maxGen)
				{
					s_tpage16Cache[i].queuedBatch = s_gifBatchId;
					return &s_tpage16Cache[i];
				}
				bestIdx = i;
				goto upload16;
			}
			if (!s_tpage16Cache[i].valid)
			{
				bestIdx = i;
				oldestTick = 0;
			}
			else if (s_tpage16Cache[i].lastUsed < oldestTick)
			{
				oldestTick = s_tpage16Cache[i].lastUsed;
				bestIdx = i;
			}
		}
	upload16:
		{
			PS2TPageSlot *slot = &s_tpage16Cache[bestIdx];
			if (s_gifPtr != s_gifBuf)
			{
				PS2Renderer_DirectFlush();
			}
			u32 tUp0 = cpu_ticks();
			if (slot->valid && (slot->queuedBatch == s_gifBatchId))
			{
				PS2Renderer_FlushQueue();
			}
			int vramX = baseCol * 64;
			int vramY = baseRow * 256;
			int copyW = (vramX + 256 <= VRAM_WIDTH) ? 256 : (VRAM_WIDTH - vramX);
			for (int row = 0; row < 256; row++)
			{
				memcpy(&s_tpage16Staging[row * 256], &s_ps1Vram[(vramY + row) * VRAM_WIDTH + vramX], (size_t)copyW * sizeof(u16));
				if (copyW < 256)
				{
					memcpy(&s_tpage16Staging[row * 256 + copyW], &s_ps1Vram[(vramY + row) * VRAM_WIDTH], (size_t)(256 - copyW) * sizeof(u16));
				}
			}
			SyncDCache(s_tpage16Staging, s_tpage16Staging + 256 * 256);
			gsKit_texture_send((u32 *)s_tpage16Staging, 256, 256, slot->vramAddr, GS_PSM_CT16, 4, GS_CLUT_NONE);
			PS2Renderer_TexFlush();
			g_ps2ProfTexUpTicks += (u32)(cpu_ticks() - tUp0);
			g_ps2StatTPageUploads++;
			slot->page = (s16)p;
			slot->texFormat = TF_16_BIT;
			slot->valid = 1;
			slot->gen = maxGen;
			slot->validGlobalGen = s_vramGenCounter;
			slot->tex0Part = GS_SETREG_TEX0(slot->vramAddr >> 8, 4u, GS_PSM_CT16, 8, 8, 1, 0, 0, 0, 0, 0, 0);
			slot->lastUsed = ++s_lruTick;
			slot->queuedBatch = s_gifBatchId;
			return slot;
		}
	}
}

/* Upload a PS1 CLUT (16 or 256 entries) as GS_PSM_CT32 with O(1) direct-mapped lookup */
internal PS2ClutSlot *PS2Renderer_GetOrUploadClut(s16 clut, TexFormat fmt, int semiPass)
{
	const int clutKey = (int)((u16)clut & 0x7fffu);
	const int clutX = (clutKey & 0x3f) << 4;
	const int clutY = (clutKey >> 6) & 0x1ff;
	const int z0 = clutX >> 8;
	const int is4Bit = (fmt == TF_4_BIT);
	const int clutW = is4Bit ? 16 : 256;
	int z1 = (clutX + clutW - 1) >> 8;
	if (z1 > 3)
	{
		z1 = 3;
	}
	u32 curGen = s_clutZoneGen[clutY][z0];
	if ((z1 != z0) && (s_clutZoneGen[clutY][z1] > curGen))
	{
		curGen = s_clutZoneGen[clutY][z1];
	}

	PS2ClutSlot *cache = is4Bit ? s_clut4Cache : s_clut8Cache;
	s16 *mapRow = is4Bit ? s_clut4Map[semiPass] : s_clut8Map[semiPass];
	int idx = (int)mapRow[clutKey];

	if (idx >= 0)
	{
		PS2ClutSlot *slot = &cache[idx];
		if (slot->gen == curGen)
		{
			slot->validGlobalGen = s_vramGenCounter;
			slot->queuedBatch = s_gifBatchId;
			return slot;
		}
		/* Same slot exists, just needs re-upload due to VRAM dirty */
	}
	else
	{
		/* Allocate next slot via O(1) round-robin cursor, evicting previous owner from map */
		if (is4Bit)
		{
			idx = (int)(s_clut4EvictCursor++ & (PS2_CLUT4_CACHE_SLOTS - 1));
		}
		else
		{
			idx = (int)(s_clut8EvictCursor++ & (PS2_CLUT8_CACHE_SLOTS - 1));
		}
		PS2ClutSlot *evict = &cache[idx];
		if (evict->clut >= 0)
		{
			s16 *evictMap = is4Bit ? s_clut4Map[evict->semiPass] : s_clut8Map[evict->semiPass];
			evictMap[(u16)evict->clut & 0x7fffu] = -1;
		}
		mapRow[clutKey] = (s16)idx;
	}

	{
		PS2ClutSlot *slot = &cache[idx];
		const u16 *src = &s_ps1Vram[clutY * VRAM_WIDTH + clutX];
		if (s_gifPtr != s_gifBuf)
		{
			PS2Renderer_DirectFlush();
		}
		u32 tUp0 = cpu_ticks();

		if ((slot->clut >= 0) && (slot->queuedBatch == s_gifBatchId))
		{
			PS2Renderer_FlushQueue();
		}

		u8 stpFlags = 0;
		if (is4Bit)
		{
			for (int i = 0; i < 16; i++)
			{
				u16 c = (clutX + i < VRAM_WIDTH) ? src[i] : 0;
				if (c != 0)
				{
					stpFlags |= (c & 0x8000u) ? 2u : 1u;
				}
				s_clutStaging[i] = PS2Renderer_PSX15ToGS32(c, semiPass);
			}
			SyncDCache(s_clutStaging, s_clutStaging + 16);
			gsKit_texture_send(s_clutStaging, 8, 2, slot->vramAddr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
		}
		else
		{
			for (int i = 0; i < 256; i++)
			{
				int dstIdx = i;
				int blk = i & 31;
				if ((blk >= 8) && (blk < 16))
				{
					dstIdx = i + 8;
				}
				else if ((blk >= 16) && (blk < 24))
				{
					dstIdx = i - 8;
				}
				u16 c = (clutX + i < VRAM_WIDTH) ? src[i] : 0;
				if (c != 0)
				{
					stpFlags |= (c & 0x8000u) ? 2u : 1u;
				}
				s_clutStaging[dstIdx] = PS2Renderer_PSX15ToGS32(c, semiPass);
			}
			SyncDCache(s_clutStaging, s_clutStaging + 256);
			gsKit_texture_send(s_clutStaging, 16, 16, slot->vramAddr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
		}

		PS2Renderer_TexFlush();
		g_ps2ProfTexUpTicks += (u32)(cpu_ticks() - tUp0);
		g_ps2StatClutUploads++;
		slot->clut = clut;
		slot->texFormat = (u8)fmt;
		slot->semiPass = (u8)semiPass;
		slot->stpFlags = stpFlags;
		slot->gen = curGen;
		slot->validGlobalGen = s_vramGenCounter;
		slot->tex0Part = GS_SETREG_TEX0(0, 0, 0, 0, 0, 0, 0, slot->vramAddr >> 8, GS_PSM_CT32, 0, 0, 1);
		slot->queuedBatch = s_gifBatchId;
		return slot;
	}
}

int NativeRenderer_InitialiseRender(char *windowName, int width, int height, int fullscreen)
{
	(void)windowName;
	(void)width;
	(void)height;
	(void)fullscreen;

	if (s_rendererInit)
	{
		return 1;
	}

	dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
	dmaKit_chan_init(DMA_CHANNEL_GIF);

	s_gs = gsKit_init_global();
	if (s_gs == NULL)
	{
		Platform_LogError("[CTR PS2] gsKit_init_global failed\n");
		return 0;
	}

#if defined(CTR_PS2_480P)
	s_gs->Mode = GS_MODE_DTV_480P;
	s_gs->Interlace = GS_NONINTERLACED;
	s_gs->Field = GS_FRAME;
#else
	s_gs->Mode = GS_MODE_NTSC;
	s_gs->Interlace = GS_INTERLACED;
	s_gs->Field = GS_FIELD;
#endif
	s_gs->Width = PS2_SCREEN_WIDTH;
	s_gs->Height = PS2_SCREEN_HEIGHT;
	s_gs->PSM = GS_PSM_CT16;
	s_gs->PSMZ = GS_PSMZ_16;
	s_gs->ZBuffering = GS_SETTING_OFF;
	s_gs->DoubleBuffering = GS_SETTING_ON;
	s_gs->PrimAlphaEnable = GS_SETTING_ON;
	s_gs->Dithering = GS_SETTING_OFF;

	gsKit_init_screen(s_gs);
	gsKit_mode_switch(s_gs, GS_ONESHOT);
	gsKit_clear(s_gs, GS_SETREG_RGBAQ(0x00, 0x00, 0x00, 0x80, 0x00));

	s_dispFbBase[0] = s_gs->ScreenBuffer[0] / 8192;
	s_dispFbBase[1] = s_gs->ScreenBuffer[1] / 8192;
	s_dispFbWidth = s_gs->Width / 64;
	s_dispFbPsm = s_gs->PSM;
	s_pendingDispBuf = -1;

	memset(s_clut4Map, -1, sizeof(s_clut4Map));
	memset(s_clut8Map, -1, sizeof(s_clut8Map));
	memset(s_tpage8Map, -1, sizeof(s_tpage8Map));
	s_clut4EvictCursor = 0;
	s_clut8EvictCursor = 0;

	/* Direct-mapped 32 T4 slots (1.0 MiB) */
	for (int i = 0; i < PS2_TPAGE_COUNT; i++)
	{
		s_tpage4Cache[i].vramAddr = gsKit_vram_alloc(s_gs, gsKit_texture_size(256, 256, GS_PSM_T4), GSKIT_ALLOC_USERBUFFER);
		s_tpage4Cache[i].page = (s16)i;
		s_tpage4Cache[i].valid = 0;
		s_tpage4Cache[i].gen = 0;
		s_tpage4Cache[i].lastUsed = 0;
	}

	/* 16 T8 slots (512 KiB) so T8 never evicts T4! */
	for (int i = 0; i < PS2_TPAGE8_CACHE_SLOTS; i++)
	{
		s_tpage8Cache[i].vramAddr = gsKit_vram_alloc(s_gs, gsKit_texture_size(128, 256, GS_PSM_T8), GSKIT_ALLOC_USERBUFFER);
		s_tpage8Cache[i].page = -1;
		s_tpage8Cache[i].valid = 0;
		s_tpage8Cache[i].gen = 0;
		s_tpage8Cache[i].lastUsed = 0;
	}

	/* 4 wide 256x256 CT16 slots (512 KiB) for 16-bit textures (track videos / multi-page 16bpp) */
	for (int i = 0; i < PS2_TPAGE16_CACHE_SLOTS; i++)
	{
		s_tpage16Cache[i].vramAddr = gsKit_vram_alloc(s_gs, gsKit_texture_size(256, 256, GS_PSM_CT16), GSKIT_ALLOC_USERBUFFER);
		s_tpage16Cache[i].page = -1;
		s_tpage16Cache[i].valid = 0;
		s_tpage16Cache[i].gen = 0;
		s_tpage16Cache[i].lastUsed = 0;
	}

	/* 512 4-bit CLUT slots (8x2 CT32 = 256 B each -> 128 KiB) */
	for (int i = 0; i < PS2_CLUT4_CACHE_SLOTS; i++)
	{
		s_clut4Cache[i].vramAddr = gsKit_vram_alloc(s_gs, gsKit_texture_size(8, 2, GS_PSM_CT32), GSKIT_ALLOC_USERBUFFER);
		s_clut4Cache[i].clut = -1;
		s_clut4Cache[i].gen = 0;
		s_clut4Cache[i].lastUsed = 0;
	}

	/* 128 8-bit CLUT slots (16x16 CT32 = 1 KiB each -> 128 KiB) */
	for (int i = 0; i < PS2_CLUT8_CACHE_SLOTS; i++)
	{
		s_clut8Cache[i].vramAddr = gsKit_vram_alloc(s_gs, gsKit_texture_size(16, 16, GS_PSM_CT32), GSKIT_ALLOC_USERBUFFER);
		s_clut8Cache[i].clut = -1;
		s_clut8Cache[i].gen = 0;
		s_clut8Cache[i].lastUsed = 0;
	}

	/* Dedicated eDRAM buffer for PresentVRAMRect (512x256 CT16 = 256 KiB) */
	s_presentVramAddr = gsKit_vram_alloc(s_gs, gsKit_texture_size(512, 256, GS_PSM_CT16), GSKIT_ALLOC_USERBUFFER);

	g_windowWidth = PS2_SCREEN_WIDTH;
	g_windowHeight = PS2_SCREEN_HEIGHT;
	s_rendererInit = 1;

	Platform_Log("[CTR PS2] GS initialized: %dx%d CT16, free eDRAM after caches: ~%u KiB\n",
	             PS2_SCREEN_WIDTH, PS2_SCREEN_HEIGHT,
	             (unsigned)((4 * 1024 * 1024 - s_gs->CurrentPointer) / 1024));
	return 1;
}

int NativeRenderer_InitialisePSX(void)
{
	memset(s_ps1Vram, 0, sizeof(s_ps1Vram));
	s_tpageHasImageData = 0;
	s_vramGenCounter = 1;
	for (int i = 0; i < PS2_TPAGE_COUNT; i++)
	{
		s_tpageGen[i] = s_vramGenCounter;
	}
	for (int i = 0; i < VRAM_HEIGHT; i++)
	{
		s_clutZoneGen[i][0] = s_vramGenCounter;
		s_clutZoneGen[i][1] = s_vramGenCounter;
		s_clutZoneGen[i][2] = s_vramGenCounter;
		s_clutZoneGen[i][3] = s_vramGenCounter;
	}
	return 1;
}

void NativeRenderer_Shutdown(void)
{
	if (!s_rendererInit)
	{
		return;
	}

	if (s_gs != NULL)
	{
		gsKit_deinit_global(s_gs);
		s_gs = NULL;
	}

	s_rendererInit = 0;
}

void NativeRenderer_ResetDevice(void)
{
}

void PS2Renderer_WaitPendingFlip(void)
{
	while (s_pendingDispBuf >= 0)
	{
		PS2Platform_WaitNextHWVBlank();
	}
}

void NativeRenderer_BeginScene(void)
{
	if (s_gs == NULL)
	{
		return;
	}

	/* Ensure the previous frame's buffer was flipped to display before we draw into the new ActiveBuffer */
	PS2Renderer_WaitPendingFlip();

	/* Reset per-frame GS state caches */
	s_lastScissorX0 = -1;
	s_lastClipEnable = -1;
	s_lastEnableBlend = -1;
	s_lastAlphaCutout = -1;
	s_lastAlphaReg = ~0ULL;
	s_lastPrimReg = ~0ULL;
	s_lastTex0Reg = ~0ULL;
	s_lastBoundClutAddr = 0xffffffffu;
	s_texBaseSetupDone = 0;
	s_lastDrawPage = -1;
	s_gifPtr = s_gifBuf;
	s_gifOpenTag = NULL;
	s_gifOpenVerts = 0;
	s_directTextured = -1;
	s_directPage = -1;
	s_directClipValid = 0;
	s_directClipDrawable = 0;
	s_directStateKey = 0xFFFFFFFFu;
	s_gifFastLimit = NULL;
	g_ps2DrawEnvDirty = 1;
	PS2Renderer_SetScissor(0, PS2_SCREEN_WIDTH - 1, 0, PS2_SCREEN_HEIGHT - 1);
}

void NativeRenderer_EndScene(void)
{
	/* Advance collision-free 17-bit sub-pixel tag generation AFTER all DrawOTag/ParsePrimitives finish */
	g_ps2SubpixFrameGen = (g_ps2SubpixFrameGen + 1u) & 0x1FFFFu;
	if (g_ps2SubpixFrameGen == 0u)
	{
		memset(g_ps2SubpixTag, 0, sizeof(g_ps2SubpixTag));
		g_ps2SubpixFrameGen = 1u;
	}
}

void NativeRenderer_EndGpuFrame(void)
{
	PS2Renderer_DirectFlush();
	PS2Renderer_FlushQueue();
}

void NativeRenderer_FinishGpuMeasurements(void)
{
}

void NativeRenderer_UpdateSwapIntervalState(int swapInterval)
{
	(void)swapInterval;
}

void NativeRenderer_SwapWindow(void)
{
	if (s_gs == NULL)
	{
		return;
	}

	/* Wait only for GS rasterization finish (~0.2ms), NOT VSync!
	 * The hardware INTC_VBLANK_S ISR flips DISPFB2 cleanly on the next vertical blank. */
	gsKit_finish();
	int finishedBuf = s_gs->ActiveBuffer & 1;
	s_gs->ActiveBuffer ^= 1;
	gsKit_setactive(s_gs);
	s_pendingDispBuf = finishedBuf;
}

void NativeRenderer_StoreFrameBuffer(int x, int y, int w, int h)
{
	/* TODO(ps2-phase2): Readback or mirror framebuffer for ElimBG pause capture / heat warp */
	(void)x;
	(void)y;
	(void)w;
	(void)h;
}

void NativeRenderer_PresentVRAMRect(int displayX, int displayY, int displayW, int displayH)
{
	GSTEXTURE tex;

	if ((s_gs == NULL) || (displayW <= 0) || (displayH <= 0))
	{
		return;
	}
	PS2Renderer_DirectFlush();
	s_directTextured = -1;
	s_directClipValid = 0;

	int copyW = (displayW > 512) ? 512 : displayW;
	int copyH = (displayH > 256) ? 256 : displayH;
	if (displayX < 0)
	{
		displayX = 0;
	}
	if (displayY < 0)
	{
		displayY = 0;
	}
	if (displayX + copyW > VRAM_WIDTH)
	{
		copyW = VRAM_WIDTH - displayX;
	}
	if (displayY + copyH > VRAM_HEIGHT)
	{
		copyH = VRAM_HEIGHT - displayY;
	}
	if ((copyW <= 0) || (copyH <= 0))
	{
		return;
	}

	for (int row = 0; row < copyH; row++)
	{
		memcpy(&s_presentStaging[row * 512], &s_ps1Vram[(displayY + row) * VRAM_WIDTH + displayX], (size_t)copyW * sizeof(u16));
	}
	SyncDCache(s_presentStaging, s_presentStaging + 512 * copyH);

	memset(&tex, 0, sizeof(tex));
	tex.Width = 512;
	tex.Height = 256;
	tex.PSM = GS_PSM_CT16;
	tex.Vram = s_presentVramAddr;
	tex.Mem = (u32 *)s_presentStaging;
	tex.Filter = GS_FILTER_LINEAR;
	gsKit_setup_tbw(&tex);

	PS2Renderer_FlushQueue();
	gsKit_texture_send(tex.Mem, tex.Width, tex.Height, tex.Vram, tex.PSM, tex.TBW, GS_CLUT_NONE);
	PS2Renderer_TexFlush();
	s_lastPrimReg = ~0ULL;
	s_texBaseSetupDone = 0;

	PS2Renderer_SetScissor(0, PS2_SCREEN_WIDTH - 1, 0, PS2_SCREEN_HEIGHT - 1);
	PS2Renderer_ApplyAlphaAndTest(0, 0);

	gsKit_prim_sprite_texture(
	    s_gs, &tex,
	    0.0f, 0.0f,
	    0.0f, 0.0f,
	    (float)PS2_SCREEN_WIDTH, (float)PS2_SCREEN_HEIGHT,
	    (float)copyW, (float)copyH,
	    0,
	    GS_SETREG_RGBAQ(0x80, 0x80, 0x80, 0x80, 0x00));
}

void NativeRenderer_PresentVRAMDisplay(void)
{
	NativeRenderer_PresentVRAMRect(activeDispEnv.disp.x, activeDispEnv.disp.y, activeDispEnv.disp.w, activeDispEnv.disp.h);
}

void NativeRenderer_SaveVRAM(const char *outputFileName, int x, int y, int width, int height, int readFromFramebuffer)
{
	(void)outputFileName;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
	(void)readFromFramebuffer;
}

void NativeRenderer_Clear(int x, int y, int w, int h, u8 r, u8 g, u8 b)
{
	if ((s_gs == NULL) || (w <= 0) || (h <= 0))
	{
		return;
	}

	int displayX = activeDispEnv.disp.x;
	int displayY = activeDispEnv.disp.y;
	int displayW = activeDispEnv.disp.w > 0 ? activeDispEnv.disp.w : 512;
	int displayH = activeDispEnv.disp.h > 0 ? activeDispEnv.disp.h : 216;

	float sx = (float)PS2_SCREEN_WIDTH / (float)displayW;
	float sy = (float)PS2_SCREEN_HEIGHT / (float)displayH;

	float x0 = (float)(x - displayX) * sx;
	float y0 = (float)(y - displayY) * sy;
	float x1 = (float)(x + w - displayX) * sx;
	float y1 = (float)(y + h - displayY) * sy;

	if (x0 < 0.0f) x0 = 0.0f;
	if (y0 < 0.0f) y0 = 0.0f;
	if (x1 > (float)PS2_SCREEN_WIDTH) x1 = (float)PS2_SCREEN_WIDTH;
	if (y1 > (float)PS2_SCREEN_HEIGHT) y1 = (float)PS2_SCREEN_HEIGHT;
	if ((x1 <= x0) || (y1 <= y0))
	{
		return;
	}

	PS2Renderer_DirectFlush();
	s_lastEnableBlend = -1;
	s_lastAlphaCutout = -1;
	s_lastAlphaReg = ~0ULL;
	s_directTextured = -1;
	s_directClipValid = 0;
	PS2Renderer_ApplyAlphaAndTest(0, 0);
	s_lastPrimReg = ~0ULL;
	gsKit_prim_sprite(s_gs, x0, y0, x1, y1, 0, GS_SETREG_RGBAQ(r, g, b, 0x80, 0x00));
}

void NativeRenderer_ClearVRAM(int x, int y, int w, int h, u8 r, u8 g, u8 b)
{
	if ((w <= 0) || (h <= 0))
	{
		return;
	}
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > VRAM_WIDTH) w = VRAM_WIDTH - x;
	if (y + h > VRAM_HEIGHT) h = VRAM_HEIGHT - y;
	if ((w <= 0) || (h <= 0))
	{
		return;
	}

	u16 color = PS2Renderer_PackRGB24ToPSX15(r, g, b);
	u32 color32 = ((u32)color << 16) | color;
	u64 color64 = ((u64)color32 << 32) | color32;
	for (int row = 0; row < h; row++)
	{
		u16 *dst = &s_ps1Vram[(y + row) * VRAM_WIDTH + x];
		int col = 0;
		while ((col < w) && (((uintptr_t)(dst + col) & 7u) != 0))
		{
			dst[col++] = color;
		}
		u64 *dst64 = (u64 *)(dst + col);
		int count64 = (w - col) >> 2;
		for (int i = 0; i < count64; i++)
		{
			dst64[i] = color64;
		}
		col += count64 << 2;
		while (col < w)
		{
			dst[col++] = color;
		}
	}

	/* Per-frame sky/horizon/splitscreen FILL packets only clear inside the PS1 display buffers
	 * (x=0..511, y=0..215 or y=296..511) and NEVER touch textures packed in y=216..295 or x=512..1023.
	 * Skip marking TPages dirty for ANY sub-rect inside either display buffer so sky/water splits
	 * never invalidate 5-6 TPages per frame! */
	{
		const int inDispBuf0 = (x >= 0) && (x + w <= 512) && (y >= 0) && (y + h <= 216);
		const int inDispBuf1 = (x >= 0) && (x + w <= 512) && (y >= 0x128) && (y + h <= 0x128 + 216);
		if (inDispBuf0)
		{
			s_tpageHasImageData &= ~0x000000FFu;
		}
		else if (inDispBuf1)
		{
			s_tpageHasImageData &= ~0x00FF0000u;
		}
		else
		{
			PS2Renderer_MarkVRAMDirty(x, y, w, h);
		}
	}
}

void NativeRenderer_CopyVRAM(u16 *src, int x, int y, int w, int h, int dstX, int dstY)
{
	if ((w <= 0) || (h <= 0))
	{
		return;
	}

	if (src == NULL)
	{
		/* PS1 MoveImage: VRAM-to-VRAM copy from (x, y) to (dstX, dstY).
		 * Copy rows top-down or bottom-up depending on vertical overlap. */
		int rowStart = (dstY > y) ? (h - 1) : 0;
		int rowEnd = (dstY > y) ? -1 : h;
		int rowStep = (dstY > y) ? -1 : 1;

		for (int row = rowStart; row != rowEnd; row += rowStep)
		{
			int sy = y + row;
			int dy = dstY + row;
			if ((sy < 0) || (sy >= VRAM_HEIGHT) || (dy < 0) || (dy >= VRAM_HEIGHT))
			{
				continue;
			}
			int copyW = w;
			int sx = x;
			int dx = dstX;
			if (sx < 0) { copyW += sx; dx -= sx; sx = 0; }
			if (dx < 0) { copyW += dx; sx -= dx; dx = 0; }
			if (sx + copyW > VRAM_WIDTH) copyW = VRAM_WIDTH - sx;
			if (dx + copyW > VRAM_WIDTH) copyW = VRAM_WIDTH - dx;
			if (copyW > 0)
			{
				memmove(&s_ps1Vram[dy * VRAM_WIDTH + dx], &s_ps1Vram[sy * VRAM_WIDTH + sx], (size_t)copyW * sizeof(u16));
			}
		}

		PS2Renderer_MarkVRAMDirty(dstX, dstY, w, h);
		{
			int c0 = dstX >> 6, c1 = (dstX + w - 1) >> 6;
			int r0 = dstY >> 8, r1 = (dstY + h - 1) >> 8;
			if (c0 < 0) c0 = 0;
			if (c1 > 15) c1 = 15;
			if (r0 < 0) r0 = 0;
			if (r1 > 1) r1 = 1;
			for (int ty = r0; ty <= r1; ty++)
			{
				for (int tx = c0; tx <= c1; tx++)
				{
					s_tpageHasImageData |= (1u << (ty * 16 + tx));
				}
			}
		}
		return;
	}

	for (int row = 0; row < h; row++)
	{
		int dy = dstY + row;
		if ((dy < 0) || (dy >= VRAM_HEIGHT))
		{
			continue;
		}
		int copyW = w;
		int dx = dstX;
		int sx = x;
		if (dx < 0)
		{
			sx -= dx;
			copyW += dx;
			dx = 0;
		}
		if (dx + copyW > VRAM_WIDTH)
		{
			copyW = VRAM_WIDTH - dx;
		}
		if (copyW > 0)
		{
			memcpy(&s_ps1Vram[dy * VRAM_WIDTH + dx], &src[(y + row) * w + sx], (size_t)copyW * sizeof(u16));
		}
	}

	PS2Renderer_MarkVRAMDirty(dstX, dstY, w, h);
	{
		int c0 = dstX >> 6, c1 = (dstX + w - 1) >> 6;
		int r0 = dstY >> 8, r1 = (dstY + h - 1) >> 8;
		if (c0 < 0) c0 = 0;
		if (c1 > 15) c1 = 15;
		if (r0 < 0) r0 = 0;
		if (r1 > 1) r1 = 1;
		for (int ty = r0; ty <= r1; ty++)
		{
			for (int tx = c0; tx <= c1; tx++)
			{
				s_tpageHasImageData |= (1u << (ty * 16 + tx));
			}
		}
	}
}

void NativeRenderer_ReadVRAM(u16 *dst, int x, int y, int dstW, int dstH)
{
	if ((dst == NULL) || (dstW <= 0) || (dstH <= 0))
	{
		return;
	}

	for (int row = 0; row < dstH; row++)
	{
		int sy = y + row;
		if ((sy < 0) || (sy >= VRAM_HEIGHT))
		{
			memset(&dst[row * dstW], 0, (size_t)dstW * sizeof(u16));
			continue;
		}
		for (int col = 0; col < dstW; col++)
		{
			int sx = x + col;
			dst[row * dstW + col] = ((sx >= 0) && (sx < VRAM_WIDTH)) ? s_ps1Vram[sy * VRAM_WIDTH + sx] : 0;
		}
	}
}

void NativeRenderer_UpdateVRAM(void)
{
	/* Lazy per-TPage/CLUT uploads happen on demand during DrawTriangles */
}

int NativeRenderer_GetVRAMStateSize(void)
{
	return (int)sizeof(s_ps1Vram);
}

int NativeRenderer_CaptureVRAMState(void *dst, int dstSize)
{
	if ((dst == NULL) || (dstSize < (int)sizeof(s_ps1Vram)))
	{
		return 0;
	}

	memcpy(dst, s_ps1Vram, sizeof(s_ps1Vram));
	return 1;
}

int NativeRenderer_RestoreVRAMState(const void *src, int srcSize)
{
	if ((src == NULL) || (srcSize < (int)sizeof(s_ps1Vram)))
	{
		return 0;
	}

	memcpy(s_ps1Vram, src, sizeof(s_ps1Vram));
	PS2Renderer_MarkVRAMDirty(0, 0, VRAM_WIDTH, VRAM_HEIGHT);
	return 1;
}

TextureID NativeRenderer_GetVRAMTexture(void)
{
	return PS2_VRAM_TEXTURE_ID;
}

TextureID NativeRenderer_GetWhiteTexture(void)
{
	return PS2_WHITE_TEXTURE_ID;
}

void NativeRenderer_SetBlendMode(BlendMode blendMode)
{
	s_blendMode = blendMode;
}

void NativeRenderer_SetStencilMode(int drawPrim)
{
	(void)drawPrim;
}

void NativeRenderer_SetOffscreenState(const RECT16 *offscreenRect, int enable)
{
	(void)offscreenRect;
	s_offscreen = enable ? 1 : 0;
}

void NativeRenderer_SetProjection(const RECT16 *drawRect, const DISPENV *displayEnv, int offscreen)
{
	int newW = s_projW;
	int newH = s_projH;
	if (offscreen && (drawRect != NULL))
	{
		newW = drawRect->w > 0 ? drawRect->w : 1;
		newH = drawRect->h > 0 ? drawRect->h : 1;
	}
	else if (displayEnv != NULL)
	{
		newW = displayEnv->disp.w > 0 ? displayEnv->disp.w : 512;
		newH = displayEnv->disp.h > 0 ? displayEnv->disp.h : 216;
	}

	if ((newW == s_projW) && (newH == s_projH))
	{
		return;
	}

	s_projW = newW;
	s_projH = newH;
	s_scaleX = (float)PS2_SCREEN_WIDTH / (float)s_projW;
	s_scaleY = (float)PS2_SCREEN_HEIGHT / (float)s_projH;
	s_scaleXFix = (s32)((((s64)PS2_SCREEN_WIDTH << 14) + (s_projW >> 1)) / s_projW);
	s_scaleYFix = (s32)((((s64)PS2_SCREEN_HEIGHT << 14) + (s_projH >> 1)) / s_projH);
}

void NativeRenderer_SetupClipMode(const RECT16 *clipRect, const DISPENV *displayEnv, int enable)
{
	if (s_gs == NULL)
	{
		return;
	}
	g_ps2DrawEnvDirty = 1;
	s_directStateKey = 0xFFFFFFFFu;

	if (!enable || (clipRect == NULL) || (displayEnv == NULL) || (displayEnv->disp.w <= 0) || (displayEnv->disp.h <= 0))
	{
		s_lastClipEnable = 0;
		PS2Renderer_SetScissor(0, PS2_SCREEN_WIDTH - 1, 0, PS2_SCREEN_HEIGHT - 1);
		return;
	}

	if ((s_lastClipEnable == 1) &&
	    (clipRect->x == s_lastClipRect.x) && (clipRect->y == s_lastClipRect.y) &&
	    (clipRect->w == s_lastClipRect.w) && (clipRect->h == s_lastClipRect.h) &&
	    (displayEnv->disp.x == s_lastClipDisp.x) && (displayEnv->disp.y == s_lastClipDisp.y) &&
	    (displayEnv->disp.w == s_lastClipDisp.w) && (displayEnv->disp.h == s_lastClipDisp.h))
	{
		return;
	}

	s_lastClipEnable = 1;
	s_lastClipRect = *clipRect;
	s_lastClipDisp = displayEnv->disp;

	if ((clipRect->w <= 0) || (clipRect->h <= 0))
	{
		PS2Renderer_SetScissor(0, 0, 0, 0);
		return;
	}

	int x0 = ((int)(clipRect->x - displayEnv->disp.x) * PS2_SCREEN_WIDTH) / displayEnv->disp.w;
	int y0 = ((int)(clipRect->y - displayEnv->disp.y) * PS2_SCREEN_HEIGHT) / displayEnv->disp.h;
	int x1 = ((int)(clipRect->x + clipRect->w - displayEnv->disp.x) * PS2_SCREEN_WIDTH) / displayEnv->disp.w - 1;
	int y1 = ((int)(clipRect->y + clipRect->h - displayEnv->disp.y) * PS2_SCREEN_HEIGHT) / displayEnv->disp.h - 1;

	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 >= PS2_SCREEN_WIDTH) x1 = PS2_SCREEN_WIDTH - 1;
	if (y1 >= PS2_SCREEN_HEIGHT) y1 = PS2_SCREEN_HEIGHT - 1;
	if (x1 < x0) x1 = x0;
	if (y1 < y0) y1 = y0;

	PS2Renderer_SetScissor(x0, x1, y0, y1);
}

void NativeRenderer_SetTexture(TextureID texture, TexFormat texFormat)
{
	s_boundTexture = g_dbg_texturelessMode ? PS2_WHITE_TEXTURE_ID : texture;
	s_boundTexFormat = texFormat;
	s_semiTransPass = 0;
}

void NativeRenderer_SetOverrideTextureSize(int width, int height)
{
	(void)width;
	(void)height;
}

void NativeRenderer_SetPSXTextureSemiTransPass(int pass)
{
	s_semiTransPass = pass;
}

void NativeRenderer_SetPSXTextureOutputSTP(int enabled)
{
	(void)enabled;
}

void NativeRenderer_SetPSXDrawMaskSet(int maskSet)
{
	(void)maskSet;
}

void NativeRenderer_UpdateVertexBuffer(const GrVertex *vertices, int count)
{
	s_vertexPtr = vertices;
	s_vertexCount = count;
}

void NativeRenderer_DrawTriangles(int startVertex, int triangles)
{
	if (s_gifPtr != s_gifBuf)
	{
		PS2Renderer_DirectFlush();
		s_lastEnableBlend = -1;
		s_lastAlphaCutout = -1;
		s_lastAlphaReg = ~0ULL;
	}
	s_directTextured = -1;
	s_directClipValid = 0;
	if ((s_gs == NULL) || (s_vertexPtr == NULL) || (triangles <= 0) || s_offscreen)
	{
		return;
	}

	if ((startVertex < 0) || (startVertex + triangles * 3 > s_vertexCount))
	{
		return;
	}

	g_ps2StatTris += (u32)triangles;

	const int textured = (s_boundTexture == PS2_VRAM_TEXTURE_ID);
	const int enableBlend = (s_blendMode != BM_NONE);
	const int offX = s_gs->OffsetX;
	const int offY = s_gs->OffsetY;
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;

	PS2Renderer_ApplyAlphaAndTest(enableBlend, textured);

	if (!textured)
	{
		PS2Renderer_SetPrimReg(0, enableBlend);

		/* Emit untextured Gouraud triangles in fast GIF_FLG_REGLIST batches (RGBAQ + XYZ2 = 16 B/vert = 48 B/tri) */
		const int maxBatchTris = 128;
		int t = 0;
		while (t < triangles)
		{
			int batch = triangles - t;
			if (batch > maxBatchTris)
			{
				batch = maxBatchTris;
			}
			int numVerts = batch * 3;
			int dataQwords = numVerts; /* 2 u64 per vert = 1 qword per vert */
			u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, dataQwords, dataQwords * 16, GIF_AD);
			if (p_data == NULL)
			{
				break;
			}
			*p_data++ = GIF_TAG((u64)numVerts, 1, 0, 0, GSKIT_GIF_FLG_REGLIST, 2);
			*p_data++ = ((u64)GS_RGBAQ << 0) | ((u64)GS_XYZ2 << 4);

			const GrVertex *v = &s_vertexPtr[startVertex + t * 3];
			for (int i = 0; i < numVerts; i++, v++)
			{
				int ix = (((s32)v->x * sxFix + 8192) >> 14) + offX;
				int iy = (((s32)v->y * syFix + 8192) >> 14) + offY;
				*p_data++ = GS_SETREG_RGBAQ(v->r, v->g, v->b, 0x80, 0x00);
				*p_data++ = GS_SETREG_XYZ2(ix, iy, 0);
			}
			t += batch;
		}
		return;
	}

	/* Textured triangles: bind TEX0_1 (TCC=1 RGBA!) once per (page, clut) and emit fast REGLIST batches (72 B/tri!) */
	PS2Renderer_SetPrimReg(1, enableBlend);

	const TexFormat texFmt = s_boundTexFormat;
	const int is16Bit = (texFmt == TF_16_BIT);
	const u32 psm = (texFmt == TF_4_BIT) ? GS_PSM_T4 : ((texFmt == TF_8_BIT) ? GS_PSM_T8 : GS_PSM_CT16);
	const u32 tbw = (texFmt == TF_8_BIT) ? 2u : 4u;
	const int tw = (texFmt == TF_8_BIT) ? 7 : 8;
	const int th = 8;

	int t = 0;

	while (t < triangles)
	{
		const GrVertex *vHead = &s_vertexPtr[startVertex + t * 3];
		s16 page = vHead->page;
		s16 clut = vHead->clut;

		/* Group consecutive triangles sharing this exact (page, clut) into one REGLIST packet (up to 64 tris) */
		int batch = 1;
		while ((t + batch < triangles) && (batch < 64))
		{
			const GrVertex *vn = &s_vertexPtr[startVertex + (t + batch) * 3];
			if ((vn->page != page) || (!is16Bit && (vn->clut != clut)))
			{
				break;
			}
			batch++;
		}

		if ((page != s_lastDrawPage) || (!is16Bit && (clut != s_lastDrawClut)) ||
		    ((int)texFmt != s_lastDrawFmt) || (s_semiTransPass != s_lastDrawSemiPass))
		{
			s_lastDrawSkip = 0;
			u32 clutAddr = 0;
			if (!is16Bit)
			{
				PS2ClutSlot *clSlot = PS2Renderer_GetOrUploadClut(clut, texFmt, s_semiTransPass);
				if (((s_semiTransPass == 1) && ((clSlot->stpFlags & 1u) == 0)) ||
				    ((s_semiTransPass == 2) && ((clSlot->stpFlags & 2u) == 0)))
				{
					s_lastDrawSkip = 1;
					s_lastDrawPage = page;
					s_lastDrawClut = clut;
					s_lastDrawFmt = (int)texFmt;
					s_lastDrawSemiPass = s_semiTransPass;
					t += batch;
					continue;
				}
				clutAddr = clSlot->vramAddr;
			}
			PS2TPageSlot *tpSlot = PS2Renderer_GetOrUploadTPage(page, texFmt);
			if (tpSlot == NULL)
			{
				s_lastDrawSkip = 1;
				s_lastDrawPage = page;
				s_lastDrawClut = clut;
				s_lastDrawFmt = (int)texFmt;
				s_lastDrawSemiPass = s_semiTransPass;
				t += batch;
				continue;
			}
			PS2Renderer_BindPS1TextureFast(tpSlot->vramAddr, tbw, psm, tw, th, clutAddr);
			s_lastDrawPage = page;
			s_lastDrawClut = clut;
			s_lastDrawFmt = (int)texFmt;
			s_lastDrawSemiPass = s_semiTransPass;
		}
		else if (s_lastDrawSkip)
		{
			t += batch;
			continue;
		}

		int numVerts = batch * 3;
		int totalU64 = numVerts * 3;
		int dataQwords = (totalU64 + 1) >> 1;
		u64 *p_data = (u64 *)gsKit_heap_alloc(s_gs, dataQwords, dataQwords * 16, GIF_AD);
		if (p_data != NULL)
		{
			*p_data++ = GIF_TAG((u64)numVerts, 1, 0, 0, GSKIT_GIF_FLG_REGLIST, 3);
			*p_data++ = ((u64)GS_RGBAQ << 0) | ((u64)GS_UV << 4) | ((u64)GS_XYZ2 << 8);

			const GrVertex *v = &s_vertexPtr[startVertex + t * 3];
			if (!g_cfg_bilinearFiltering)
			{
				for (int tri = 0; tri < batch; tri++, v += 3)
				{
					const int ix0 = (((s32)v[0].x * sxFix + 8192) >> 14) + offX;
					const int iy0 = (((s32)v[0].y * syFix + 8192) >> 14) + offY;
					const int ix1 = (((s32)v[1].x * sxFix + 8192) >> 14) + offX;
					const int iy1 = (((s32)v[1].y * syFix + 8192) >> 14) + offY;
					const int ix2 = (((s32)v[2].x * sxFix + 8192) >> 14) + offX;
					const int iy2 = (((s32)v[2].y * syFix + 8192) >> 14) + offY;

					p_data[0] = GS_SETREG_RGBAQ(v[0].r, v[0].g, v[0].b, 0x80, 0x00);
					p_data[1] = GS_SETREG_UV((int)v[0].u << 4, (int)v[0].v << 4);
					p_data[2] = GS_SETREG_XYZ2(ix0, iy0, 0);

					p_data[3] = GS_SETREG_RGBAQ(v[1].r, v[1].g, v[1].b, 0x80, 0x00);
					p_data[4] = GS_SETREG_UV((int)v[1].u << 4, (int)v[1].v << 4);
					p_data[5] = GS_SETREG_XYZ2(ix1, iy1, 0);

					p_data[6] = GS_SETREG_RGBAQ(v[2].r, v[2].g, v[2].b, 0x80, 0x00);
					p_data[7] = GS_SETREG_UV((int)v[2].u << 4, (int)v[2].v << 4);
					p_data[8] = GS_SETREG_XYZ2(ix2, iy2, 0);
					p_data += 9;
				}
			}
			else
			{
				for (int i = 0; i < numVerts; i++, v++)
				{
					int ix = (((s32)v->x * sxFix + 8192) >> 14) + offX;
					int iy = (((s32)v->y * syFix + 8192) >> 14) + offY;
					int iu = ((int)v->u << 4) + ((int)v->tcx << 3);
					int iv = ((int)v->v << 4) + ((int)v->tcy << 3);
					if (iu < 0) iu = 0;
					if (iv < 0) iv = 0;

					*p_data++ = GS_SETREG_RGBAQ(v->r, v->g, v->b, 0x80, 0x00);
					*p_data++ = GS_SETREG_UV(iu, iv);
					*p_data++ = GS_SETREG_XYZ2(ix, iy, 0);
				}
			}
			if (totalU64 & 1)
			{
				*p_data++ = 0;
			}
		}

		t += batch;
	}
}

internal inline void PS2Gif_CloseTag(void)
{
	if (s_gifOpenTag == NULL)
	{
		return;
	}
	const int verts = s_gifOpenVerts;
	if (s_gifOpenTextured)
	{
		s_gifOpenTag[0] = GIF_TAG((u64)verts, 1, 0, 0, GSKIT_GIF_FLG_REGLIST, 3);
		if (verts & 1)
		{
			*s_gifPtr++ = 0ULL;
		}
	}
	else
	{
		s_gifOpenTag[0] = GIF_TAG((u64)verts, 1, 0, 0, GSKIT_GIF_FLG_REGLIST, 2);
	}
	g_ps2StatTris += (u32)(verts / 3);
	s_gifOpenTag = NULL;
	s_gifOpenVerts = 0;
	s_directStateKey = 0xFFFFFFFFu;
}

void PS2Renderer_DirectFlush(void)
{
	PS2Gif_CloseTag();
	s_directStateKey = 0xFFFFFFFFu;
	if ((s_gifPtr == s_gifBuf) || (s_gs == NULL))
	{
		s_gifPtr = s_gifBuf;
		return;
	}

	const u32 qwords = (u32)((s_gifPtr - s_gifBuf) >> 1);
	SyncDCache(s_gifBuf, s_gifPtr);
	dmaKit_send(DMA_CHANNEL_GIF, s_gifBuf, qwords);
	s_gifBatchId++;
	s_gifPtr = s_gifBuf;
}

internal inline void PS2Gif_EnsureStarted(void)
{
	if (s_gifPtr == s_gifBuf)
	{
		PS2Renderer_FlushQueue();
	}
	else if (s_gifPtr >= (s_gifBuf + (PS2_GIF_BUF_U64 - 160u)))
	{
		PS2Renderer_DirectFlush();
	}
}

internal int __attribute__((noinline)) PS2Renderer_DirectEnsureClipSlow(void)
{
	g_ps2DrawEnvDirty = 0;
	if ((s_gs == NULL) || !activeDrawEnv.dfe || (activeDrawEnv.clip.w <= 0) || (activeDrawEnv.clip.h <= 0))
	{
		s_directClipDrawable = 0;
		s_directStateKey = 0xFFFFFFFFu;
		return 0;
	}
	u64 clipPack, dispPack;
	memcpy(&clipPack, &activeDrawEnv.clip, sizeof(u64));
	memcpy(&dispPack, &activeDispEnv.disp, sizeof(u64));

	if (!s_directClipValid || (s_directDfe != activeDrawEnv.dfe) ||
	    (clipPack != s_directClipPacked) || (dispPack != s_directDispPacked))
	{
		PS2Gif_CloseTag();
		PS2Gif_EnsureStarted();

		int x0 = 0, y0 = 0, x1 = PS2_SCREEN_WIDTH - 1, y1 = PS2_SCREEN_HEIGHT - 1;
		if ((activeDispEnv.disp.w > 0) && (activeDispEnv.disp.h > 0))
		{
			x0 = ((int)(activeDrawEnv.clip.x - activeDispEnv.disp.x) * PS2_SCREEN_WIDTH) / activeDispEnv.disp.w;
			y0 = ((int)(activeDrawEnv.clip.y - activeDispEnv.disp.y) * PS2_SCREEN_HEIGHT) / activeDispEnv.disp.h;
			x1 = ((int)(activeDrawEnv.clip.x + activeDrawEnv.clip.w - activeDispEnv.disp.x) * PS2_SCREEN_WIDTH) / activeDispEnv.disp.w - 1;
			y1 = ((int)(activeDrawEnv.clip.y + activeDrawEnv.clip.h - activeDispEnv.disp.y) * PS2_SCREEN_HEIGHT) / activeDispEnv.disp.h - 1;
			if (x0 < 0) x0 = 0;
			if (y0 < 0) y0 = 0;
			if (x1 >= PS2_SCREEN_WIDTH) x1 = PS2_SCREEN_WIDTH - 1;
			if (y1 >= PS2_SCREEN_HEIGHT) y1 = PS2_SCREEN_HEIGHT - 1;
			if (x1 < x0) x1 = x0;
			if (y1 < y0) y1 = y0;
		}
		if ((x0 != s_lastScissorX0) || (x1 != s_lastScissorX1) || (y0 != s_lastScissorY0) || (y1 != s_lastScissorY1))
		{
			u64 *p = s_gifPtr;
			p[0] = GIF_TAG_AD(1);
			p[1] = GIF_AD;
			p[2] = GS_SETREG_SCISSOR(x0, x1, y0, y1);
			p[3] = GS_SCISSOR_1;
			s_gifPtr = p + 4;
			s_lastScissorX0 = x0;
			s_lastScissorX1 = x1;
			s_lastScissorY0 = y0;
			s_lastScissorY1 = y1;
		}
		NativeRenderer_SetProjection(&activeDrawEnv.clip, &activeDispEnv, 0);
		s_lastClipEnable = 1;
		s_lastClipRect = activeDrawEnv.clip;
		s_lastClipDisp = activeDispEnv.disp;
		s_directClipPacked = clipPack;
		s_directDispPacked = dispPack;
		s_directDfe = activeDrawEnv.dfe;
		s_directOfsRawX = activeDrawEnv.ofs[0];
		s_directOfsRawY = activeDrawEnv.ofs[1];
		s_directOfsX16 = (s32)(activeDrawEnv.ofs[0] - activeDispEnv.disp.x) << 4;
		s_directOfsY16 = (s32)(activeDrawEnv.ofs[1] - activeDispEnv.disp.y) << 4;
		s_directClipValid = 1;
	}
	else if ((s_directOfsRawX != activeDrawEnv.ofs[0]) || (s_directOfsRawY != activeDrawEnv.ofs[1]))
	{
		s_directOfsRawX = activeDrawEnv.ofs[0];
		s_directOfsRawY = activeDrawEnv.ofs[1];
		s_directOfsX16 = (s32)(activeDrawEnv.ofs[0] - activeDispEnv.disp.x) << 4;
		s_directOfsY16 = (s32)(activeDrawEnv.ofs[1] - activeDispEnv.disp.y) << 4;
	}
	s_directBiasX = s_directOfsX16 * s_scaleXFix + 8192 + (s_gs->OffsetX << 14);
	s_directBiasY = s_directOfsY16 * s_scaleYFix + 8192 + (s_gs->OffsetY << 14);
	s_directClipDrawable = 1;
	return 1;
}

internal inline int PS2Renderer_DirectEnsureClip(void)
{
	if (__builtin_expect(!g_ps2DrawEnvDirty, 1))
	{
		return s_directClipDrawable;
	}
	return PS2Renderer_DirectEnsureClipSlow();
}

internal int __attribute__((noinline)) PS2Renderer_DirectPrepareTexturedSlow(BlendMode blendMode, TexFormat texFmt, s16 page, s16 clut, int semiPass, int needVerts, u32 stateKey)
{
	if ((s_gs == NULL) || !PS2Renderer_DirectEnsureClip())
	{
		return 0;
	}
	const int is16Bit = (texFmt == TF_16_BIT);
	if ((s_directTextured == 1) && (s_directBlend == blendMode) && (s_directSemiPass == semiPass) &&
	    (s_directFmt == texFmt) && (s_directPage == page) && (is16Bit || (s_directClut == clut)))
	{
		if (s_directSkip)
		{
			return 0;
		}
		if ((s_gifOpenTag != NULL) && ((s_gifOpenVerts + needVerts) < 3000) &&
		    (s_gifPtr < (s_gifBuf + (PS2_GIF_BUF_U64 - 64u))))
		{
			u64 *bufEnd = s_gifBuf + (PS2_GIF_BUF_U64 - 64u);
			u64 *tagEnd = s_gifOpenTag + (2u + 2988u * 3u);
			s_gifFastLimit = (tagEnd < bufEnd) ? tagEnd : bufEnd;
			s_directStateKey = stateKey;
			return 1;
		}
	}

	PS2Gif_CloseTag();
	PS2Gif_EnsureStarted();

	u64 tex0 = 0;
	u32 clutAddr = 0;
	const int p = page & 31;
	const u32 gGen = s_vramGenCounter;
	int fastHit = 0;

	if (texFmt == TF_4_BIT)
	{
		PS2TPageSlot *tp = &s_tpage4Cache[p];
		int clIdx = (int)s_clut4Map[semiPass][(u16)clut & 0x7fffu];
		if ((clIdx >= 0) && (tp->validGlobalGen == gGen) && (s_clut4Cache[clIdx].validGlobalGen == gGen))
		{
			PS2ClutSlot *cl = &s_clut4Cache[clIdx];
			clutAddr = cl->vramAddr;
			tex0 = tp->tex0Part | cl->tex0Part;
			if (clutAddr == s_lastBoundClutAddr)
			{
				tex0 &= ~(1ULL << 61);
			}
			tp->queuedBatch = s_gifBatchId;
			cl->queuedBatch = s_gifBatchId;
			fastHit = 1;
		}
	}
	else if (texFmt == TF_8_BIT)
	{
		int tpIdx = (int)s_tpage8Map[p];
		int clIdx = (int)s_clut8Map[semiPass][(u16)clut & 0x7fffu];
		if ((tpIdx >= 0) && (clIdx >= 0) && (s_tpage8Cache[tpIdx].validGlobalGen == gGen) && (s_clut8Cache[clIdx].validGlobalGen == gGen))
		{
			PS2TPageSlot *tp = &s_tpage8Cache[tpIdx];
			PS2ClutSlot *cl = &s_clut8Cache[clIdx];
			clutAddr = cl->vramAddr;
			tex0 = tp->tex0Part | cl->tex0Part;
			if (clutAddr == s_lastBoundClutAddr)
			{
				tex0 &= ~(1ULL << 61);
			}
			tp->queuedBatch = s_gifBatchId;
			cl->queuedBatch = s_gifBatchId;
			fastHit = 1;
		}
	}

	if (!fastHit)
	{
		u64 clPart = 0;
		if (!is16Bit)
		{
			PS2ClutSlot *clSlot = PS2Renderer_GetOrUploadClut(clut, texFmt, semiPass);
			clutAddr = clSlot->vramAddr;
			clPart = clSlot->tex0Part;
		}
		PS2TPageSlot *tpSlot = PS2Renderer_GetOrUploadTPage(page, texFmt);
		if (tpSlot == NULL)
		{
			s_directSkip = 1;
			s_directTextured = 1;
			s_directBlend = blendMode;
			s_directSemiPass = semiPass;
			s_directFmt = texFmt;
			s_directPage = page;
			s_directClut = clut;
			s_directStateKey = 0xFFFFFFFFu;
			return 0;
		}
		PS2Gif_EnsureStarted();
		tex0 = tpSlot->tex0Part | clPart;
		if (!is16Bit && (clutAddr == s_lastBoundClutAddr))
		{
			tex0 &= ~(1ULL << 61);
		}
	}

	s_directSkip = 0;
	const int enableBlend = (blendMode != BM_NONE);
	const u64 alphaReg = (enableBlend && (blendMode == BM_AVERAGE) && (semiPass == 3))
	                         ? GS_SETREG_ALPHA(0, 1, 0, 1, 0x00)
	                         : PS2Renderer_GetGSAlphaReg(enableBlend ? blendMode : BM_NONE);
	const u64 primVal = GS_SETREG_PRIM(GS_PRIM_PRIM_TRIANGLE, 1, 1, 0, enableBlend ? 1 : 0, 0, 1, 0, 0);

	u64 *adTag = s_gifPtr;
	u64 *pOut = adTag + 2;
	int adCount = 0;

	if (!s_texBaseSetupDone)
	{
		const int flt = g_cfg_bilinearFiltering ? GS_FILTER_LINEAR : GS_FILTER_NEAREST;
		pOut[0] = GS_SETREG_TEX1(1, 0, flt, flt, 0, 0, 0);
		pOut[1] = GS_TEX1_1;
		pOut[2] = GS_SETREG_TEXA(0x80, 1, 0x80);
		pOut[3] = GS_TEXA;
		pOut += 4;
		adCount += 2;
		s_texBaseSetupDone = 1;
	}
	if (s_lastAlphaCutout != 1)
	{
		pOut[0] = 0x3000DULL; /* ATE=1, ATST=GREATER, AREF=0, AFAIL=KEEP, ZTE=1, ZTST=ALWAYS */
		pOut[1] = GS_TEST_1;
		pOut += 2;
		adCount++;
		s_lastAlphaCutout = 1;
	}
	if ((enableBlend != s_lastEnableBlend) || (alphaReg != s_lastAlphaReg))
	{
		pOut[0] = alphaReg;
		pOut[1] = GS_ALPHA_1;
		pOut += 2;
		adCount++;
		s_lastEnableBlend = enableBlend;
		s_lastAlphaReg = alphaReg;
	}
	if (primVal != s_lastPrimReg)
	{
		pOut[0] = primVal;
		pOut[1] = GS_PRIM;
		pOut += 2;
		adCount++;
		s_lastPrimReg = primVal;
	}
	if (tex0 != s_lastTex0Reg)
	{
		pOut[0] = tex0;
		pOut[1] = GS_TEX0_1;
		pOut += 2;
		adCount++;
		s_lastTex0Reg = tex0;
		if (!is16Bit)
		{
			s_lastBoundClutAddr = clutAddr;
		}
	}

	if (adCount > 0)
	{
		adTag[0] = GIF_TAG_AD((u64)adCount);
		adTag[1] = GIF_AD;
		s_gifPtr = pOut;
	}

	s_gifOpenTag = s_gifPtr;
	s_gifOpenTextured = 1;
	s_gifOpenVerts = 0;
	s_gifPtr[0] = 0ULL;
	s_gifPtr[1] = ((u64)GS_RGBAQ << 0) | ((u64)GS_UV << 4) | ((u64)GS_XYZ2 << 8);
	s_gifPtr += 2;

	s_directTextured = 1;
	s_directBlend = blendMode;
	s_directSemiPass = semiPass;
	s_directFmt = texFmt;
	s_directPage = page;
	s_directClut = clut;
	s_lastDrawPage = page;
	s_lastDrawClut = clut;
	s_lastDrawFmt = (int)texFmt;
	s_lastDrawSemiPass = semiPass;
	s_lastDrawSkip = 0;

	{
		u64 *bufEnd = s_gifBuf + (PS2_GIF_BUF_U64 - 64u);
		u64 *tagEnd = s_gifOpenTag + (2u + 2988u * 3u);
		s_gifFastLimit = (tagEnd < bufEnd) ? tagEnd : bufEnd;
		s_directStateKey = stateKey;
	}
	return 1;
}

internal inline int PS2Renderer_DirectPrepareTextured(BlendMode blendMode, TexFormat texFmt, s16 page, s16 clut, int semiPass, int needVerts)
{
	const u32 clutKey = (texFmt == TF_16_BIT) ? 0u : ((u32)(u16)clut & 0x7FFFu);
	const u32 stateKey = (clutKey << 16) | ((u32)(page & 31) << 11) | ((u32)(texFmt & 3) << 9) |
	                     ((u32)(blendMode & 7) << 6) | ((u32)(semiPass & 3) << 4);
	if (__builtin_expect((s_directStateKey == stateKey) && (s_gifPtr < s_gifFastLimit), 1))
	{
		return 1;
	}
	return PS2Renderer_DirectPrepareTexturedSlow(blendMode, texFmt, page, clut, semiPass, needVerts, stateKey);
}

internal int __attribute__((noinline)) PS2Renderer_DirectPrepareUntexturedSlow(BlendMode blendMode, int needVerts, u32 stateKey)
{
	if ((s_gs == NULL) || !PS2Renderer_DirectEnsureClip())
	{
		return 0;
	}
	if ((s_directTextured == 0) && (s_directBlend == blendMode) && (s_gifOpenTag != NULL) &&
	    ((s_gifOpenVerts + needVerts) < 3000) && (s_gifPtr < (s_gifBuf + (PS2_GIF_BUF_U64 - 64u))))
	{
		u64 *bufEnd = s_gifBuf + (PS2_GIF_BUF_U64 - 64u);
		u64 *tagEnd = s_gifOpenTag + (2u + 2988u * 2u);
		s_gifFastLimit = (tagEnd < bufEnd) ? tagEnd : bufEnd;
		s_directStateKey = stateKey;
		return 1;
	}

	PS2Gif_CloseTag();
	PS2Gif_EnsureStarted();

	const int enableBlend = (blendMode != BM_NONE);
	const u64 alphaReg = PS2Renderer_GetGSAlphaReg(enableBlend ? blendMode : BM_NONE);
	const u64 primVal = GS_SETREG_PRIM(GS_PRIM_PRIM_TRIANGLE, 1, 0, 0, enableBlend ? 1 : 0, 0, 0, 0, 0);

	u64 *adTag = s_gifPtr;
	u64 *pOut = adTag + 2;
	int adCount = 0;

	if (s_lastAlphaCutout != 0)
	{
		pOut[0] = 0x30002ULL; /* ATE=0, ATST=ALWAYS, ZTE=1, ZTST=ALWAYS */
		pOut[1] = GS_TEST_1;
		pOut += 2;
		adCount++;
		s_lastAlphaCutout = 0;
	}
	if ((enableBlend != s_lastEnableBlend) || (alphaReg != s_lastAlphaReg))
	{
		pOut[0] = alphaReg;
		pOut[1] = GS_ALPHA_1;
		pOut += 2;
		adCount++;
		s_lastEnableBlend = enableBlend;
		s_lastAlphaReg = alphaReg;
	}
	if (primVal != s_lastPrimReg)
	{
		pOut[0] = primVal;
		pOut[1] = GS_PRIM;
		pOut += 2;
		adCount++;
		s_lastPrimReg = primVal;
	}
	if (adCount > 0)
	{
		adTag[0] = GIF_TAG_AD((u64)adCount);
		adTag[1] = GIF_AD;
		s_gifPtr = pOut;
	}

	s_gifOpenTag = s_gifPtr;
	s_gifOpenTextured = 0;
	s_gifOpenVerts = 0;
	s_gifPtr[0] = 0ULL;
	s_gifPtr[1] = ((u64)GS_RGBAQ << 0) | ((u64)GS_XYZ2 << 4);
	s_gifPtr += 2;

	s_directTextured = 0;
	s_directBlend = blendMode;
	s_directSemiPass = 0;
	s_directSkip = 0;
	{
		u64 *bufEnd = s_gifBuf + (PS2_GIF_BUF_U64 - 64u);
		u64 *tagEnd = s_gifOpenTag + (2u + 2988u * 2u);
		s_gifFastLimit = (tagEnd < bufEnd) ? tagEnd : bufEnd;
		s_directStateKey = stateKey;
	}
	return 1;
}

internal inline int PS2Renderer_DirectPrepareUntextured(BlendMode blendMode, int needVerts)
{
	const u32 stateKey = 0x80000000u | (u32)(blendMode & 7);
	if (__builtin_expect((s_directStateKey == stateKey) && (s_gifPtr < s_gifFastLimit), 1))
	{
		return 1;
	}
	return PS2Renderer_DirectPrepareUntexturedSlow(blendMode, needVerts, stateKey);
}

internal inline u8 PS2Renderer_GetClutStpFlagsFast(s16 clut, TexFormat texFmt)
{
	const int clutKey = (int)((u16)clut & 0x7fffu);
	if (texFmt == TF_4_BIT)
	{
		int idx = (int)s_clut4Map[2][clutKey];
		if ((idx >= 0) && (s_clut4Cache[idx].validGlobalGen == s_vramGenCounter))
		{
			return s_clut4Cache[idx].stpFlags;
		}
	}
	else if (texFmt == TF_8_BIT)
	{
		int idx = (int)s_clut8Map[2][clutKey];
		if ((idx >= 0) && (s_clut8Cache[idx].validGlobalGen == s_vramGenCounter))
		{
			return s_clut8Cache[idx].stpFlags;
		}
	}
	return PS2Renderer_GetOrUploadClut(clut, texFmt, 2)->stpFlags;
}

internal inline void PS2Renderer_WriteGT4Verts(const POLY_GT4 *poly, u32 xy0, u32 xy1, u32 xy2, u32 xy3)
{
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;
	const s32 biasX = s_directBiasX;
	const s32 biasY = s_directBiasY;

	const u64 c0 = GS_SETREG_RGBAQ(poly->r0, poly->g0, poly->b0, 0x80, 0x00);
	const u64 u0 = GS_SETREG_UV((int)poly->u0 << 4, (int)poly->v0 << 4);
	const u64 p0 = GS_SETREG_XYZ2(((s32)(s16)xy0 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy0 >> 16) * syFix + biasY) >> 14, 0);

	const u64 c1 = GS_SETREG_RGBAQ(poly->r1, poly->g1, poly->b1, 0x80, 0x00);
	const u64 u1 = GS_SETREG_UV((int)poly->u1 << 4, (int)poly->v1 << 4);
	const u64 p1 = GS_SETREG_XYZ2(((s32)(s16)xy1 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy1 >> 16) * syFix + biasY) >> 14, 0);

	const u64 c2 = GS_SETREG_RGBAQ(poly->r2, poly->g2, poly->b2, 0x80, 0x00);
	const u64 u2 = GS_SETREG_UV((int)poly->u2 << 4, (int)poly->v2 << 4);
	const u64 p2 = GS_SETREG_XYZ2(((s32)(s16)xy2 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy2 >> 16) * syFix + biasY) >> 14, 0);

	const u64 c3 = GS_SETREG_RGBAQ(poly->r3, poly->g3, poly->b3, 0x80, 0x00);
	const u64 u3 = GS_SETREG_UV((int)poly->u3 << 4, (int)poly->v3 << 4);
	const u64 p3 = GS_SETREG_XYZ2(((s32)(s16)xy3 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy3 >> 16) * syFix + biasY) >> 14, 0);

	u64 *dst = s_gifPtr;
	dst[0] = c0; dst[1] = u0; dst[2] = p0;
	dst[3] = c1; dst[4] = u1; dst[5] = p1;
	dst[6] = c2; dst[7] = u2; dst[8] = p2;
	dst[9] = c1; dst[10] = u1; dst[11] = p1;
	dst[12] = c2; dst[13] = u2; dst[14] = p2;
	dst[15] = c3; dst[16] = u3; dst[17] = p3;
	s_gifPtr = dst + 18;
	s_gifOpenVerts += 6;
}

internal inline void PS2Renderer_WriteGT3Verts(const POLY_GT3 *poly, u32 xy0, u32 xy1, u32 xy2)
{
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;
	const s32 biasX = s_directBiasX;
	const s32 biasY = s_directBiasY;

	u64 *dst = s_gifPtr;
	dst[0] = GS_SETREG_RGBAQ(poly->r0, poly->g0, poly->b0, 0x80, 0x00);
	dst[1] = GS_SETREG_UV((int)poly->u0 << 4, (int)poly->v0 << 4);
	dst[2] = GS_SETREG_XYZ2(((s32)(s16)xy0 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy0 >> 16) * syFix + biasY) >> 14, 0);
	dst[3] = GS_SETREG_RGBAQ(poly->r1, poly->g1, poly->b1, 0x80, 0x00);
	dst[4] = GS_SETREG_UV((int)poly->u1 << 4, (int)poly->v1 << 4);
	dst[5] = GS_SETREG_XYZ2(((s32)(s16)xy1 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy1 >> 16) * syFix + biasY) >> 14, 0);
	dst[6] = GS_SETREG_RGBAQ(poly->r2, poly->g2, poly->b2, 0x80, 0x00);
	dst[7] = GS_SETREG_UV((int)poly->u2 << 4, (int)poly->v2 << 4);
	dst[8] = GS_SETREG_XYZ2(((s32)(s16)xy2 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy2 >> 16) * syFix + biasY) >> 14, 0);
	s_gifPtr = dst + 9;
	s_gifOpenVerts += 3;
}

void PS2Renderer_DirectEmitGT4(const POLY_GT4 *poly, u32 xy0, u32 xy1, u32 xy2, u32 xy3)
{
	const u16 tpage = poly->tpage;
	const int mode = (tpage >> 7) & 3;
	const TexFormat texFmt = (mode == 3) ? TF_16_BIT : (TexFormat)mode;
	const s16 page = (s16)((tpage & 0xf) | ((tpage & 0x10) ? 0x10 : 0));
	const s16 clut = poly->clut;
	const int semiTrans = (poly->code & 2) != 0;

	if (__builtin_expect(!semiTrans, 1))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 0, 6))
		{
			PS2Renderer_WriteGT4Verts(poly, xy0, xy1, xy2, xy3);
		}
		return;
	}

	const BlendMode blendMode = (BlendMode)(((tpage >> 5) & 3) + 1);
	if ((blendMode == BM_AVERAGE) && (texFmt != TF_16_BIT))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_AVERAGE, texFmt, page, clut, 3, 6))
		{
			PS2Renderer_WriteGT4Verts(poly, xy0, xy1, xy2, xy3);
		}
		return;
	}

	const u8 stp = (texFmt != TF_16_BIT) ? PS2Renderer_GetClutStpFlagsFast(clut, texFmt) : 3u;
	if (stp & 1u)
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 1, 6))
		{
			PS2Renderer_WriteGT4Verts(poly, xy0, xy1, xy2, xy3);
		}
	}
	if (stp & 2u)
	{
		if (PS2Renderer_DirectPrepareTextured(blendMode, texFmt, page, clut, 2, 6))
		{
			PS2Renderer_WriteGT4Verts(poly, xy0, xy1, xy2, xy3);
		}
	}
}

void PS2Renderer_DirectEmitGT3(const POLY_GT3 *poly, u32 xy0, u32 xy1, u32 xy2)
{
	const u16 tpage = poly->tpage;
	const int mode = (tpage >> 7) & 3;
	const TexFormat texFmt = (mode == 3) ? TF_16_BIT : (TexFormat)mode;
	const s16 page = (s16)((tpage & 0xf) | ((tpage & 0x10) ? 0x10 : 0));
	const s16 clut = poly->clut;
	const int semiTrans = (poly->code & 2) != 0;

	if (__builtin_expect(!semiTrans, 1))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 0, 3))
		{
			PS2Renderer_WriteGT3Verts(poly, xy0, xy1, xy2);
		}
		return;
	}

	const BlendMode blendMode = (BlendMode)(((tpage >> 5) & 3) + 1);
	if ((blendMode == BM_AVERAGE) && (texFmt != TF_16_BIT))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_AVERAGE, texFmt, page, clut, 3, 3))
		{
			PS2Renderer_WriteGT3Verts(poly, xy0, xy1, xy2);
		}
		return;
	}

	const u8 stp = (texFmt != TF_16_BIT) ? PS2Renderer_GetClutStpFlagsFast(clut, texFmt) : 3u;
	if (stp & 1u)
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 1, 3))
		{
			PS2Renderer_WriteGT3Verts(poly, xy0, xy1, xy2);
		}
	}
	if (stp & 2u)
	{
		if (PS2Renderer_DirectPrepareTextured(blendMode, texFmt, page, clut, 2, 3))
		{
			PS2Renderer_WriteGT3Verts(poly, xy0, xy1, xy2);
		}
	}
}

internal inline void PS2Renderer_WriteFT4Verts(const POLY_FT4 *poly, u64 col, u32 xy0, u32 xy1, u32 xy2, u32 xy3)
{
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;
	const s32 biasX = s_directBiasX;
	const s32 biasY = s_directBiasY;

	const u64 u0 = GS_SETREG_UV((int)poly->u0 << 4, (int)poly->v0 << 4);
	const u64 p0 = GS_SETREG_XYZ2(((s32)(s16)xy0 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy0 >> 16) * syFix + biasY) >> 14, 0);
	const u64 u1 = GS_SETREG_UV((int)poly->u1 << 4, (int)poly->v1 << 4);
	const u64 p1 = GS_SETREG_XYZ2(((s32)(s16)xy1 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy1 >> 16) * syFix + biasY) >> 14, 0);
	const u64 u2 = GS_SETREG_UV((int)poly->u2 << 4, (int)poly->v2 << 4);
	const u64 p2 = GS_SETREG_XYZ2(((s32)(s16)xy2 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy2 >> 16) * syFix + biasY) >> 14, 0);
	const u64 u3 = GS_SETREG_UV((int)poly->u3 << 4, (int)poly->v3 << 4);
	const u64 p3 = GS_SETREG_XYZ2(((s32)(s16)xy3 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy3 >> 16) * syFix + biasY) >> 14, 0);

	u64 *dst = s_gifPtr;
	dst[0] = col; dst[1] = u0; dst[2] = p0;
	dst[3] = col; dst[4] = u1; dst[5] = p1;
	dst[6] = col; dst[7] = u2; dst[8] = p2;
	dst[9] = col; dst[10] = u1; dst[11] = p1;
	dst[12] = col; dst[13] = u2; dst[14] = p2;
	dst[15] = col; dst[16] = u3; dst[17] = p3;
	s_gifPtr = dst + 18;
	s_gifOpenVerts += 6;
}

void PS2Renderer_DirectEmitFT4(const POLY_FT4 *poly, u32 xy0, u32 xy1, u32 xy2, u32 xy3)
{
	const u16 tpage = poly->tpage;
	const int mode = (tpage >> 7) & 3;
	const TexFormat texFmt = (mode == 3) ? TF_16_BIT : (TexFormat)mode;
	const s16 page = (s16)((tpage & 0xf) | ((tpage & 0x10) ? 0x10 : 0));
	const s16 clut = poly->clut;
	const int semiTrans = (poly->code & 2) != 0;
	const int shadeOn = (poly->code & 1) == 0;
	const u64 col = shadeOn ? GS_SETREG_RGBAQ(poly->r0, poly->g0, poly->b0, 0x80, 0x00)
	                        : GS_SETREG_RGBAQ(128, 128, 128, 0x80, 0x00);

	if (__builtin_expect(!semiTrans, 1))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 0, 6))
		{
			PS2Renderer_WriteFT4Verts(poly, col, xy0, xy1, xy2, xy3);
		}
		return;
	}

	const BlendMode blendMode = (BlendMode)(((tpage >> 5) & 3) + 1);
	if ((blendMode == BM_AVERAGE) && (texFmt != TF_16_BIT))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_AVERAGE, texFmt, page, clut, 3, 6))
		{
			PS2Renderer_WriteFT4Verts(poly, col, xy0, xy1, xy2, xy3);
		}
		return;
	}

	const u8 stp = (texFmt != TF_16_BIT) ? PS2Renderer_GetClutStpFlagsFast(clut, texFmt) : 3u;
	if (stp & 1u)
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 1, 6))
		{
			PS2Renderer_WriteFT4Verts(poly, col, xy0, xy1, xy2, xy3);
		}
	}
	if (stp & 2u)
	{
		if (PS2Renderer_DirectPrepareTextured(blendMode, texFmt, page, clut, 2, 6))
		{
			PS2Renderer_WriteFT4Verts(poly, col, xy0, xy1, xy2, xy3);
		}
	}
}

internal inline void PS2Renderer_WriteFT3Verts(const POLY_FT3 *poly, u64 col, u32 xy0, u32 xy1, u32 xy2)
{
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;
	const s32 biasX = s_directBiasX;
	const s32 biasY = s_directBiasY;

	u64 *dst = s_gifPtr;
	dst[0] = col;
	dst[1] = GS_SETREG_UV((int)poly->u0 << 4, (int)poly->v0 << 4);
	dst[2] = GS_SETREG_XYZ2(((s32)(s16)xy0 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy0 >> 16) * syFix + biasY) >> 14, 0);
	dst[3] = col;
	dst[4] = GS_SETREG_UV((int)poly->u1 << 4, (int)poly->v1 << 4);
	dst[5] = GS_SETREG_XYZ2(((s32)(s16)xy1 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy1 >> 16) * syFix + biasY) >> 14, 0);
	dst[6] = col;
	dst[7] = GS_SETREG_UV((int)poly->u2 << 4, (int)poly->v2 << 4);
	dst[8] = GS_SETREG_XYZ2(((s32)(s16)xy2 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy2 >> 16) * syFix + biasY) >> 14, 0);
	s_gifPtr = dst + 9;
	s_gifOpenVerts += 3;
}

void PS2Renderer_DirectEmitFT3(const POLY_FT3 *poly, u32 xy0, u32 xy1, u32 xy2)
{
	const u16 tpage = poly->tpage;
	const int mode = (tpage >> 7) & 3;
	const TexFormat texFmt = (mode == 3) ? TF_16_BIT : (TexFormat)mode;
	const s16 page = (s16)((tpage & 0xf) | ((tpage & 0x10) ? 0x10 : 0));
	const s16 clut = poly->clut;
	const int semiTrans = (poly->code & 2) != 0;
	const int shadeOn = (poly->code & 1) == 0;
	const u64 col = shadeOn ? GS_SETREG_RGBAQ(poly->r0, poly->g0, poly->b0, 0x80, 0x00)
	                        : GS_SETREG_RGBAQ(128, 128, 128, 0x80, 0x00);

	if (__builtin_expect(!semiTrans, 1))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 0, 3))
		{
			PS2Renderer_WriteFT3Verts(poly, col, xy0, xy1, xy2);
		}
		return;
	}

	const BlendMode blendMode = (BlendMode)(((tpage >> 5) & 3) + 1);
	if ((blendMode == BM_AVERAGE) && (texFmt != TF_16_BIT))
	{
		if (PS2Renderer_DirectPrepareTextured(BM_AVERAGE, texFmt, page, clut, 3, 3))
		{
			PS2Renderer_WriteFT3Verts(poly, col, xy0, xy1, xy2);
		}
		return;
	}

	const u8 stp = (texFmt != TF_16_BIT) ? PS2Renderer_GetClutStpFlagsFast(clut, texFmt) : 3u;
	if (stp & 1u)
	{
		if (PS2Renderer_DirectPrepareTextured(BM_NONE, texFmt, page, clut, 1, 3))
		{
			PS2Renderer_WriteFT3Verts(poly, col, xy0, xy1, xy2);
		}
	}
	if (stp & 2u)
	{
		if (PS2Renderer_DirectPrepareTextured(blendMode, texFmt, page, clut, 2, 3))
		{
			PS2Renderer_WriteFT3Verts(poly, col, xy0, xy1, xy2);
		}
	}
}

void PS2Renderer_DirectEmitG3(const POLY_G3 *poly, u32 xy0, u32 xy1, u32 xy2)
{
	const BlendMode blendMode = (poly->code & 2) ? (BlendMode)(((activeDrawEnv.tpage >> 5) & 3) + 1) : BM_NONE;
	if (!PS2Renderer_DirectPrepareUntextured(blendMode, 3))
	{
		return;
	}
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;
	const s32 biasX = s_directBiasX;
	const s32 biasY = s_directBiasY;

	u64 *dst = s_gifPtr;
	dst[0] = GS_SETREG_RGBAQ(poly->r0, poly->g0, poly->b0, 0x80, 0x00);
	dst[1] = GS_SETREG_XYZ2(((s32)(s16)xy0 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy0 >> 16) * syFix + biasY) >> 14, 0);
	dst[2] = GS_SETREG_RGBAQ(poly->r1, poly->g1, poly->b1, 0x80, 0x00);
	dst[3] = GS_SETREG_XYZ2(((s32)(s16)xy1 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy1 >> 16) * syFix + biasY) >> 14, 0);
	dst[4] = GS_SETREG_RGBAQ(poly->r2, poly->g2, poly->b2, 0x80, 0x00);
	dst[5] = GS_SETREG_XYZ2(((s32)(s16)xy2 * sxFix + biasX) >> 14,
	                        ((s32)(s16)(xy2 >> 16) * syFix + biasY) >> 14, 0);
	s_gifPtr = dst + 6;
	s_gifOpenVerts += 3;
}

void PS2Renderer_DirectEmitG4(const POLY_G4 *poly, u32 xy0, u32 xy1, u32 xy2, u32 xy3)
{
	const BlendMode blendMode = (poly->code & 2) ? (BlendMode)(((activeDrawEnv.tpage >> 5) & 3) + 1) : BM_NONE;
	if (!PS2Renderer_DirectPrepareUntextured(blendMode, 6))
	{
		return;
	}
	const s32 sxFix = s_scaleXFix;
	const s32 syFix = s_scaleYFix;
	const s32 biasX = s_directBiasX;
	const s32 biasY = s_directBiasY;

	const u64 c0 = GS_SETREG_RGBAQ(poly->r0, poly->g0, poly->b0, 0x80, 0x00);
	const u64 p0 = GS_SETREG_XYZ2(((s32)(s16)xy0 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy0 >> 16) * syFix + biasY) >> 14, 0);
	const u64 c1 = GS_SETREG_RGBAQ(poly->r1, poly->g1, poly->b1, 0x80, 0x00);
	const u64 p1 = GS_SETREG_XYZ2(((s32)(s16)xy1 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy1 >> 16) * syFix + biasY) >> 14, 0);
	const u64 c2 = GS_SETREG_RGBAQ(poly->r2, poly->g2, poly->b2, 0x80, 0x00);
	const u64 p2 = GS_SETREG_XYZ2(((s32)(s16)xy2 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy2 >> 16) * syFix + biasY) >> 14, 0);
	const u64 c3 = GS_SETREG_RGBAQ(poly->r3, poly->g3, poly->b3, 0x80, 0x00);
	const u64 p3 = GS_SETREG_XYZ2(((s32)(s16)xy3 * sxFix + biasX) >> 14,
	                              ((s32)(s16)(xy3 >> 16) * syFix + biasY) >> 14, 0);

	u64 *dst = s_gifPtr;
	dst[0] = c0; dst[1] = p0;
	dst[2] = c1; dst[3] = p1;
	dst[4] = c2; dst[5] = p2;
	dst[6] = c1; dst[7] = p1;
	dst[8] = c2; dst[9] = p2;
	dst[10] = c3; dst[11] = p3;
	s_gifPtr = dst + 12;
	s_gifOpenVerts += 6;
}

void NativeRenderer_PushDebugLabel(const char *label)
{
	(void)label;
}

void NativeRenderer_PopDebugLabel(void)
{
}
