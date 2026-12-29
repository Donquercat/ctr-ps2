/*
 * Derived from REDRIVER2/PsyCross MIT source:
 * externals/PsyCross/src/gte/PsyX_GTE.cpp
 * See THIRD_PARTY_NOTICES.md for copyright and license details.
 */

#include <macros.h>
#include <psx/gtereg.h>
#include <psx/libgte.h>

GTERegisters gteRegs;

#define GTE_SF(op)    ((op >> 19) & 1)
#define GTE_MX(op)    ((op >> 17) & 3)
#define GTE_V(op)     ((op >> 15) & 3)
#define GTE_CV(op)    ((op >> 13) & 3)
#define GTE_LM(op)    ((op >> 10) & 1)
#define GTE_FUNCT(op) (op & 63)

#define gteop(code)   (code & 0x1ffffff)

#define VX(n)         (n < 3 ? gteRegs.CP2D.p[n << 1].sw.l : C2_IR1)
#define VY(n)         (n < 3 ? gteRegs.CP2D.p[n << 1].sw.h : C2_IR2)
#define VZ(n)         (n < 3 ? gteRegs.CP2D.p[(n << 1) + 1].sw.l : C2_IR3)
#define MX11(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3)].sw.l : -C2_R << 4)
#define MX12(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3)].sw.h : C2_R << 4)
#define MX13(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 1].sw.l : C2_IR0)
#define MX21(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 1].sw.h : C2_R13)
#define MX22(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 2].sw.l : C2_R13)
#define MX23(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 2].sw.h : C2_R13)
#define MX31(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 3].sw.l : C2_R22)
#define MX32(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 3].sw.h : C2_R22)
#define MX33(n)       (n < 3 ? gteRegs.CP2C.p[(n << 3) + 4].sw.l : C2_R22)
#define CV1(n)        (n < 3 ? gteRegs.CP2C.p[(n << 3) + 5].sd : 0)
#define CV2(n)        (n < 3 ? gteRegs.CP2C.p[(n << 3) + 6].sd : 0)
#define CV3(n)        (n < 3 ? gteRegs.CP2C.p[(n << 3) + 7].sd : 0)

#if defined(CTR_PS2)
/* Native PS2 12.4 float sub-pixel precision (small fallback table for untextured polys; GT3/GT4 pack inline!) */
#define PS2_SUBPIX_TABLE_SIZE 16384u
u32 g_ps2GteSubpixXY[3] = {0, 0, 0};
u8 g_ps2GteSubpixValid[3] = {0, 0, 0};
u8 g_ps2GteMatDirty = 1;
u32 g_ps2SubpixXY[PS2_SUBPIX_TABLE_SIZE];
u32 g_ps2SubpixTag[PS2_SUBPIX_TABLE_SIZE];
u32 g_ps2SubpixFrameGen = 1;

static float s_fR11, s_fR12, s_fR13;
static float s_fR21, s_fR22, s_fR23;
static float s_fR31, s_fR32, s_fR33;
static float s_fTx, s_fTy, s_fTz;
static float s_fH16, s_fOfx16, s_fOfy16;
static u32 s_hVal;

internal void GTE_UpdateFloatCache_PS2(void)
{
	const float inv4096 = 1.0f / 4096.0f;
	s_fR11 = (float)C2_R11 * inv4096;
	s_fR12 = (float)C2_R12 * inv4096;
	s_fR13 = (float)C2_R13 * inv4096;
	s_fR21 = (float)C2_R21 * inv4096;
	s_fR22 = (float)C2_R22 * inv4096;
	s_fR23 = (float)C2_R23 * inv4096;
	s_fR31 = (float)C2_R31 * inv4096;
	s_fR32 = (float)C2_R32 * inv4096;
	s_fR33 = (float)C2_R33 * inv4096;
	s_fTx = (float)C2_TRX;
	s_fTy = (float)C2_TRY;
	s_fTz = (float)C2_TRZ;
	s_hVal = (u32)(u16)C2_H;
	s_fH16 = (float)(s32)s_hVal * 16.0f;
	s_fOfx16 = (float)C2_OFX * inv4096;
	s_fOfy16 = (float)C2_OFY * inv4096;
	g_ps2GteMatDirty = 0;
}
#endif

global_variable int m_sf;
global_variable s64 m_mac0;
global_variable s64 m_mac3;

u32 gte_leadingzerocount(u32 lzcs)
{
#if defined(CTR_PS2)
	if ((lzcs == 0u) || (lzcs == 0xffffffffu))
	{
		return 32;
	}
	u32 res;
	__asm__("plzcw %0, %1" : "=r"(res) : "r"(lzcs));
	return res + 1u;
#else
	u32 lzcr = ((s32)lzcs < 0) ? ~lzcs : lzcs;
	if (!lzcr)
	{
		return 32;
	}
#if defined(__GNUC__) || defined(__clang__)
	return (u32)__builtin_clz(lzcr);
#else
	local_persist const char debruijn32[32] = {0, 31, 9, 30, 3, 8,  13, 29, 2,  5,  7,  21, 12, 24, 28, 19,
	                                           1, 10, 4, 14, 6, 22, 25, 20, 11, 15, 23, 26, 16, 27, 17, 18};

	lzcr |= lzcr >> 1;
	lzcr |= lzcr >> 2;
	lzcr |= lzcr >> 4;
	lzcr |= lzcr >> 8;
	lzcr |= lzcr >> 16;
	lzcr++;

	return debruijn32[lzcr * 0x076be629 >> 27];
#endif
#endif
}

int LIM(int value, int max, int min, unsigned int flag)
{
	if (value > max)
	{
		C2_FLAG |= flag;
		return max;
	}
	else if (value < min)
	{
		C2_FLAG |= flag;
		return min;
	}

	return value;
}

internal inline s64 gte_shift(s64 a, int sf)
{
	if (sf > 0)
	{
		return a >> 12;
	}
	else if (sf < 0)
	{
		return a * 4096;
	}

	return a;
}

internal inline int BOUNDS(/*int44*/ s64 value, u32 max_flag, u32 min_flag)
{
	if (value /*.positive_overflow()*/ > (s64)0x7ffffffffff)
	{
		C2_FLAG |= max_flag;
	}

	if (value /*.negative_overflow()*/ < (s64)-0x8000000000)
	{
		C2_FLAG |= min_flag;
	}

	return (int)(gte_shift(value /*.value()*/, m_sf));
}

internal inline u32 gte_divide(u16 numerator, u16 denominator)
{
	if (numerator < (denominator * 2))
	{
		local_persist const u8 table[] = {
		    0xff, 0xfd, 0xfb, 0xf9, 0xf7, 0xf5, 0xf3, 0xf1, 0xef, 0xee, 0xec, 0xea, 0xe8, 0xe6, 0xe4, 0xe3, 0xe1, 0xdf, 0xdd, 0xdc, 0xda, 0xd8, 0xd6, 0xd5,
		    0xd3, 0xd1, 0xd0, 0xce, 0xcd, 0xcb, 0xc9, 0xc8, 0xc6, 0xc5, 0xc3, 0xc1, 0xc0, 0xbe, 0xbd, 0xbb, 0xba, 0xb8, 0xb7, 0xb5, 0xb4, 0xb2, 0xb1, 0xb0,
		    0xae, 0xad, 0xab, 0xaa, 0xa9, 0xa7, 0xa6, 0xa4, 0xa3, 0xa2, 0xa0, 0x9f, 0x9e, 0x9c, 0x9b, 0x9a, 0x99, 0x97, 0x96, 0x95, 0x94, 0x92, 0x91, 0x90,
		    0x8f, 0x8d, 0x8c, 0x8b, 0x8a, 0x89, 0x87, 0x86, 0x85, 0x84, 0x83, 0x82, 0x81, 0x7f, 0x7e, 0x7d, 0x7c, 0x7b, 0x7a, 0x79, 0x78, 0x77, 0x75, 0x74,
		    0x73, 0x72, 0x71, 0x70, 0x6f, 0x6e, 0x6d, 0x6c, 0x6b, 0x6a, 0x69, 0x68, 0x67, 0x66, 0x65, 0x64, 0x63, 0x62, 0x61, 0x60, 0x5f, 0x5e, 0x5d, 0x5d,
		    0x5c, 0x5b, 0x5a, 0x59, 0x58, 0x57, 0x56, 0x55, 0x54, 0x53, 0x53, 0x52, 0x51, 0x50, 0x4f, 0x4e, 0x4d, 0x4d, 0x4c, 0x4b, 0x4a, 0x49, 0x48, 0x48,
		    0x47, 0x46, 0x45, 0x44, 0x43, 0x43, 0x42, 0x41, 0x40, 0x3f, 0x3f, 0x3e, 0x3d, 0x3c, 0x3c, 0x3b, 0x3a, 0x39, 0x39, 0x38, 0x37, 0x36, 0x36, 0x35,
		    0x34, 0x33, 0x33, 0x32, 0x31, 0x31, 0x30, 0x2f, 0x2e, 0x2e, 0x2d, 0x2c, 0x2c, 0x2b, 0x2a, 0x2a, 0x29, 0x28, 0x28, 0x27, 0x26, 0x26, 0x25, 0x24,
		    0x24, 0x23, 0x22, 0x22, 0x21, 0x20, 0x20, 0x1f, 0x1e, 0x1e, 0x1d, 0x1d, 0x1c, 0x1b, 0x1b, 0x1a, 0x19, 0x19, 0x18, 0x18, 0x17, 0x16, 0x16, 0x15,
		    0x15, 0x14, 0x14, 0x13, 0x12, 0x12, 0x11, 0x11, 0x10, 0x0f, 0x0f, 0x0e, 0x0e, 0x0d, 0x0d, 0x0c, 0x0c, 0x0b, 0x0a, 0x0a, 0x09, 0x09, 0x08, 0x08,
		    0x07, 0x07, 0x06, 0x06, 0x05, 0x05, 0x04, 0x04, 0x03, 0x03, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00};

#if defined(CTR_PS2)
		u32 clzRes;
		__asm__("plzcw %0, %1" : "=r"(clzRes) : "r"((u32)denominator));
		int shift = (int)clzRes - 15;
#else
		int shift = gte_leadingzerocount(denominator) - 16;
#endif

		int r1 = (denominator << shift) & 0x7fff;
		int r2 = table[((r1 + 0x40) >> 7)] + 0x101;
		int r3 = ((0x80 - (r2 * (r1 + 0x8000))) >> 8) & 0x1ffff;
		u32 reciprocal = ((r2 * r3) + 0x80) >> 8;
		u32 numShifted = (u32)numerator << shift;

		return (u32)((((u64)reciprocal * numShifted) + 0x8000u) >> 16);
	}

	return 0xffffffff;
}

