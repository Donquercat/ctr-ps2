/*
 * Derived from REDRIVER2/PsyCross MIT source:
 * externals/PsyCross/src/psx/INLINE_C.C
 * See THIRD_PARTY_NOTICES.md for copyright and license details.
 */

#include <macros.h>
#include <psx/gtereg.h>
#include <psx/inline_c.h>
#include <psx/libgte.h>

#if !defined(CTR_PS2)
extern u32 gte_leadingzerocount(u32 lzcs);

u32 MFC2(s32 reg)
{
	switch (reg)
	{
	case 1:
	case 3:
	case 5:
	case 8:
	case 9:
	case 10:
	case 11:
		gteRegs.CP2D.p[reg].d = (s32)gteRegs.CP2D.p[reg].sw.l;
		break;

	case 7:
	case 16:
	case 17:
	case 18:
	case 19:
		gteRegs.CP2D.p[reg].d = (u32)gteRegs.CP2D.p[reg].w.l;
		break;

	case 15:
		gteRegs.CP2D.p[reg].d = C2_SXY2;
		break;

	case 28:
	case 29:
		gteRegs.CP2D.p[reg].d = LIM(C2_IR1 >> 7, 0x1f, 0, 0) | (LIM(C2_IR2 >> 7, 0x1f, 0, 0) << 5) | (LIM(C2_IR3 >> 7, 0x1f, 0, 0) << 10);
		break;
	}

	return gteRegs.CP2D.p[reg].d;
}

s32 MFC2_S(s32 reg)
{
	// TODO(aalhendi): Confirm whether modifier reads should also use signed semantics.
	switch (reg)
	{
	case 1:
	case 3:
	case 5:
	case 8:
	case 9:
	case 10:
	case 11:
		gteRegs.CP2D.p[reg].d = (s32)gteRegs.CP2D.p[reg].sw.l;
		break;

	case 7:
	case 16:
	case 17:
	case 18:
	case 19:
		gteRegs.CP2D.p[reg].d = (u32)gteRegs.CP2D.p[reg].w.l;
		break;

	case 15:
		gteRegs.CP2D.p[reg].d = C2_SXY2;
		break;

	case 28:
	case 29:
		gteRegs.CP2D.p[reg].d = LIM(C2_IR1 >> 7, 0x1f, 0, 0) | (LIM(C2_IR2 >> 7, 0x1f, 0, 0) << 5) | (LIM(C2_IR3 >> 7, 0x1f, 0, 0) << 10);
		break;
	}

	return gteRegs.CP2D.p[reg].sd;
}

void MTC2(u32 value, s32 reg)
{
	switch (reg)
	{
#if defined(CTR_PS2)
	case 12:
		g_ps2GteSubpix[0] = 0;
		break;
	case 13:
		g_ps2GteSubpix[1] = 0;
		break;
	case 14:
		g_ps2GteSubpix[2] = 0;
		break;
#endif
	case 15:
		C2_SXY0 = C2_SXY1;
		C2_SXY1 = C2_SXY2;
		C2_SXY2 = value;
#if defined(CTR_PS2)
		g_ps2GteSubpix[0] = g_ps2GteSubpix[1];
		g_ps2GteSubpix[1] = g_ps2GteSubpix[2];
		g_ps2GteSubpix[2] = 0;
#endif
		break;

	case 28:
		C2_IR1 = (value & 0x1f) << 7;
		C2_IR2 = (value & 0x3e0) << 2;
		C2_IR3 = (value & 0x7c00) >> 3;
		break;

	case 30:
		C2_LZCR = gte_leadingzerocount(value);
		break;

	case 31:
		return;
	}

	gteRegs.CP2D.p[reg].d = value;
}

