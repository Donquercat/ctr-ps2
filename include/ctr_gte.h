#ifndef CTR_GTE_H
#define CTR_GTE_H

#include <ctr_math.h>
#include <psx/inline_c.h>
#include <psx/libgte.h>

static inline void CTR_GteLoadDelay(void)
{
#if !defined(CTR_NATIVE)
	__asm__ volatile("nop\n\t"
	                 "nop");
#endif
}

static inline void CTR_GteRegisterReadDelay(void)
{
#if !defined(CTR_NATIVE)
	__asm__ volatile("nop");
#endif
}

static inline void CTR_GteStoreU32(void *dst, u32 value)
{
#if defined(CTR_PS2)
	__builtin_memcpy(dst, &value, sizeof(u32));
#else
	u8 *bytes = (u8 *)dst;

	bytes[0] = (u8)value;
	bytes[1] = (u8)(value >> 8);
	bytes[2] = (u8)(value >> 16);
	bytes[3] = (u8)(value >> 24);
#endif
}

static inline void CTR_GteLoadSV0(const SVECTOR *v)
{
	MTC2(CTR_PackS16Pair(v->vx, v->vy), 0);
	MTC2(CTR_PackS16Pair(v->vz, 0), 1);
}

static inline void CTR_GteLoadSV1(const SVECTOR *v)
{
	MTC2(CTR_PackS16Pair(v->vx, v->vy), 2);
	MTC2(CTR_PackS16Pair(v->vz, 0), 3);
}

static inline void CTR_GteLoadSV2(const SVECTOR *v)
{
	MTC2(CTR_PackS16Pair(v->vx, v->vy), 4);
	MTC2(CTR_PackS16Pair(v->vz, 0), 5);
}

static inline void CTR_GteLoadSV3(const SVECTOR *v0, const SVECTOR *v1, const SVECTOR *v2)
{
	CTR_GteLoadSV0(v0);
	CTR_GteLoadSV1(v1);
	CTR_GteLoadSV2(v2);
}

static inline void CTR_GteLoadSVec3V0(const SVec3 *v)
{
#if defined(CTR_NATIVE)
	MTC2(CTR_PackS16Pair(v->x, v->y), 0);
	MTC2(CTR_PackS16Pair(v->z, 0), 1);
#else
	__asm__ volatile("lwc2 $0,0(%0)\n\t"
	                 "lwc2 $1,4(%0)"
	                 :
	                 : "r"(v));
#endif
}

static inline void CTR_GteLoadSVec3V1(const SVec3 *v)
{
	MTC2(CTR_PackS16Pair(v->x, v->y), 2);
	MTC2(CTR_PackS16Pair(v->z, 0), 3);
}

static inline void CTR_GteLoadSVec3V2(const SVec3 *v)
{
	MTC2(CTR_PackS16Pair(v->x, v->y), 4);
	MTC2(CTR_PackS16Pair(v->z, 0), 5);
}

static inline void CTR_GteLoadSVec3V3(const SVec3 *v0, const SVec3 *v1, const SVec3 *v2)
{
	CTR_GteLoadSVec3V0(v0);
	CTR_GteLoadSVec3V1(v1);
	CTR_GteLoadSVec3V2(v2);
}

static inline void CTR_GteLoadSVec3SlotV0(const SVec3Slot *v)
{
	MTC2(CTR_PackS16Pair(v->x, v->y), 0);
	MTC2(CTR_PackS16Pair(v->z, v->w), 1);
}

static inline void CTR_GteLoadS16TripletV0(const s16 *v)
{
	MTC2(CTR_PackS16Pair(v[0], v[1]), 0);
	MTC2(CTR_PackS16Pair(v[2], 0), 1);
}

static inline void CTR_GteLoadLVL(const s32 *v)
{
	MTC2((u32)v[0], 9);
	MTC2((u32)v[1], 10);
	MTC2((u32)v[2], 11);
}

#if defined(CTR_PS2)
#define PS2_SUBPIX_TABLE_SIZE 16384u
#define PS2_SUBPIX_TABLE_MASK (PS2_SUBPIX_TABLE_SIZE - 1u)
#define PS2_SUBPIX_MAGIC      0xA5u
extern u32 g_ps2GteSubpixXY[3];
extern u8 g_ps2GteSubpixValid[3];
extern u8 g_ps2GteMatDirty;
extern u32 g_ps2SubpixXY[PS2_SUBPIX_TABLE_SIZE];
extern u32 g_ps2SubpixTag[PS2_SUBPIX_TABLE_SIZE];
extern u32 g_ps2SubpixFrameGen;
extern void GTE_FastRTPS_Midpoint_PS2(const s16 *posA, const s16 *posB, s16 *dstPosOut);
extern void GTE_UpdateFloatCache_PS2(void);