/* Setting bits 12 & 19-22 in FLAG does not set bit 31 */

internal inline int A1(/*int44*/ s64 a)
{
	return BOUNDS(a, (1u << 31) | (1 << 30), (1u << 31) | (1 << 27));
}
internal inline int A2(/*int44*/ s64 a)
{
	return BOUNDS(a, (1u << 31) | (1 << 29), (1u << 31) | (1 << 26));
}
internal inline int A3(/*int44*/ s64 a)
{
	m_mac3 = a;
	return BOUNDS(a, (1u << 31) | (1 << 28), (1u << 31) | (1 << 25));
}
internal inline int Lm_B1(int a, int lm)
{
	return LIM(a, 0x7fff, -0x8000 * !lm, (1u << 31) | (1 << 24));
}
internal inline int Lm_B2(int a, int lm)
{
	return LIM(a, 0x7fff, -0x8000 * !lm, (1u << 31) | (1 << 23));
}
internal inline int Lm_B3(int a, int lm)
{
	return LIM(a, 0x7fff, -0x8000 * !lm, (1 << 22));
}

internal inline int Lm_B3_sf(s64 value, int sf, int lm)
{
	int value_sf = (int)(gte_shift(value, sf));
	int value_12 = (int)(gte_shift(value, 1));
	int max = 0x7fff;
	int min = 0;
	if (lm == 0)
	{
		min = -0x8000;
	}

	if (value_12 < -0x8000 || value_12 > 0x7fff)
	{
		C2_FLAG |= (1 << 22);
	}

	if (value_sf > max)
	{
		return max;
	}
	else if (value_sf < min)
	{
		return min;
	}

	return value_sf;
}

internal inline int Lm_C1(int a)
{
	return LIM(a, 0x00ff, 0x0000, (1 << 21));
}
internal inline int Lm_C2(int a)
{
	return LIM(a, 0x00ff, 0x0000, (1 << 20));
}
internal inline int Lm_C3(int a)
{
	return LIM(a, 0x00ff, 0x0000, (1 << 19));
}
internal inline int Lm_D(s64 a, int sf)
{
	return LIM((int)(gte_shift(a, sf)), 0xffff, 0x0000, (1u << 31) | (1 << 18));
}

internal inline u32 Lm_E(u32 result)
{
	if (result == 0xffffffff)
	{
		C2_FLAG |= (1u << 31) | (1 << 17);
		return 0x1ffff;
	}

	if (result > 0x1ffff)
	{
		return 0x1ffff;
	}

	return result;
}

internal inline s64 F(s64 a)
{
	m_mac0 = a;

	if (a > 0x7fffffffLL)
	{
		C2_FLAG |= (1u << 31) | (1 << 16);
	}

	if (a < -0x80000000LL)
	{
		C2_FLAG |= (1u << 31) | (1 << 15);
	}

	return a;
}

internal inline int Lm_G1(s64 a)
{
	if (a > 0x3ff)
	{
		C2_FLAG |= (1u << 31) | (1 << 14);
		return 0x3ff;
	}
	if (a < -0x400)
	{
		C2_FLAG |= (1u << 31) | (1 << 14);
		return -0x400;
	}

	return (int)(a);
}

internal inline int Lm_G2(s64 a)
{
	if (a > 0x3ff)
	{
		C2_FLAG |= (1u << 31) | (1 << 13);
		return 0x3ff;
	}

	if (a < -0x400)
	{
		C2_FLAG |= (1u << 31) | (1 << 13);
		return -0x400;
	}

	return (int)(a);
}

internal inline int Lm_H(s64 value, int sf)
{
	s64 value_sf = gte_shift(value, sf);
	int value_12 = (int)(gte_shift(value, 1));
	int max = 0x1000;
	int min = 0x0000;

	if (value_sf < min || value_sf > max)
	{
		C2_FLAG |= (1 << 12);
	}

	if (value_12 > max)
	{
		return max;
	}

	if (value_12 < min)
	{
		return min;
	}

	return value_12;
}

internal int GTE_RotTransPers(int idx, int lm)
{
	// NOTE(aalhendi): Signed translation lanes may be negative. Multiplication
	// preserves the exact 44-bit scale without undefined signed left shifts.
	C2_MAC1 = A1(/*int44*/ (s64)C2_TRX * 4096 + (C2_R11 * VX(idx)) + (C2_R12 * VY(idx)) + (C2_R13 * VZ(idx)));
	C2_MAC2 = A2(/*int44*/ (s64)C2_TRY * 4096 + (C2_R21 * VX(idx)) + (C2_R22 * VY(idx)) + (C2_R23 * VZ(idx)));
	C2_MAC3 = A3(/*int44*/ (s64)C2_TRZ * 4096 + (C2_R31 * VX(idx)) + (C2_R32 * VY(idx)) + (C2_R33 * VZ(idx)));
	C2_IR1 = Lm_B1(C2_MAC1, lm);
	C2_IR2 = Lm_B2(C2_MAC2, lm);
	C2_IR3 = Lm_B3_sf(m_mac3, m_sf, lm);
	C2_SZ0 = C2_SZ1;
	C2_SZ1 = C2_SZ2;
	C2_SZ2 = C2_SZ3;
	C2_SZ3 = Lm_D(m_mac3, 1);
	int h_over_sz3 = Lm_E(gte_divide(C2_H, C2_SZ3));
	C2_SXY0 = C2_SXY1;
	C2_SXY1 = C2_SXY2;
	s64 fx = F((s64)C2_OFX + ((s64)C2_IR1 * h_over_sz3));
	s64 fy = F((s64)C2_OFY + ((s64)C2_IR2 * h_over_sz3));
	C2_SX2 = Lm_G1(fx >> 16);
	C2_SY2 = Lm_G2(fy >> 16);
#if defined(CTR_PS2)
	{
		s32 sx16 = (s32)(fx >> 12);
		s32 sy16 = (s32)(fy >> 12);
		if (sx16 > 16368) sx16 = 16368;
		else if (sx16 < -16384) sx16 = -16384;
		if (sy16 > 16368) sy16 = 16368;
		else if (sy16 < -16384) sy16 = -16384;
		g_ps2GteSubpixXY[0] = g_ps2GteSubpixXY[1];
		g_ps2GteSubpixXY[1] = g_ps2GteSubpixXY[2];
		g_ps2GteSubpixValid[0] = g_ps2GteSubpixValid[1];
		g_ps2GteSubpixValid[1] = g_ps2GteSubpixValid[2];
		g_ps2GteSubpixXY[2] = ((u32)(u16)(s16)sx16) | (((u32)(u16)(s16)sy16) << 16);
		g_ps2GteSubpixValid[2] = 1;
	}
#endif

	return h_over_sz3;
}

/* Dedicated hardware-FPU fast paths for the hottest GTE ops on PS2 (sf=1, lm=0).
 * Keeps full floating-point view coordinates and hardware div.s for 12.4 sub-pixel
 * screen coordinates (zero vertex wobble, zero T-junction rounding error) while
 * maintaining exact PS1 integer registers and overflow flags for game logic/culling.
 * All float->int conversions use signed s32 (single-cycle cvt.w.s, zero libgcc calls). */