void MTC2_S(s32 value, s32 reg)
{
	switch (reg)
	{
#if defined(CTR_PS2)
	case 12:
		g_ps2GteSubpix[0] = 0;
		break;
	case 13:
		g_ps2GteSubpix[1] = 0;
		break;
	case 14:
		g_ps2GteSubpix[2] = 0;
		break;
#endif
	case 15:
		C2_SXY0 = C2_SXY1;
		C2_SXY1 = C2_SXY2;
		C2_SXY2 = value;
#if defined(CTR_PS2)
		g_ps2GteSubpix[0] = g_ps2GteSubpix[1];
		g_ps2GteSubpix[1] = g_ps2GteSubpix[2];
		g_ps2GteSubpix[2] = 0;
#endif
		break;

	case 28:
		C2_IR1 = (value & 0x1f) << 7;
		C2_IR2 = (value & 0x3e0) << 2;
		C2_IR3 = (value & 0x7c00) >> 3;
		break;

	case 30:
		C2_LZCR = gte_leadingzerocount(value);
		break;

	case 31:
		return;
	}

	gteRegs.CP2D.p[reg].sd = value;
}

void CTC2(u32 value, s32 reg)
{
	switch (reg)
	{
	case 4:
	case 12:
	case 20:
	case 26:
	case 27:
	case 29:
	case 30:
		value = (u32)(s32)(s16)value;
		break;

	case 31:
		value = value & 0x7ffff000;
		if ((value & 0x7f87e000) != 0)
		{
			value |= 0x80000000;
		}
		break;
	}

	gteRegs.CP2C.p[reg].d = value;
}

void CTC2_S(s32 value, s32 reg)
{
	switch (reg)
	{
	case 4:
	case 12:
	case 20:
	case 26:
	case 27:
	case 29:
	case 30:
		value = (s32)(s16)value;
		break;

	case 31:
		value = value & 0x7ffff000;
		if ((value & 0x7f87e000) != 0)
		{
			value |= 0x80000000;
		}
		break;
	}

	gteRegs.CP2C.p[reg].sd = value;
}

u32 CFC2(s32 reg)
{
	// TODO(aalhendi): Verify CFC2 control-register edge cases against PS1 GTE behavior.

	return gteRegs.CP2C.p[reg].d;
}

s32 CFC2_S(s32 reg)
{
	// TODO(aalhendi): Verify CFC2 control-register edge cases against PS1 GTE behavior.

	return gteRegs.CP2C.p[reg].sd;
}

s32 doCOP2(s32 op)
{
#if defined(CTR_PS2)
	/* Constant-folded inline fast paths when called with compile-time GTE opcodes */
	if (op == 0x01400006) /* NCLIP */
	{
		const s32 sx0 = C2_SX0, sy0 = C2_SY0;
		const s32 sx1 = C2_SX1, sy1 = C2_SY1;
		const s32 sx2 = C2_SX2, sy2 = C2_SY2;
		C2_MAC0 = sx0 * (sy1 - sy2) + sx1 * (sy2 - sy0) + sx2 * (sy0 - sy1);
		C2_FLAG = 0;
		return 1;
	}
	if (op == 0x0168002E) /* AVSZ4 */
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
	if (op == 0x0158002D) /* AVSZ3 */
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
	if (op == 0x0280030) /* RTPT (sf=1, lm=0) */
	{
		GTE_FastRTPT_SF1_LM0();
		return 1;
	}
	if (op == 0x0180001) /* RTPS (sf=1, lm=0) */
	{
		GTE_FastRTPS_SF1_LM0();
		return 1;
	}
	if (op == 0x0480012) /* RT / RTV0TR */
	{
		GTE_FastRT_TR_V0();
		return 1;
	}
	if (op == 0x0486012) /* RTV0 */
	{
		GTE_FastRTV_NoTR(0);
		return 1;
	}
	if (op == 0x048E012) /* RTV1 */
	{
		GTE_FastRTV_NoTR(1);
		return 1;
	}
	if (op == 0x0496012) /* RTV2 */
	{
		GTE_FastRTV_NoTR(2);
		return 1;
	}
	if (op == 0x049E012) /* RTIR */
	{
		GTE_FastRTV_NoTR(3);
		return 1;
	}
#endif
	return GTE_operator(op);
}
#endif