#ifndef PS2_GTE_FLOAT_CACHE_DEFINED
#define PS2_GTE_FLOAT_CACHE_DEFINED
typedef struct PS2GteFloatCache
{
	float fR11, fR12, fR13;
	float fR21, fR22, fR23;
	float fR31, fR32, fR33;
	float fTx, fTy, fTz;
	float fH16, fOfx16, fOfy16;
	u32 hVal;
} PS2GteFloatCache;
#define g_ps2GteFloatCache ((PS2GteFloatCache *)0x70001600u)
#endif

static inline u32 GTE_ProjectPointFast_PS2(float fvx, float fvy, float fvz, s16 *outSxy, u32 *outSubpix, u32 *outDepth)
{
	if (__builtin_expect(g_ps2GteMatDirty != 0, 0))
	{
		GTE_UpdateFloatCache_PS2();
	}
	const PS2GteFloatCache *c = g_ps2GteFloatCache;
	const float cx = c->fTx + c->fR11 * fvx + c->fR12 * fvy + c->fR13 * fvz;
	const float cy = c->fTy + c->fR21 * fvx + c->fR22 * fvy + c->fR23 * fvz;
	const float cz = c->fTz + c->fR31 * fvx + c->fR32 * fvy + c->fR33 * fvz;

	s32 szTmp = (s32)cz;
	if (szTmp > 0xffff) szTmp = 0xffff;
	else if (szTmp < 0) szTmp = 0;
	const u32 szCur = (u32)szTmp;
	*outDepth = szCur;

	float invZ16;
	u32 overflow = 0;
	if ((c->hVal < (szCur << 1)) && (cz > 0.5f))
	{
		invZ16 = c->fH16 / cz;
	}
	else
	{
		overflow = 0x20000u;
		invZ16 = 31.999755859375f;
	}

	const float fsx16 = c->fOfx16 + cx * invZ16;
	const float fsy16 = c->fOfy16 + cy * invZ16;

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

static inline u32 GTE_ProjectTripleFast_PS2(const s16 *p0, const s16 *p1, const s16 *p2, s16 *sxy0, s16 *sxy1, s16 *sxy2, u32 *sub0, u32 *sub1, u32 *sub2,
                                            u32 *d0, u32 *d1, u32 *d2)
{
	if (__builtin_expect(g_ps2GteMatDirty != 0, 0))
	{
		GTE_UpdateFloatCache_PS2();
	}
	const PS2GteFloatCache *c = g_ps2GteFloatCache;
	const float fR11 = c->fR11, fR12 = c->fR12, fR13 = c->fR13;
	const float fR21 = c->fR21, fR22 = c->fR22, fR23 = c->fR23;
	const float fR31 = c->fR31, fR32 = c->fR32, fR33 = c->fR33;
	const float fTx = c->fTx, fTy = c->fTy, fTz = c->fTz;
	const u32 hVal = c->hVal;
	const float fH16 = c->fH16;
	const float fOfx16 = c->fOfx16;
	const float fOfy16 = c->fOfy16;
	u32 overflow = 0;

#define PS2_PROJ_VERT(PT, SXY, SUB, DEP)                                                    \
	do                                                                                      \
	{                                                                                       \
		const float _vx = (float)(PT)[0];                                                   \
		const float _vy = (float)(PT)[1];                                                   \
		const float _vz = (float)(PT)[2];                                                   \
		const float _cx = fTx + fR11 * _vx + fR12 * _vy + fR13 * _vz;                       \
		const float _cy = fTy + fR21 * _vx + fR22 * _vy + fR23 * _vz;                       \
		const float _cz = fTz + fR31 * _vx + fR32 * _vy + fR33 * _vz;                       \
		s32 _szTmp = (s32)_cz;                                                              \
		if (_szTmp > 0xffff) _szTmp = 0xffff;                                               \
		else if (_szTmp < 0) _szTmp = 0;                                                    \
		const u32 _szCur = (u32)_szTmp;                                                     \
		*(DEP) = _szCur;                                                                    \
		float _invZ16;                                                                      \
		if ((hVal < (_szCur << 1)) && (_cz > 0.5f))                                         \
		{                                                                                   \
			_invZ16 = fH16 / _cz;                                                           \
		}                                                                                   \
		else                                                                                \
		{                                                                                   \
			overflow = 0x20000u;                                                            \
			_invZ16 = 31.999755859375f;                                                     \
		}                                                                                   \
		const float _fsx16 = fOfx16 + _cx * _invZ16;                                        \
		const float _fsy16 = fOfy16 + _cy * _invZ16;                                        \
		s32 _sx16, _sy16;                                                                   \
		if (_fsx16 > 16368.0f) _sx16 = 16368;                                               \
		else if (_fsx16 < -16384.0f) _sx16 = -16384;                                        \
		else _sx16 = (s32)(_fsx16 + 16384.5f) - 16384;                                      \
		if (_fsy16 > 16368.0f) _sy16 = 16368;                                               \
		else if (_fsy16 < -16384.0f) _sy16 = -16384;                                        \
		else _sy16 = (s32)(_fsy16 + 16384.5f) - 16384;                                      \
		(SXY)[0] = (s16)(_sx16 >> 4);                                                       \
		(SXY)[1] = (s16)(_sy16 >> 4);                                                       \
		*(SUB) = ((u32)(u16)(s16)_sx16) | (((u32)(u16)(s16)_sy16) << 16);                   \
	} while (0)

	PS2_PROJ_VERT(p0, sxy0, sub0, d0);
	PS2_PROJ_VERT(p1, sxy1, sub1, d1);
	PS2_PROJ_VERT(p2, sxy2, sub2, d2);
#undef PS2_PROJ_VERT
	return overflow;
}

static inline u8 PS2Subpix_PackFrac(u32 xy16)
{
	return (u8)((xy16 & 0xFu) | (((xy16 >> 16) & 0xFu) << 4));
}

static inline u32 PS2Subpix_UnpackFrac(s16 x, s16 y, u8 frac)
{
	const s32 x16 = ((s32)x << 4) | (s32)(frac & 0xFu);
	const s32 y16 = ((s32)y << 4) | (s32)(frac >> 4);
	return ((u32)(u16)(s16)x16) | (((u32)(u16)(s16)y16) << 16);
}

static inline u32 PS2Subpix_MakeTag(const void *ptr)
{
	return (g_ps2SubpixFrameGen << 15) | (u32)(((uintptr_t)ptr >> 16) & 0x7FFFu);
}

static inline void PS2Subpix_StoreXY(const void *ptr, u32 xy16)
{
	u32 idx = ((uintptr_t)ptr >> 2) & PS2_SUBPIX_TABLE_MASK;
	g_ps2SubpixXY[idx] = xy16;
	g_ps2SubpixTag[idx] = PS2Subpix_MakeTag(ptr);
}

static inline void PS2Subpix_StoreSlot(const void *ptr, int slot)
{
	if (g_ps2GteSubpixValid[slot])
	{
		PS2Subpix_StoreXY(ptr, g_ps2GteSubpixXY[slot]);
	}
}

static inline int PS2Subpix_LoadXY(const void *ptr, u32 *xy16Out)
{
	u32 idx = ((uintptr_t)ptr >> 2) & PS2_SUBPIX_TABLE_MASK;
	if (g_ps2SubpixTag[idx] == PS2Subpix_MakeTag(ptr))
	{
		*xy16Out = g_ps2SubpixXY[idx];
		return 1;
	}
	return 0;
}
#endif

static inline void CTR_GteStoreSXY(void *xy)
{
	CTR_GteStoreU32(xy, MFC2(14));
#if defined(CTR_PS2)
	PS2Subpix_StoreSlot(xy, 2);
#endif
}

static inline void CTR_GteStoreSXY0(void *xy)
{
	CTR_GteStoreU32(xy, MFC2(12));
#if defined(CTR_PS2)
	PS2Subpix_StoreSlot(xy, 0);
#endif
}

static inline void CTR_GteStoreSXY1(void *xy)
{
	CTR_GteStoreU32(xy, MFC2(13));
#if defined(CTR_PS2)
	PS2Subpix_StoreSlot(xy, 1);
#endif
}

static inline void CTR_GteStoreSXY2(void *xy)
{
	CTR_GteStoreSXY(xy);
}

static inline void CTR_GteStoreSXY3(void *xy0, void *xy1, void *xy2)
{
	CTR_GteStoreU32(xy0, MFC2(12));
	CTR_GteStoreU32(xy1, MFC2(13));
	CTR_GteStoreU32(xy2, MFC2(14));
#if defined(CTR_PS2)
	PS2Subpix_StoreSlot(xy0, 0);
	PS2Subpix_StoreSlot(xy1, 1);
	PS2Subpix_StoreSlot(xy2, 2);
#endif
}

static inline s32 CTR_GteReadMAC1(void)
{
	return MFC2_S(25);
}

#ifdef CTR_NATIVE
#define CTR_GteReadMAC123(x, y, z) \
	do                             \
	{                              \
		(x) = MFC2_S(25);          \
		(y) = MFC2_S(26);          \
		(z) = MFC2_S(27);          \
	} while (0)
#else
// NOTE(aalhendi): Capture all three MAC values before CPU scaling can reuse
// their registers; unlike IR reads, these retain the full signed components.
#define CTR_GteReadMAC123(x, y, z) __asm__ volatile("mfc2 %0,$25\n\tmfc2 %1,$26\n\tmfc2 %2,$27" : "=r"(x), "=r"(y), "=r"(z))
#endif

#ifdef CTR_NATIVE
#define CTR_GteLoadLightMatrix(matrix) gte_SetLightMatrix(matrix)
#else
// NOTE(aalhendi): Preserve retail's paired loads and scratch-register
// clobbers when transferring the five lighting-matrix words to the GTE.
// The memory clobber covers the hidden loads without exposing a second
// matrix-address operand to the old compiler's register allocator.
#define CTR_GteLoadLightMatrix(matrix)                     \
	({                                                     \
		const MATRIX *ctrLightMatrix = (matrix);           \
		__asm__ volatile("lw $12,0(%0)\n\t"                \
		                 "lw $13,4(%0)\n\t"                \
		                 "ctc2 $12,$8\n\t"                 \
		                 "ctc2 $13,$9\n\t"                 \
		                 "lw $12,8(%0)\n\t"                \
		                 "lw $13,12(%0)\n\t"               \
		                 "lw $14,16(%0)\n\t"               \
		                 "ctc2 $12,$10\n\t"                \
		                 "ctc2 $13,$11\n\t"                \
		                 "ctc2 $14,$12"                    \
		                 :                                 \
		                 : "r"(ctrLightMatrix)             \
		                 : "$12", "$13", "$14", "memory"); \
	})
#endif

// NOTE(aalhendi): PSX stores full MAC components directly to memory, without
// a CPU-register transfer or IR clamping. The helpers name hardware MAC1..3.
#ifdef CTR_NATIVE
static inline void CTR_GteStoreMAC1(s32 *out)
{
	*out = (s32)MFC2(25);
}

static inline void CTR_GteStoreMAC2(s32 *out)
{
	*out = (s32)MFC2(26);
}

static inline void CTR_GteStoreMAC3(s32 *out)
{
	*out = (s32)MFC2(27);
}
#else
#define CTR_GteStoreMAC1(out) __asm__ volatile("swc2 $25,0(%0)" : : "r"(out) : "memory")
#define CTR_GteStoreMAC2(out) __asm__ volatile("swc2 $26,0(%0)" : : "r"(out) : "memory")
#define CTR_GteStoreMAC3(out) __asm__ volatile("swc2 $27,0(%0)" : : "r"(out) : "memory")
#endif

static inline void CTR_GteStoreMAC(s32 *out)
{
#if defined(CTR_NATIVE)
	out[0] = (s32)MFC2(25);
	out[1] = (s32)MFC2(26);
	out[2] = (s32)MFC2(27);
#else
	register s32 value __asm__("$7");

	value = (s32)MFC2(25);
	__asm__ volatile("nop");
	out[0] = value;

	value = (s32)MFC2(26);
	__asm__ volatile("nop");
	out[1] = value;

	value = (s32)MFC2(27);
	__asm__ volatile("" : : "r"(value));
	out[2] = value;
#endif
}

static inline void CTR_GteStoreSV(SVECTOR *out)
{
	out->vx = (s16)MFC2(9);
	out->vy = (s16)MFC2(10);
	out->vz = (s16)MFC2(11);
}

static inline void CTR_GteStoreS16Triplet(s16 *out)
{
	out[0] = (s16)MFC2(9);
	out[1] = (s16)MFC2(10);
	out[2] = (s16)MFC2(11);
}

#endif