void GTE_FastRTPT_SF1_LM0(void)
{
#if defined(CTR_PS2)
	if (g_ps2GteMatDirty)
	{
		GTE_UpdateFloatCache_PS2();
	}
	const float fR11 = s_fR11, fR12 = s_fR12, fR13 = s_fR13;
	const float fR21 = s_fR21, fR22 = s_fR22, fR23 = s_fR23;
	const float fR31 = s_fR31, fR32 = s_fR32, fR33 = s_fR33;
	const float fTx = s_fTx, fTy = s_fTy, fTz = s_fTz;
	const u32 hVal = s_hVal;
	const float fH16 = s_fH16;
	const float fOfx16 = s_fOfx16;
	const float fOfy16 = s_fOfy16;
	u32 flag = 0;

	const u16 sz0 = C2_SZ3;
	u16 szArr[3];
	s32 mac1 = 0, mac2 = 0, mac3 = 0;
	s32 ir1 = 0, ir2 = 0, ir3 = 0;
	u32 sxyOut[3];
	float lastInvZ16 = 0.0f;
	int lastDivOverflow = 0;

	for (int v = 0; v < 3; v++)
	{
		const float fvx = (float)gteRegs.CP2D.p[v << 1].sw.l;
		const float fvy = (float)gteRegs.CP2D.p[v << 1].sw.h;
		const float fvz = (float)gteRegs.CP2D.p[(v << 1) + 1].sw.l;

		const float cx = fTx + fR11 * fvx + fR12 * fvy + fR13 * fvz;
		const float cy = fTy + fR21 * fvx + fR22 * fvy + fR23 * fvz;
		const float cz = fTz + fR31 * fvx + fR32 * fvy + fR33 * fvz;

		mac1 = (s32)cx;
		mac2 = (s32)cy;
		mac3 = (s32)cz;

		ir1 = mac1;
		if (ir1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); ir1 = 0x7fff; }
		else if (ir1 < -0x8000) { flag |= (1u << 31) | (1u << 24); ir1 = -0x8000; }

		ir2 = mac2;
		if (ir2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); ir2 = 0x7fff; }
		else if (ir2 < -0x8000) { flag |= (1u << 31) | (1u << 23); ir2 = -0x8000; }

		ir3 = mac3;
		if (ir3 > 0x7fff) { flag |= (1u << 22); ir3 = 0x7fff; }
		else if (ir3 < -0x8000) { flag |= (1u << 22); ir3 = -0x8000; }

		s32 szTmp = mac3;
		if (szTmp > 0xffff) { flag |= (1u << 31) | (1u << 18); szTmp = 0xffff; }
		else if (szTmp < 0) { flag |= (1u << 31) | (1u << 18); szTmp = 0; }
		const u16 szCur = (u16)szTmp;
		szArr[v] = szCur;

		float invZ16;
		int divOv = 0;
		if ((hVal < ((u32)szCur << 1)) && (cz > 0.5f))
		{
			invZ16 = fH16 / cz;
		}
		else
		{
			flag |= (1u << 31) | (1u << 17);
			invZ16 = 31.999755859375f; /* 0x1ffff / 4096.0f */
			divOv = 1;
		}
		lastInvZ16 = invZ16;
		lastDivOverflow = divOv;

		float fsx16 = fOfx16 + cx * invZ16;
		float fsy16 = fOfy16 + cy * invZ16;

		s32 sx16, sy16;
		if (fsx16 > 16368.0f) { flag |= (1u << 31) | (1u << 14); sx16 = 16368; }
		else if (fsx16 < -16384.0f) { flag |= (1u << 31) | (1u << 14); sx16 = -16384; }
		else { sx16 = (s32)(fsx16 + 16384.5f) - 16384; }

		if (fsy16 > 16368.0f) { flag |= (1u << 31) | (1u << 13); sy16 = 16368; }
		else if (fsy16 < -16384.0f) { flag |= (1u << 31) | (1u << 13); sy16 = -16384; }
		else { sy16 = (s32)(fsy16 + 16384.5f) - 16384; }

		const s32 sx = sx16 >> 4;
		const s32 sy = sy16 >> 4;
		sxyOut[v] = ((u32)(u16)(s16)sx) | (((u32)(u16)(s16)sy) << 16);
		g_ps2GteSubpixXY[v] = ((u32)(u16)(s16)sx16) | (((u32)(u16)(s16)sy16) << 16);
		g_ps2GteSubpixValid[v] = 1;
	}

	C2_MAC1 = mac1;
	C2_MAC2 = mac2;
	C2_MAC3 = mac3;
	C2_IR1 = (s16)ir1;
	C2_IR2 = (s16)ir2;
	C2_IR3 = (s16)ir3;
	C2_SZ0 = sz0;
	C2_SZ1 = szArr[0];
	C2_SZ2 = szArr[1];
	C2_SZ3 = szArr[2];
	C2_SXY0 = sxyOut[0];
	C2_SXY1 = sxyOut[1];
	C2_SXY2 = sxyOut[2];

	s32 h_over_sz3 = lastDivOverflow ? 0x1ffff : (s32)(lastInvZ16 * 4096.0f);
	if (h_over_sz3 > 0x1ffff) h_over_sz3 = 0x1ffff;
	const s64 fdp = (s64)C2_DQB + ((s64)C2_DQA * h_over_sz3);
	C2_MAC0 = (s32)fdp;
	s32 ir0 = (s32)(fdp >> 12);
	if (ir0 > 0x1000) { flag |= (1u << 12); ir0 = 0x1000; }
	else if (ir0 < 0) { flag |= (1u << 12); ir0 = 0; }
	C2_IR0 = (s16)ir0;
	C2_FLAG = flag;
#else
	const s32 r11 = C2_R11, r12 = C2_R12, r13 = C2_R13;
	const s32 r21 = C2_R21, r22 = C2_R22, r23 = C2_R23;
	const s32 r31 = C2_R31, r32 = C2_R32, r33 = C2_R33;
	const s64 tx = (s64)C2_TRX << 12;
	const s64 ty = (s64)C2_TRY << 12;
	const s64 tz = (s64)C2_TRZ << 12;
	const u16 hVal = C2_H;
	const s64 ofx = (s64)C2_OFX;
	const s64 ofy = (s64)C2_OFY;
	u32 flag = 0;

	const u16 sz0 = C2_SZ3;
	u16 szArr[3];
	s32 mac1 = 0, mac2 = 0, mac3 = 0;
	s32 ir1 = 0, ir2 = 0, ir3 = 0;
	u32 sxyOut[3];
	int h_over_sz3 = 0;

	for (int v = 0; v < 3; v++)
	{
		const s32 vx = gteRegs.CP2D.p[v << 1].sw.l;
		const s32 vy = gteRegs.CP2D.p[v << 1].sw.h;
		const s32 vz = gteRegs.CP2D.p[(v << 1) + 1].sw.l;

		const s64 a1 = tx + (s64)(r11 * vx) + (s64)(r12 * vy) + (s64)(r13 * vz);
		const s64 a2 = ty + (s64)(r21 * vx) + (s64)(r22 * vy) + (s64)(r23 * vz);
		const s64 a3 = tz + (s64)(r31 * vx) + (s64)(r32 * vy) + (s64)(r33 * vz);

		mac1 = (s32)(a1 >> 12);
		mac2 = (s32)(a2 >> 12);
		mac3 = (s32)(a3 >> 12);

		ir1 = mac1;
		if (ir1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); ir1 = 0x7fff; }
		else if (ir1 < -0x8000) { flag |= (1u << 31) | (1u << 24); ir1 = -0x8000; }

		ir2 = mac2;
		if (ir2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); ir2 = 0x7fff; }
		else if (ir2 < -0x8000) { flag |= (1u << 31) | (1u << 23); ir2 = -0x8000; }

		ir3 = mac3;
		if (ir3 > 0x7fff) { flag |= (1u << 22); ir3 = 0x7fff; }
		else if (ir3 < -0x8000) { flag |= (1u << 22); ir3 = -0x8000; }

		s32 szTmp = mac3;
		if (szTmp > 0xffff) { flag |= (1u << 31) | (1u << 18); szTmp = 0xffff; }
		else if (szTmp < 0) { flag |= (1u << 31) | (1u << 18); szTmp = 0; }
		const u16 szCur = (u16)szTmp;
		szArr[v] = szCur;

		u32 divRes = gte_divide(hVal, szCur);
		if (divRes == 0xffffffffu) { flag |= (1u << 31) | (1u << 17); divRes = 0x1ffffu; }
		else if (divRes > 0x1ffffu) { divRes = 0x1ffffu; }
		h_over_sz3 = (int)divRes;

		const s64 fx = ofx + (s64)ir1 * h_over_sz3;
		s32 sx = (s32)(fx >> 16);
		if (sx > 0x3ff) { flag |= (1u << 31) | (1u << 14); sx = 0x3ff; }
		else if (sx < -0x400) { flag |= (1u << 31) | (1u << 14); sx = -0x400; }

		const s64 fy = ofy + (s64)ir2 * h_over_sz3;
		s32 sy = (s32)(fy >> 16);
		if (sy > 0x3ff) { flag |= (1u << 31) | (1u << 13); sy = 0x3ff; }
		else if (sy < -0x400) { flag |= (1u << 31) | (1u << 13); sy = -0x400; }

		sxyOut[v] = ((u32)(u16)(s16)sx) | (((u32)(u16)(s16)sy) << 16);
	}

	C2_MAC1 = mac1;
	C2_MAC2 = mac2;
	C2_MAC3 = mac3;
	C2_IR1 = (s16)ir1;
	C2_IR2 = (s16)ir2;
	C2_IR3 = (s16)ir3;
	C2_SZ0 = sz0;
	C2_SZ1 = szArr[0];
	C2_SZ2 = szArr[1];
	C2_SZ3 = szArr[2];
	C2_SXY0 = sxyOut[0];
	C2_SXY1 = sxyOut[1];
	C2_SXY2 = sxyOut[2];

	const s64 fdp = (s64)C2_DQB + ((s64)C2_DQA * h_over_sz3);
	C2_MAC0 = (s32)fdp;
	s32 ir0 = (s32)(fdp >> 12);
	if (ir0 > 0x1000) { flag |= (1u << 12); ir0 = 0x1000; }
	else if (ir0 < 0) { flag |= (1u << 12); ir0 = 0; }
	C2_IR0 = (s16)ir0;
	C2_FLAG = flag;
#endif
}

#if defined(CTR_PS2)
internal inline void GTE_FastRTPS_FloatCommon_PS2(float fvx, float fvy, float fvz)
{
	if (g_ps2GteMatDirty)
	{
		GTE_UpdateFloatCache_PS2();
	}
	u32 flag = 0;

	const float cx = s_fTx + s_fR11 * fvx + s_fR12 * fvy + s_fR13 * fvz;
	const float cy = s_fTy + s_fR21 * fvx + s_fR22 * fvy + s_fR23 * fvz;
	const float cz = s_fTz + s_fR31 * fvx + s_fR32 * fvy + s_fR33 * fvz;

	const s32 mac1 = (s32)cx;
	const s32 mac2 = (s32)cy;
	const s32 mac3 = (s32)cz;
	C2_MAC1 = mac1;
	C2_MAC2 = mac2;
	C2_MAC3 = mac3;

	s32 ir1 = mac1;
	if (ir1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); ir1 = 0x7fff; }
	else if (ir1 < -0x8000) { flag |= (1u << 31) | (1u << 24); ir1 = -0x8000; }
	s32 ir2 = mac2;
	if (ir2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); ir2 = 0x7fff; }
	else if (ir2 < -0x8000) { flag |= (1u << 31) | (1u << 23); ir2 = -0x8000; }
	s32 ir3 = mac3;
	if (ir3 > 0x7fff) { flag |= (1u << 22); ir3 = 0x7fff; }
	else if (ir3 < -0x8000) { flag |= (1u << 22); ir3 = -0x8000; }
	C2_IR1 = (s16)ir1;
	C2_IR2 = (s16)ir2;
	C2_IR3 = (s16)ir3;

	s32 szTmp = mac3;
	if (szTmp > 0xffff) { flag |= (1u << 31) | (1u << 18); szTmp = 0xffff; }
	else if (szTmp < 0) { flag |= (1u << 31) | (1u << 18); szTmp = 0; }
	const u16 szCur = (u16)szTmp;
	C2_SZ0 = C2_SZ1;
	C2_SZ1 = C2_SZ2;
	C2_SZ2 = C2_SZ3;
	C2_SZ3 = szCur;

	float invZ16;
	int divOv = 0;
	if ((s_hVal < ((u32)szCur << 1)) && (cz > 0.5f))
	{
		invZ16 = s_fH16 / cz;
	}
	else
	{
		flag |= (1u << 31) | (1u << 17);
		invZ16 = 31.999755859375f;
		divOv = 1;
	}

	const float fsx16 = s_fOfx16 + cx * invZ16;
	const float fsy16 = s_fOfy16 + cy * invZ16;

	s32 sx16, sy16;
	if (fsx16 > 16368.0f) { flag |= (1u << 31) | (1u << 14); sx16 = 16368; }
	else if (fsx16 < -16384.0f) { flag |= (1u << 31) | (1u << 14); sx16 = -16384; }
	else { sx16 = (s32)(fsx16 + 16384.5f) - 16384; }

	if (fsy16 > 16368.0f) { flag |= (1u << 31) | (1u << 13); sy16 = 16368; }
	else if (fsy16 < -16384.0f) { flag |= (1u << 31) | (1u << 13); sy16 = -16384; }
	else { sy16 = (s32)(fsy16 + 16384.5f) - 16384; }

	g_ps2GteSubpixXY[0] = g_ps2GteSubpixXY[1];
	g_ps2GteSubpixXY[1] = g_ps2GteSubpixXY[2];
	g_ps2GteSubpixValid[0] = g_ps2GteSubpixValid[1];
	g_ps2GteSubpixValid[1] = g_ps2GteSubpixValid[2];
	g_ps2GteSubpixXY[2] = ((u32)(u16)(s16)sx16) | (((u32)(u16)(s16)sy16) << 16);
	g_ps2GteSubpixValid[2] = 1;

	const s32 sx = sx16 >> 4;
	const s32 sy = sy16 >> 4;
	C2_SXY0 = C2_SXY1;
	C2_SXY1 = C2_SXY2;
	C2_SXY2 = ((u32)(u16)(s16)sx) | (((u32)(u16)(s16)sy) << 16);

	s32 h_over_sz3 = divOv ? 0x1ffff : (s32)(invZ16 * 4096.0f);
	if (h_over_sz3 > 0x1ffff) h_over_sz3 = 0x1ffff;
	const s64 fdp = (s64)C2_DQB + ((s64)C2_DQA * h_over_sz3);
	C2_MAC0 = (s32)fdp;
	s32 ir0 = (s32)(fdp >> 12);
	if (ir0 > 0x1000) { flag |= (1u << 12); ir0 = 0x1000; }
	else if (ir0 < 0) { flag |= (1u << 12); ir0 = 0; }
	C2_IR0 = (s16)ir0;
	C2_FLAG = flag;
}

void GTE_FastRTPS_Midpoint_PS2(const s16 *posA, const s16 *posB, s16 *dstPosOut)
{
	const s32 mx2 = (s32)posA[0] + (s32)posB[0];
	const s32 my2 = (s32)posA[1] + (s32)posB[1];
	const s32 mz2 = (s32)posA[2] + (s32)posB[2];
	dstPosOut[0] = (s16)(mx2 >> 1);
	dstPosOut[1] = (s16)(my2 >> 1);
	dstPosOut[2] = (s16)(mz2 >> 1);
	C2_VX0 = dstPosOut[0];
	C2_VY0 = dstPosOut[1];
	C2_VZ0 = dstPosOut[2];
	/* Project exact 3D midpoint (preserving .5 world units!) so subdivided edges lie
	 * mathematically on the neighbor's un-subdivided edge with ZERO T-junction gaps! */
	GTE_FastRTPS_FloatCommon_PS2((float)mx2 * 0.5f, (float)my2 * 0.5f, (float)mz2 * 0.5f);
}

/* Ultra-fast direct level-vertex projection on PS2 EE: bypasses GTE register pack/unpack,
 * MAC/IR clamping, and unused 64-bit depth-cue (DPQ) math (~2x faster for DrawLevel!). */
u32 GTE_ProjectPointFast_PS2(float fvx, float fvy, float fvz, s16 *outSxy, u32 *outSubpix, u32 *outDepth)
{
	if (g_ps2GteMatDirty)
	{
		GTE_UpdateFloatCache_PS2();
	}
	const float cx = s_fTx + s_fR11 * fvx + s_fR12 * fvy + s_fR13 * fvz;
	const float cy = s_fTy + s_fR21 * fvx + s_fR22 * fvy + s_fR23 * fvz;
	const float cz = s_fTz + s_fR31 * fvx + s_fR32 * fvy + s_fR33 * fvz;

	s32 szTmp = (s32)cz;
	if (szTmp > 0xffff) szTmp = 0xffff;
	else if (szTmp < 0) szTmp = 0;
	const u32 szCur = (u32)szTmp;
	*outDepth = szCur;

	float invZ16;
	u32 overflow = 0;
	if ((s_hVal < (szCur << 1)) && (cz > 0.5f))
	{
		invZ16 = s_fH16 / cz;
	}
	else
	{
		overflow = 0x20000u;
		invZ16 = 31.999755859375f;
	}

	const float fsx16 = s_fOfx16 + cx * invZ16;
	const float fsy16 = s_fOfy16 + cy * invZ16;

	s32 sx16, sy16;
	if (fsx16 > 16368.0f) sx16 = 16368;
	else if (fsx16 < -16384.0f) sx16 = -16384;
	else sx16 = (s32)(fsx16 + 16384.5f) - 16384;

	if (fsy16 > 16368.0f) sy16 = 16368;
	else if (fsy16 < -16384.0f) sy16 = -16384;
	else sy16 = (s32)(fsy16 + 16384.5f) - 16384;

	outSxy[0] = (s16)(sx16 >> 4);
	outSxy[1] = (s16)(sy16 >> 4);
	*outSubpix = ((u32)(u16)(s16)sx16) | (((u32)(u16)(s16)sy16) << 16);
	return overflow;
}

u32 GTE_ProjectTripleFast_PS2(const s16 *p0, const s16 *p1, const s16 *p2, s16 *sxy0, s16 *sxy1, s16 *sxy2, u32 *sub0, u32 *sub1, u32 *sub2,
                              u32 *d0, u32 *d1, u32 *d2)
{
	if (g_ps2GteMatDirty)
	{
		GTE_UpdateFloatCache_PS2();
	}
	const float fR11 = s_fR11, fR12 = s_fR12, fR13 = s_fR13;
	const float fR21 = s_fR21, fR22 = s_fR22, fR23 = s_fR23;
	const float fR31 = s_fR31, fR32 = s_fR32, fR33 = s_fR33;
	const float fTx = s_fTx, fTy = s_fTy, fTz = s_fTz;
	const u32 hVal = s_hVal;
	const float fH16 = s_fH16;
	const float fOfx16 = s_fOfx16;
	const float fOfy16 = s_fOfy16;
	const s16 *const pts[3] = {p0, p1, p2};
	s16 *const sxys[3] = {sxy0, sxy1, sxy2};
	u32 *const subs[3] = {sub0, sub1, sub2};
	u32 *const ds[3] = {d0, d1, d2};
	u32 overflow = 0;

	for (int v = 0; v < 3; v++)
	{
		const s16 *p = pts[v];
		const float fvx = (float)p[0];
		const float fvy = (float)p[1];
		const float fvz = (float)p[2];

		const float cx = fTx + fR11 * fvx + fR12 * fvy + fR13 * fvz;
		const float cy = fTy + fR21 * fvx + fR22 * fvy + fR23 * fvz;
		const float cz = fTz + fR31 * fvx + fR32 * fvy + fR33 * fvz;

		s32 szTmp = (s32)cz;
		if (szTmp > 0xffff) szTmp = 0xffff;
		else if (szTmp < 0) szTmp = 0;
		const u32 szCur = (u32)szTmp;
		*ds[v] = szCur;

		float invZ16;
		if ((hVal < (szCur << 1)) && (cz > 0.5f))
		{
			invZ16 = fH16 / cz;
		}
		else
		{
			overflow = 0x20000u;
			invZ16 = 31.999755859375f;
		}

		const float fsx16 = fOfx16 + cx * invZ16;
		const float fsy16 = fOfy16 + cy * invZ16;

		s32 sx16, sy16;
		if (fsx16 > 16368.0f) sx16 = 16368;
		else if (fsx16 < -16384.0f) sx16 = -16384;
		else sx16 = (s32)(fsx16 + 16384.5f) - 16384;

		if (fsy16 > 16368.0f) sy16 = 16368;
		else if (fsy16 < -16384.0f) sy16 = -16384;
		else sy16 = (s32)(fsy16 + 16384.5f) - 16384;

		sxys[v][0] = (s16)(sx16 >> 4);
		sxys[v][1] = (s16)(sy16 >> 4);
		*subs[v] = ((u32)(u16)(s16)sx16) | (((u32)(u16)(s16)sy16) << 16);
	}
	return overflow;
}
#endif

void GTE_FastRTPS_SF1_LM0(void)
{
#if defined(CTR_PS2)
	GTE_FastRTPS_FloatCommon_PS2((float)C2_VX0, (float)C2_VY0, (float)C2_VZ0);
#else
	const s32 vx = C2_VX0;
	const s32 vy = C2_VY0;
	const s32 vz = C2_VZ0;
	u32 flag = 0;

	const s64 a1 = ((s64)C2_TRX << 12) + (s64)(C2_R11 * vx) + (s64)(C2_R12 * vy) + (s64)(C2_R13 * vz);
	const s64 a2 = ((s64)C2_TRY << 12) + (s64)(C2_R21 * vx) + (s64)(C2_R22 * vy) + (s64)(C2_R23 * vz);
	const s64 a3 = ((s64)C2_TRZ << 12) + (s64)(C2_R31 * vx) + (s64)(C2_R32 * vy) + (s64)(C2_R33 * vz);

	const s32 mac1 = (s32)(a1 >> 12);
	const s32 mac2 = (s32)(a2 >> 12);
	const s32 mac3 = (s32)(a3 >> 12);
	C2_MAC1 = mac1;
	C2_MAC2 = mac2;
	C2_MAC3 = mac3;

	s32 ir1 = mac1;
	if (ir1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); ir1 = 0x7fff; }
	else if (ir1 < -0x8000) { flag |= (1u << 31) | (1u << 24); ir1 = -0x8000; }
	s32 ir2 = mac2;
	if (ir2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); ir2 = 0x7fff; }
	else if (ir2 < -0x8000) { flag |= (1u << 31) | (1u << 23); ir2 = -0x8000; }
	s32 ir3 = mac3;
	if (ir3 > 0x7fff) { flag |= (1u << 22); ir3 = 0x7fff; }
	else if (ir3 < -0x8000) { flag |= (1u << 22); ir3 = -0x8000; }
	C2_IR1 = (s16)ir1;
	C2_IR2 = (s16)ir2;
	C2_IR3 = (s16)ir3;

	s32 szTmp = mac3;
	if (szTmp > 0xffff) { flag |= (1u << 31) | (1u << 18); szTmp = 0xffff; }
	else if (szTmp < 0) { flag |= (1u << 31) | (1u << 18); szTmp = 0; }
	const u16 szCur = (u16)szTmp;
	C2_SZ0 = C2_SZ1;
	C2_SZ1 = C2_SZ2;
	C2_SZ2 = C2_SZ3;
	C2_SZ3 = szCur;

	u32 divRes = gte_divide(C2_H, szCur);
	if (divRes == 0xffffffffu) { flag |= (1u << 31) | (1u << 17); divRes = 0x1ffffu; }
	else if (divRes > 0x1ffffu) { divRes = 0x1ffffu; }
	const int h_over_sz3 = (int)divRes;

	const s64 fx = (s64)C2_OFX + (s64)ir1 * h_over_sz3;
	s32 sx = (s32)(fx >> 16);
	if (sx > 0x3ff) { flag |= (1u << 31) | (1u << 14); sx = 0x3ff; }
	else if (sx < -0x400) { flag |= (1u << 31) | (1u << 14); sx = -0x400; }

	const s64 fy = (s64)C2_OFY + (s64)ir2 * h_over_sz3;
	s32 sy = (s32)(fy >> 16);
	if (sy > 0x3ff) { flag |= (1u << 31) | (1u << 13); sy = 0x3ff; }
	else if (sy < -0x400) { flag |= (1u << 31) | (1u << 13); sy = -0x400; }

	C2_SXY0 = C2_SXY1;
	C2_SXY1 = C2_SXY2;
	C2_SXY2 = ((u32)(u16)(s16)sx) | (((u32)(u16)(s16)sy) << 16);

	const s64 fdp = (s64)C2_DQB + ((s64)C2_DQA * h_over_sz3);
	C2_MAC0 = (s32)fdp;
	s32 ir0 = (s32)(fdp >> 12);
	if (ir0 > 0x1000) { flag |= (1u << 12); ir0 = 0x1000; }
	else if (ir0 < 0) { flag |= (1u << 12); ir0 = 0; }
	C2_IR0 = (s16)ir0;
	C2_FLAG = flag;
#endif
}

void GTE_FastRT_TR_V0(void)
{
	const s32 vx = C2_VX0, vy = C2_VY0, vz = C2_VZ0;
	u32 flag = 0;
	const s64 a1 = ((s64)C2_TRX << 12) + (s64)(C2_R11 * vx) + (s64)(C2_R12 * vy) + (s64)(C2_R13 * vz);
	const s64 a2 = ((s64)C2_TRY << 12) + (s64)(C2_R21 * vx) + (s64)(C2_R22 * vy) + (s64)(C2_R23 * vz);
	const s64 a3 = ((s64)C2_TRZ << 12) + (s64)(C2_R31 * vx) + (s64)(C2_R32 * vy) + (s64)(C2_R33 * vz);
	s32 m1 = (s32)(a1 >> 12), m2 = (s32)(a2 >> 12), m3 = (s32)(a3 >> 12);
	C2_MAC1 = m1; C2_MAC2 = m2; C2_MAC3 = m3;
	if (m1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); m1 = 0x7fff; }
	else if (m1 < -0x8000) { flag |= (1u << 31) | (1u << 24); m1 = -0x8000; }
	if (m2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); m2 = 0x7fff; }
	else if (m2 < -0x8000) { flag |= (1u << 31) | (1u << 23); m2 = -0x8000; }
	if (m3 > 0x7fff) { flag |= (1u << 22); m3 = 0x7fff; }
	else if (m3 < -0x8000) { flag |= (1u << 22); m3 = -0x8000; }
	C2_IR1 = (s16)m1; C2_IR2 = (s16)m2; C2_IR3 = (s16)m3;
	C2_FLAG = flag;
}

void GTE_FastRTV_NoTR(int v)
{
	const s32 vx = (v < 3) ? gteRegs.CP2D.p[v << 1].sw.l : C2_IR1;
	const s32 vy = (v < 3) ? gteRegs.CP2D.p[v << 1].sw.h : C2_IR2;
	const s32 vz = (v < 3) ? gteRegs.CP2D.p[(v << 1) + 1].sw.l : C2_IR3;
	u32 flag = 0;
	const s64 a1 = (s64)(C2_R11 * vx) + (s64)(C2_R12 * vy) + (s64)(C2_R13 * vz);
	const s64 a2 = (s64)(C2_R21 * vx) + (s64)(C2_R22 * vy) + (s64)(C2_R23 * vz);
	const s64 a3 = (s64)(C2_R31 * vx) + (s64)(C2_R32 * vy) + (s64)(C2_R33 * vz);
	s32 m1 = (s32)(a1 >> 12), m2 = (s32)(a2 >> 12), m3 = (s32)(a3 >> 12);
	C2_MAC1 = m1; C2_MAC2 = m2; C2_MAC3 = m3;
	if (m1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); m1 = 0x7fff; }
	else if (m1 < -0x8000) { flag |= (1u << 31) | (1u << 24); m1 = -0x8000; }
	if (m2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); m2 = 0x7fff; }
	else if (m2 < -0x8000) { flag |= (1u << 31) | (1u << 23); m2 = -0x8000; }
	if (m3 > 0x7fff) { flag |= (1u << 22); m3 = 0x7fff; }
	else if (m3 < -0x8000) { flag |= (1u << 22); m3 = -0x8000; }
	C2_IR1 = (s16)m1; C2_IR2 = (s16)m2; C2_IR3 = (s16)m3;
	C2_FLAG = flag;
}

int GTE_operator(int op)
{
	int v;
	int cv;
	int mx;
	int h_over_sz3 = 0;

	int lm = GTE_LM(gteop(op));
	m_sf = GTE_SF(gteop(op));

	C2_FLAG = 0;

	switch (GTE_FUNCT(gteop(op)))
	{
	case 0x00:
	case 0x01:
	{
		const s32 vx = C2_VX0;
		const s32 vy = C2_VY0;
		const s32 vz = C2_VZ0;
		const int sf = m_sf;
		const int minIR = lm ? 0 : -0x8000;
		u32 flag = 0;

		const s64 a1 = (s64)C2_TRX * 4096 + (s64)(C2_R11 * vx) + (s64)(C2_R12 * vy) + (s64)(C2_R13 * vz);
		const s64 a2 = (s64)C2_TRY * 4096 + (s64)(C2_R21 * vx) + (s64)(C2_R22 * vy) + (s64)(C2_R23 * vz);
		const s64 a3 = (s64)C2_TRZ * 4096 + (s64)(C2_R31 * vx) + (s64)(C2_R32 * vy) + (s64)(C2_R33 * vz);

		if (a1 > (s64)0x7ffffffffffLL) flag |= (1u << 31) | (1u << 30);
		if (a1 < (s64)-0x8000000000LL) flag |= (1u << 31) | (1u << 27);
		if (a2 > (s64)0x7ffffffffffLL) flag |= (1u << 31) | (1u << 29);
		if (a2 < (s64)-0x8000000000LL) flag |= (1u << 31) | (1u << 26);
		if (a3 > (s64)0x7ffffffffffLL) flag |= (1u << 31) | (1u << 28);
		if (a3 < (s64)-0x8000000000LL) flag |= (1u << 31) | (1u << 25);

		const s32 mac1 = (s32)(sf ? (a1 >> 12) : a1);
		const s32 mac2 = (s32)(sf ? (a2 >> 12) : a2);
		const s32 mac3 = (s32)(sf ? (a3 >> 12) : a3);
		C2_MAC1 = mac1;
		C2_MAC2 = mac2;
		C2_MAC3 = mac3;

		s32 ir1 = mac1;
		if (ir1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); ir1 = 0x7fff; }
		else if (ir1 < minIR) { flag |= (1u << 31) | (1u << 24); ir1 = minIR; }
		s32 ir2 = mac2;
		if (ir2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); ir2 = 0x7fff; }
		else if (ir2 < minIR) { flag |= (1u << 31) | (1u << 23); ir2 = minIR; }
		const s32 a3_12 = (s32)(a3 >> 12);
		if ((a3_12 < -0x8000) || (a3_12 > 0x7fff)) flag |= (1u << 22);
		s32 ir3 = mac3;
		if (ir3 > 0x7fff) ir3 = 0x7fff;
		else if (ir3 < minIR) ir3 = minIR;
		C2_IR1 = (s16)ir1;
		C2_IR2 = (s16)ir2;
		C2_IR3 = (s16)ir3;

		s32 szTmp = a3_12;
		if (szTmp > 0xffff) { flag |= (1u << 31) | (1u << 18); szTmp = 0xffff; }
		else if (szTmp < 0) { flag |= (1u << 31) | (1u << 18); szTmp = 0; }
		C2_SZ0 = C2_SZ1;
		C2_SZ1 = C2_SZ2;
		C2_SZ2 = C2_SZ3;
		C2_SZ3 = (u16)szTmp;

		u32 divRes = gte_divide(C2_H, (u16)szTmp);
		if (divRes == 0xffffffffu) { flag |= (1u << 31) | (1u << 17); divRes = 0x1ffffu; }
		else if (divRes > 0x1ffffu) { divRes = 0x1ffffu; }
		h_over_sz3 = (int)divRes;

		const s64 fx = (s64)C2_OFX + (s64)ir1 * h_over_sz3;
		if (fx > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
		if (fx < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
		s32 sx = (s32)(fx >> 16);
		if (sx > 0x3ff) { flag |= (1u << 31) | (1u << 14); sx = 0x3ff; }
		else if (sx < -0x400) { flag |= (1u << 31) | (1u << 14); sx = -0x400; }

		const s64 fy = (s64)C2_OFY + (s64)ir2 * h_over_sz3;
		if (fy > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
		if (fy < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
		s32 sy = (s32)(fy >> 16);
		if (sy > 0x3ff) { flag |= (1u << 31) | (1u << 13); sy = 0x3ff; }
		else if (sy < -0x400) { flag |= (1u << 31) | (1u << 13); sy = -0x400; }

		C2_SXY0 = C2_SXY1;
		C2_SXY1 = C2_SXY2;
		C2_SXY2 = ((u32)(u16)(s16)sx) | (((u32)(u16)(s16)sy) << 16);

		const s64 fdp = (s64)C2_DQB + ((s64)C2_DQA * h_over_sz3);
		if (fdp > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
		if (fdp < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
		C2_MAC0 = (s32)fdp;
		s32 ir0 = (s32)(fdp >> 12);
		if (ir0 < 0 || ir0 > 0x1000) flag |= (1u << 12);
		if (ir0 > 0x1000) ir0 = 0x1000;
		else if (ir0 < 0) ir0 = 0;
		C2_IR0 = (s16)ir0;
		C2_FLAG = flag;
		return 1;
	}

	case 0x06:
	{
		const s32 sx0 = C2_SX0, sy0 = C2_SY0;
		const s32 sx1 = C2_SX1, sy1 = C2_SY1;
		const s32 sx2 = C2_SX2, sy2 = C2_SY2;
		C2_MAC0 = sx0 * (sy1 - sy2) + sx1 * (sy2 - sy0) + sx2 * (sy0 - sy1);
		C2_FLAG = 0;
		return 1;
	}

	case 0x0c:

		C2_MAC1 = A1((s64)(C2_R22 * C2_IR3) - (C2_R33 * C2_IR2));
		C2_MAC2 = A2((s64)(C2_R33 * C2_IR1) - (C2_R11 * C2_IR3));
		C2_MAC3 = A3((s64)(C2_R11 * C2_IR2) - (C2_R22 * C2_IR1));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		return 1;

	case 0x10:

		C2_MAC1 = A1((C2_R << 16) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - (C2_R << 16)), 0)));
		C2_MAC2 = A2((C2_G << 16) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - (C2_G << 16)), 0)));
		C2_MAC3 = A3((C2_B << 16) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - (C2_B << 16)), 0)));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x11:

		C2_MAC1 = A1((C2_IR1 << 12) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - (C2_IR1 << 12)), 0)));
		C2_MAC2 = A2((C2_IR2 << 12) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - (C2_IR2 << 12)), 0)));
		C2_MAC3 = A3((C2_IR3 << 12) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - (C2_IR3 << 12)), 0)));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x12:

		mx = GTE_MX(gteop(op));
		v = GTE_V(gteop(op));
		cv = GTE_CV(gteop(op));

		switch (cv)
		{
		case 2:
			C2_MAC1 = A1((s64)(MX12(mx) * VY(v)) + (MX13(mx) * VZ(v)));
			C2_MAC2 = A2((s64)(MX22(mx) * VY(v)) + (MX23(mx) * VZ(v)));
			C2_MAC3 = A3((s64)(MX32(mx) * VY(v)) + (MX33(mx) * VZ(v)));
			Lm_B1(A1(((s64)CV1(cv) * 4096) + (MX11(mx) * VX(v))), 0);
			Lm_B2(A2(((s64)CV2(cv) * 4096) + (MX21(mx) * VX(v))), 0);
			Lm_B3(A3(((s64)CV3(cv) * 4096) + (MX31(mx) * VX(v))), 0);
			break;

		default:
			C2_MAC1 = A1(/*int44*/ (s64)((s64)CV1(cv) * 4096) + (MX11(mx) * VX(v)) + (MX12(mx) * VY(v)) + (MX13(mx) * VZ(v)));
			C2_MAC2 = A2(/*int44*/ (s64)((s64)CV2(cv) * 4096) + (MX21(mx) * VX(v)) + (MX22(mx) * VY(v)) + (MX23(mx) * VZ(v)));
			C2_MAC3 = A3(/*int44*/ (s64)((s64)CV3(cv) * 4096) + (MX31(mx) * VX(v)) + (MX32(mx) * VY(v)) + (MX33(mx) * VZ(v)));
			break;
		}

		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		return 1;

	case 0x13:

		C2_MAC1 = A1((s64)(C2_L11 * C2_VX0) + (C2_L12 * C2_VY0) + (C2_L13 * C2_VZ0));
		C2_MAC2 = A2((s64)(C2_L21 * C2_VX0) + (C2_L22 * C2_VY0) + (C2_L23 * C2_VZ0));
		C2_MAC3 = A3((s64)(C2_L31 * C2_VX0) + (C2_L32 * C2_VY0) + (C2_L33 * C2_VZ0));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
		C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
		C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1(((C2_R << 4) * C2_IR1) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - ((C2_R << 4) * C2_IR1)), 0)));
		C2_MAC2 = A2(((C2_G << 4) * C2_IR2) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - ((C2_G << 4) * C2_IR2)), 0)));
		C2_MAC3 = A3(((C2_B << 4) * C2_IR3) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - ((C2_B << 4) * C2_IR3)), 0)));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x14:

		C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
		C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
		C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1(((C2_R << 4) * C2_IR1) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - ((C2_R << 4) * C2_IR1)), 0)));
		C2_MAC2 = A2(((C2_G << 4) * C2_IR2) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - ((C2_G << 4) * C2_IR2)), 0)));
		C2_MAC3 = A3(((C2_B << 4) * C2_IR3) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - ((C2_B << 4) * C2_IR3)), 0)));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x16:

		for (v = 0; v < 3; v++)
		{
			C2_MAC1 = A1((s64)(C2_L11 * VX(v)) + (C2_L12 * VY(v)) + (C2_L13 * VZ(v)));
			C2_MAC2 = A2((s64)(C2_L21 * VX(v)) + (C2_L22 * VY(v)) + (C2_L23 * VZ(v)));
			C2_MAC3 = A3((s64)(C2_L31 * VX(v)) + (C2_L32 * VY(v)) + (C2_L33 * VZ(v)));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
			C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
			C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_MAC1 = A1(((C2_R << 4) * C2_IR1) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - ((C2_R << 4) * C2_IR1)), 0)));
			C2_MAC2 = A2(((C2_G << 4) * C2_IR2) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - ((C2_G << 4) * C2_IR2)), 0)));
			C2_MAC3 = A3(((C2_B << 4) * C2_IR3) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - ((C2_B << 4) * C2_IR3)), 0)));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_RGB0 = C2_RGB1;
			C2_RGB1 = C2_RGB2;
			C2_CD2 = C2_CODE;
			C2_R2 = Lm_C1(C2_MAC1 >> 4);
			C2_G2 = Lm_C2(C2_MAC2 >> 4);
			C2_B2 = Lm_C3(C2_MAC3 >> 4);
		}
		return 1;

	case 0x1b:

		C2_MAC1 = A1((s64)(C2_L11 * C2_VX0) + (C2_L12 * C2_VY0) + (C2_L13 * C2_VZ0));
		C2_MAC2 = A2((s64)(C2_L21 * C2_VX0) + (C2_L22 * C2_VY0) + (C2_L23 * C2_VZ0));
		C2_MAC3 = A3((s64)(C2_L31 * C2_VX0) + (C2_L32 * C2_VY0) + (C2_L33 * C2_VZ0));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
		C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
		C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1((C2_R << 4) * C2_IR1);
		C2_MAC2 = A2((C2_G << 4) * C2_IR2);
		C2_MAC3 = A3((C2_B << 4) * C2_IR3);
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x1c:

		C2_MAC1 = A1(/*int44*/ (s64)(((s64)C2_RBK) << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
		C2_MAC2 = A2(/*int44*/ (s64)(((s64)C2_GBK) << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
		C2_MAC3 = A3(/*int44*/ (s64)(((s64)C2_BBK) << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1((C2_R << 4) * C2_IR1);
		C2_MAC2 = A2((C2_G << 4) * C2_IR2);
		C2_MAC3 = A3((C2_B << 4) * C2_IR3);
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x1e:

		C2_MAC1 = A1((s64)(C2_L11 * C2_VX0) + (C2_L12 * C2_VY0) + (C2_L13 * C2_VZ0));
		C2_MAC2 = A2((s64)(C2_L21 * C2_VX0) + (C2_L22 * C2_VY0) + (C2_L23 * C2_VZ0));
		C2_MAC3 = A3((s64)(C2_L31 * C2_VX0) + (C2_L32 * C2_VY0) + (C2_L33 * C2_VZ0));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
		C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
		C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x20:

		for (v = 0; v < 3; v++)
		{
			C2_MAC1 = A1((s64)(C2_L11 * VX(v)) + (C2_L12 * VY(v)) + (C2_L13 * VZ(v)));
			C2_MAC2 = A2((s64)(C2_L21 * VX(v)) + (C2_L22 * VY(v)) + (C2_L23 * VZ(v)));
			C2_MAC3 = A3((s64)(C2_L31 * VX(v)) + (C2_L32 * VY(v)) + (C2_L33 * VZ(v)));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
			C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
			C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_RGB0 = C2_RGB1;
			C2_RGB1 = C2_RGB2;
			C2_CD2 = C2_CODE;
			C2_R2 = Lm_C1(C2_MAC1 >> 4);
			C2_G2 = Lm_C2(C2_MAC2 >> 4);
			C2_B2 = Lm_C3(C2_MAC3 >> 4);
		}
		return 1;

	case 0x28:

		C2_MAC1 = A1(C2_IR1 * C2_IR1);
		C2_MAC2 = A2(C2_IR2 * C2_IR2);
		C2_MAC3 = A3(C2_IR3 * C2_IR3);
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		return 1;

	case 0x29:

		C2_MAC1 = A1(((C2_R << 4) * C2_IR1) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - ((C2_R << 4) * C2_IR1)), 0)));
		C2_MAC2 = A2(((C2_G << 4) * C2_IR2) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - ((C2_G << 4) * C2_IR2)), 0)));
		C2_MAC3 = A3(((C2_B << 4) * C2_IR3) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - ((C2_B << 4) * C2_IR3)), 0)));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x2a:

		for (v = 0; v < 3; v++)
		{
			C2_MAC1 = A1((C2_R0 << 16) + (C2_IR0 * Lm_B1(A1(((s64)C2_RFC << 12) - (C2_R0 << 16)), 0)));
			C2_MAC2 = A2((C2_G0 << 16) + (C2_IR0 * Lm_B2(A2(((s64)C2_GFC << 12) - (C2_G0 << 16)), 0)));
			C2_MAC3 = A3((C2_B0 << 16) + (C2_IR0 * Lm_B3(A3(((s64)C2_BFC << 12) - (C2_B0 << 16)), 0)));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_RGB0 = C2_RGB1;
			C2_RGB1 = C2_RGB2;
			C2_CD2 = C2_CODE;
			C2_R2 = Lm_C1(C2_MAC1 >> 4);
			C2_G2 = Lm_C2(C2_MAC2 >> 4);
			C2_B2 = Lm_C3(C2_MAC3 >> 4);
		}
		return 1;

	case 0x2d:
	{
		const s64 z = (s64)C2_ZSF3 * ((s32)C2_SZ1 + (s32)C2_SZ2 + (s32)C2_SZ3);
		u32 flag = 0;
		if (z > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
		if (z < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
		C2_MAC0 = (s32)z;
		s32 otz = (s32)(z >> 12);
		if (otz > 0xffff) { flag |= (1u << 31) | (1u << 18); otz = 0xffff; }
		else if (otz < 0) { flag |= (1u << 31) | (1u << 18); otz = 0; }
		C2_OTZ = (u16)otz;
		C2_FLAG = flag;
		return 1;
	}

	case 0x2e:
	{
		const s64 z = (s64)C2_ZSF4 * ((s32)C2_SZ0 + (s32)C2_SZ1 + (s32)C2_SZ2 + (s32)C2_SZ3);
		u32 flag = 0;
		if (z > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
		if (z < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
		C2_MAC0 = (s32)z;
		s32 otz = (s32)(z >> 12);
		if (otz > 0xffff) { flag |= (1u << 31) | (1u << 18); otz = 0xffff; }
		else if (otz < 0) { flag |= (1u << 31) | (1u << 18); otz = 0; }
		C2_OTZ = (u16)otz;
		C2_FLAG = flag;
		return 1;
	}

	case 0x30:
	{
		/* Register-cached RTPT (3 vertices): load rotation matrix, translation, H, OFX, OFY once! */
		const s32 r11 = C2_R11, r12 = C2_R12, r13 = C2_R13;
		const s32 r21 = C2_R21, r22 = C2_R22, r23 = C2_R23;
		const s32 r31 = C2_R31, r32 = C2_R32, r33 = C2_R33;
		const s64 tx = (s64)C2_TRX * 4096;
		const s64 ty = (s64)C2_TRY * 4096;
		const s64 tz = (s64)C2_TRZ * 4096;
		const u16 hVal = C2_H;
		const s64 ofx = (s64)C2_OFX;
		const s64 ofy = (s64)C2_OFY;
		const int sf = m_sf;
		const int minIR = lm ? 0 : -0x8000;
		u32 flag = 0;

		u16 sz0 = C2_SZ3;
		u16 sz1 = 0, sz2 = 0, sz3 = 0;
		s32 mac1 = 0, mac2 = 0, mac3 = 0;
		s32 ir1 = 0, ir2 = 0, ir3 = 0;
		u32 sxyOut[3];

		for (v = 0; v < 3; v++)
		{
			const s32 vx = gteRegs.CP2D.p[v << 1].sw.l;
			const s32 vy = gteRegs.CP2D.p[v << 1].sw.h;
			const s32 vz = gteRegs.CP2D.p[(v << 1) + 1].sw.l;

			const s64 a1 = tx + (s64)(r11 * vx) + (s64)(r12 * vy) + (s64)(r13 * vz);
			const s64 a2 = ty + (s64)(r21 * vx) + (s64)(r22 * vy) + (s64)(r23 * vz);
			const s64 a3 = tz + (s64)(r31 * vx) + (s64)(r32 * vy) + (s64)(r33 * vz);

			if (a1 > (s64)0x7ffffffffffLL) flag |= (1u << 31) | (1u << 30);
			if (a1 < (s64)-0x8000000000LL) flag |= (1u << 31) | (1u << 27);
			if (a2 > (s64)0x7ffffffffffLL) flag |= (1u << 31) | (1u << 29);
			if (a2 < (s64)-0x8000000000LL) flag |= (1u << 31) | (1u << 26);
			if (a3 > (s64)0x7ffffffffffLL) flag |= (1u << 31) | (1u << 28);
			if (a3 < (s64)-0x8000000000LL) flag |= (1u << 31) | (1u << 25);

			mac1 = (s32)(sf ? (a1 >> 12) : a1);
			mac2 = (s32)(sf ? (a2 >> 12) : a2);
			mac3 = (s32)(sf ? (a3 >> 12) : a3);

			ir1 = mac1;
			if (ir1 > 0x7fff) { flag |= (1u << 31) | (1u << 24); ir1 = 0x7fff; }
			else if (ir1 < minIR) { flag |= (1u << 31) | (1u << 24); ir1 = minIR; }

			ir2 = mac2;
			if (ir2 > 0x7fff) { flag |= (1u << 31) | (1u << 23); ir2 = 0x7fff; }
			else if (ir2 < minIR) { flag |= (1u << 31) | (1u << 23); ir2 = minIR; }

			const s32 a3_12 = (s32)(a3 >> 12);
			if ((a3_12 < -0x8000) || (a3_12 > 0x7fff)) flag |= (1u << 22);
			ir3 = mac3;
			if (ir3 > 0x7fff) ir3 = 0x7fff;
			else if (ir3 < minIR) ir3 = minIR;

			s32 szTmp = a3_12;
			if (szTmp > 0xffff) { flag |= (1u << 31) | (1u << 18); szTmp = 0xffff; }
			else if (szTmp < 0) { flag |= (1u << 31) | (1u << 18); szTmp = 0; }
			u16 szCur = (u16)szTmp;
			if (v == 0) sz1 = szCur;
			else if (v == 1) sz2 = szCur;
			else sz3 = szCur;

			u32 divRes = gte_divide(hVal, szCur);
			if (divRes == 0xffffffffu) { flag |= (1u << 31) | (1u << 17); divRes = 0x1ffffu; }
			else if (divRes > 0x1ffffu) { divRes = 0x1ffffu; }
			h_over_sz3 = (int)divRes;

			const s64 fx = ofx + (s64)ir1 * h_over_sz3;
			if (fx > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
			if (fx < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
			s32 sx = (s32)(fx >> 16);
			if (sx > 0x3ff) { flag |= (1u << 31) | (1u << 14); sx = 0x3ff; }
			else if (sx < -0x400) { flag |= (1u << 31) | (1u << 14); sx = -0x400; }

			const s64 fy = ofy + (s64)ir2 * h_over_sz3;
			if (fy > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
			if (fy < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
			s32 sy = (s32)(fy >> 16);
			if (sy > 0x3ff) { flag |= (1u << 31) | (1u << 13); sy = 0x3ff; }
			else if (sy < -0x400) { flag |= (1u << 31) | (1u << 13); sy = -0x400; }

			sxyOut[v] = ((u32)(u16)(s16)sx) | (((u32)(u16)(s16)sy) << 16);
		}

		C2_MAC1 = mac1;
		C2_MAC2 = mac2;
		C2_MAC3 = mac3;
		C2_IR1 = (s16)ir1;
		C2_IR2 = (s16)ir2;
		C2_IR3 = (s16)ir3;
		C2_SZ0 = sz0;
		C2_SZ1 = sz1;
		C2_SZ2 = sz2;
		C2_SZ3 = sz3;
		C2_SXY0 = sxyOut[0];
		C2_SXY1 = sxyOut[1];
		C2_SXY2 = sxyOut[2];

		const s64 fdp = (s64)C2_DQB + ((s64)C2_DQA * h_over_sz3);
		if (fdp > 0x7fffffffLL) flag |= (1u << 31) | (1u << 16);
		if (fdp < -0x80000000LL) flag |= (1u << 31) | (1u << 15);
		C2_MAC0 = (s32)fdp;
		s32 ir0 = (s32)(fdp >> 12);
		if (ir0 < 0 || ir0 > 0x1000) flag |= (1u << 12);
		if (ir0 > 0x1000) ir0 = 0x1000;
		else if (ir0 < 0) ir0 = 0;
		C2_IR0 = (s16)ir0;
		C2_FLAG = flag;
		return 1;
	}

	case 0x3d:

		C2_MAC1 = A1(C2_IR0 * C2_IR1);
		C2_MAC2 = A2(C2_IR0 * C2_IR2);
		C2_MAC3 = A3(C2_IR0 * C2_IR3);
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x3e:

		C2_MAC1 = A1(gte_shift(C2_MAC1, -m_sf) + (C2_IR0 * C2_IR1));
		C2_MAC2 = A2(gte_shift(C2_MAC2, -m_sf) + (C2_IR0 * C2_IR2));
		C2_MAC3 = A3(gte_shift(C2_MAC3, -m_sf) + (C2_IR0 * C2_IR3));
		C2_IR1 = Lm_B1(C2_MAC1, lm);
		C2_IR2 = Lm_B2(C2_MAC2, lm);
		C2_IR3 = Lm_B3(C2_MAC3, lm);
		C2_RGB0 = C2_RGB1;
		C2_RGB1 = C2_RGB2;
		C2_CD2 = C2_CODE;
		C2_R2 = Lm_C1(C2_MAC1 >> 4);
		C2_G2 = Lm_C2(C2_MAC2 >> 4);
		C2_B2 = Lm_C3(C2_MAC3 >> 4);
		return 1;

	case 0x3f:

		for (v = 0; v < 3; v++)
		{
			C2_MAC1 = A1((s64)(C2_L11 * VX(v)) + (C2_L12 * VY(v)) + (C2_L13 * VZ(v)));
			C2_MAC2 = A2((s64)(C2_L21 * VX(v)) + (C2_L22 * VY(v)) + (C2_L23 * VZ(v)));
			C2_MAC3 = A3((s64)(C2_L31 * VX(v)) + (C2_L32 * VY(v)) + (C2_L33 * VZ(v)));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_MAC1 = A1(/*int44*/ (s64)((s64)C2_RBK << 12) + (C2_LR1 * C2_IR1) + (C2_LR2 * C2_IR2) + (C2_LR3 * C2_IR3));
			C2_MAC2 = A2(/*int44*/ (s64)((s64)C2_GBK << 12) + (C2_LG1 * C2_IR1) + (C2_LG2 * C2_IR2) + (C2_LG3 * C2_IR3));
			C2_MAC3 = A3(/*int44*/ (s64)((s64)C2_BBK << 12) + (C2_LB1 * C2_IR1) + (C2_LB2 * C2_IR2) + (C2_LB3 * C2_IR3));
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_MAC1 = A1((C2_R << 4) * C2_IR1);
			C2_MAC2 = A2((C2_G << 4) * C2_IR2);
			C2_MAC3 = A3((C2_B << 4) * C2_IR3);
			C2_IR1 = Lm_B1(C2_MAC1, lm);
			C2_IR2 = Lm_B2(C2_MAC2, lm);
			C2_IR3 = Lm_B3(C2_MAC3, lm);
			C2_RGB0 = C2_RGB1;
			C2_RGB1 = C2_RGB2;
			C2_CD2 = C2_CODE;
			C2_R2 = Lm_C1(C2_MAC1 >> 4);
			C2_G2 = Lm_C2(C2_MAC2 >> 4);
			C2_B2 = Lm_C3(C2_MAC3 >> 4);
		}
		return 1;
	}

	return 0;
}
