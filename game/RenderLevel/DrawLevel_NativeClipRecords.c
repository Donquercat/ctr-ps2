static int DrawLevelOvr1P_SourceInsideClipRecordWindow(const struct DrawLevelOvr1PScratchVertex *src)
{
	const s16 *center = CTR_VECTOR_DATA(&(DrawLevelOvr1P_Scratch()->projectedCenter));
	s32 x = (s32)src->pos[0] - center[0];
	s32 y = (s32)src->pos[1] - center[1];
	s32 z = (s32)src->pos[2] - center[2];

	if (x < 0)
	{
		x = -x;
	}

	if (y < 0)
	{
		y = -y;
	}

	if (z < 0)
	{
		z = -z;
	}

	// NOTE(aalhendi): Retail 0x800a4f38/0x800a3640 use the sign bit of these
	// extent checks ANDed together; negative means the source point is inside.
	u32 insideBits = (u32)(x - 0x100) & (u32)(y - 0x180) & (u32)(z - 0x100);
	return (s32)insideBits < 0;
}

static int DrawLevelOvr1P_ShouldWriteRenderedClippedRecord(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int count)
{
	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		if (DrawLevelOvr1P_SourceInsideClipRecordWindow(&projected[indices[vertexIndex]]))
		{
			return 1;
		}
	}

	return 0;
}

#if defined(CTR_PS2)
#define PS2_CLIP_VERT_POSF_SIZE 2048u
#define PS2_CLIP_VERT_POSF_MASK (PS2_CLIP_VERT_POSF_SIZE - 1u)
static float s_clipVertPosF[PS2_CLIP_VERT_POSF_SIZE][3];
static u32 s_clipVertPosFTag[PS2_CLIP_VERT_POSF_SIZE];
#endif

static void DrawLevelOvr1P_CopyClipRecordVertex(struct DrawLevelOvr1PClipRecordVertex *dst, const struct DrawLevelOvr1PScratchVertex *src)
{
	CTR_COPY_VEC3(dst->pos, src->pos);
	dst->flags = src->flags;
	DrawLevelOvr1P_CopyColorWord(dst->color_hi, src->color_hi);

	// NOTE(aalhendi): Retail 0x800a4f78/0x800a3680 OR scratch byte 0x13 into
	// the record color/code word; the 0x800aa790 consumer uses it for near masks.
	dst->color_hi[3] |= src->clipHalfNear;
#if defined(CTR_PS2)
	{
		const u32 idx = DLSubpix_Idx(&src->posScreen[0]);
		const u32 cIdx = ((u32)(uintptr_t)dst >> 2) & PS2_CLIP_VERT_POSF_MASK;
		if (s_dlScratchPosFValid[idx])
		{
			s_clipVertPosF[cIdx][0] = s_dlScratchPosF[idx][0];
			s_clipVertPosF[cIdx][1] = s_dlScratchPosF[idx][1];
			s_clipVertPosF[cIdx][2] = s_dlScratchPosF[idx][2];
			s_clipVertPosFTag[cIdx] = (u32)(uintptr_t)dst;
		}
		else
		{
			s_clipVertPosFTag[cIdx] = 0u;
		}
	}
#endif
}

static void DrawLevelOvr1P_StoreRenderedClipRecordHeader(u32 tableWord)
{
	// NOTE(aalhendi): Retail rendered helpers 0x800a84dc/0x800aa0fc store
	// clipped-record polarity at scratch 0x80 before helper-local dispatch.
	DrawLevelOvr1P_Scratch()->clipRecordHeader = (DrawLevelOvr1P_GetActiveDrawOrderLow() & 0x80000000u) | ((tableWord & 0x80000000u) >> 1);
}

static u32 DrawLevelOvr1P_GetRenderedClipRecordHeader(const struct QuadBlock *block, int count)
{
	u32 header = DrawLevelOvr1P_Scratch()->clipRecordHeader;

	(void)block;

	// NOTE(aalhendi): Retail 0x800a4dcc/0x800a4e70 ORs the GT4 count bit into
	// the stored scratch 0x80 polarity word when writing clipped records.
	if (count == 4)
	{
		header |= 1;
	}

	return header;
}

static int DrawLevelOvr1P_WriteWaterRenderedClippedRecordAtOtEntry(struct PushBuffer *pb, const struct DrawLevelOvr1PScratchVertex *projected,
                                                                   const int *indices, int count, u32 *otEntry)
{
	struct DrawLevelOvr1PClipRecord *record;
	u8 *cursor = DrawLevelOvr1P_GetClipRecordCursor();
	u32 recordSize = DrawLevelOvr1P_GetClipRecordSize(count);

	(void)pb;

	if (!DrawLevelOvr1P_ShouldWriteRenderedClippedRecord(projected, indices, count))
	{
		return 1;
	}

	if (!DrawLevelOvr1P_CanWriteClipRecord(cursor, recordSize))
	{
		return 1;
	}

	record = (struct DrawLevelOvr1PClipRecord *)cursor;
	// NOTE(aalhendi): Retail water-rendered clipped-record writers
	// 0x800a34d4/0x800a3578 store the inherited GP/OT pointer directly.
	record->header = count == 4 ? 0x80000001u : 0x80000000u;
	record->otEntry = (u32)otEntry;
	record->tpage = DrawLevelOvr1P_Scratch()->uv.uv1.halves.high;
	record->clut = DrawLevelOvr1P_Scratch()->uv.uv0.halves.high;

	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		DrawLevelOvr1P_CopyClipRecordVertex(&record->vertex[vertexIndex], &projected[indices[vertexIndex]]);
	}

	DrawLevelOvr1P_SetClipRecordCursor(cursor + recordSize);
	return 1;
}

static int DrawLevelOvr1P_ShouldEmitClipRecordNclip(s32 nclip, const struct DrawLevelOvr1PClipRecord *record)
{
	s32 header = (s32)record->header;

	if (nclip == 0)
	{
		return 0;
	}

	if (header < 0)
	{
		return 1;
	}

	return (s32)((u32)nclip ^ ((u32)header << 1)) > 0;
}

static u32 DrawLevelOvr1P_GetClipRecordColorCode(const struct DrawLevelOvr1PScratchVertex *projected, u32 code)
{
	return (CTR_ReadU32LE(projected->color_hi) & 0x00ffffff) | (code << 24);
}

static u32 DrawLevelOvr1P_GetClipRecordSignedUvWord(const struct DrawLevelOvr1PScratchVertex *projected)
{
	return (u32)(s32)(s16)projected->flags;
}

static void DrawLevelOvr1P_SetClipRecordPageScratch(const struct DrawLevelOvr1PClipRecord *record)
{
	DrawLevelOvr1P_Scratch()->uv.uv1.halves.high = record->tpage;
	DrawLevelOvr1P_Scratch()->uv.uv0.halves.high = record->clut;
}

static struct DrawLevelOvr1PScratchVertex *DrawLevelOvr1P_GetClipRecordWorkspace(void)
{
	return CTR_SCRATCHPAD_PTR(struct DrawLevelOvr1PScratchVertex, DRAW_LEVEL_OVR1P_PROJECTED_FRAME0_OFFSET);
}

static u32 DrawLevelOvr1P_StoreClipRecordUvScratch(const struct DrawLevelOvr1PScratchVertex *projected, enum DrawLevelOvr1PUvScratchSlot slot)
{
	struct DrawLevelOvr1PUvScratch *scratch = &DrawLevelOvr1P_Scratch()->uv;

	switch (slot)
	{
	case DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_0:
		scratch->uv0.halves.low = (s16)projected->flags;
		return scratch->uv0.packed;

	case DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_1:
		scratch->uv1.halves.low = (s16)projected->flags;
		return scratch->uv1.packed;

	case DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_2:
	default:
		scratch->uv2.halves.low = (s16)projected->flags;
		return scratch->uv2.packed;
	}
}

#if defined(CTR_PS2)
static u32 s_clipEmitSubpixXY[4];
static u8 s_clipEmitSubpixValid[4];
static float s_clipR11, s_clipR12, s_clipR13;
static float s_clipR21, s_clipR22, s_clipR23;
static float s_clipR31, s_clipR32, s_clipR33;
static float s_clipTx, s_clipTy, s_clipTz;
static float s_clipH16, s_clipOfx16, s_clipOfy16;
static float s_clipCamPos[8][3];

static inline u32 DrawLevelOvr1P_ProjectClipCamFloat(const float cam[3], s16 outSxy[2])
{
	const float cz = cam[2];
	const float invZ16 = (cz > 0.5f) ? (s_clipH16 / cz) : 31.999755859375f;
	const float fsx16 = s_clipOfx16 + cam[0] * invZ16;
	const float fsy16 = s_clipOfy16 + cam[1] * invZ16;
	s32 sx16, sy16;

	if (fsx16 > 16368.0f) sx16 = 16368;
	else if (fsx16 < -16384.0f) sx16 = -16384;
	else sx16 = (s32)(fsx16 + 16384.5f) - 16384;

	if (fsy16 > 16368.0f) sy16 = 16368;
	else if (fsy16 < -16384.0f) sy16 = -16384;
	else sy16 = (s32)(fsy16 + 16384.5f) - 16384;

	outSxy[0] = (s16)(sx16 >> 4);
	outSxy[1] = (s16)(sy16 >> 4);
	return ((u32)(u16)(s16)sx16) | (((u32)(u16)(s16)sy16) << 16);
}
#endif

static void DrawLevelOvr1P_WriteClipRecordGT3(POLY_GT3 *poly, const struct DrawLevelOvr1PScratchVertex *emit, u32 code, u32 uv0, u32 uv1, u32 uv2)
{
	CtrGpu_WriteColorCode(&poly->r0, DrawLevelOvr1P_GetClipRecordColorCode(&emit[0], code));
	CtrGpu_WritePackedXY(&poly->x0, DrawLevelOvr1P_PackProjectedSxy(&emit[0]));
	CtrGpu_WritePackedUVWord(&poly->u0, uv0);
	CtrGpu_WriteColorCode(&poly->r1, DrawLevelOvr1P_GetClipRecordColorCode(&emit[1], 0));
	CtrGpu_WritePackedXY(&poly->x1, DrawLevelOvr1P_PackProjectedSxy(&emit[1]));
	CtrGpu_WritePackedUVWord(&poly->u1, uv1);
	CtrGpu_WriteColorCode(&poly->r2, DrawLevelOvr1P_GetClipRecordColorCode(&emit[2], 0));
	CtrGpu_WritePackedXY(&poly->x2, DrawLevelOvr1P_PackProjectedSxy(&emit[2]));
	CtrGpu_WritePackedUVWord(&poly->u2, uv2);
#if defined(CTR_PS2)
	poly->p1 = s_clipEmitSubpixValid[0] ? PS2Subpix_PackFrac(s_clipEmitSubpixXY[0]) : 0u;
	poly->p2 = s_clipEmitSubpixValid[1] ? PS2Subpix_PackFrac(s_clipEmitSubpixXY[1]) : 0u;
	poly->pad2 = (u16)((PS2_SUBPIX_MAGIC << 8) | (s_clipEmitSubpixValid[2] ? PS2Subpix_PackFrac(s_clipEmitSubpixXY[2]) : 0u));
#endif
}

static void DrawLevelOvr1P_WriteClipRecordGT4(POLY_GT4 *poly, const struct DrawLevelOvr1PScratchVertex *emit, u32 code, u32 uv0, u32 uv1, u32 uv2)
{
	DrawLevelOvr1P_WriteClipRecordGT3((POLY_GT3 *)poly, emit, code, uv0, uv1, uv2);
	CtrGpu_WriteColorCode(&poly->r3, DrawLevelOvr1P_GetClipRecordColorCode(&emit[3], 0));
	CtrGpu_WritePackedXY(&poly->x3, DrawLevelOvr1P_PackProjectedSxy(&emit[3]));
	CtrGpu_WritePackedUVWord(&poly->u3, DrawLevelOvr1P_GetClipRecordSignedUvWord(&emit[3]));
#if defined(CTR_PS2)
	poly->p3 = (u8)poly->pad2;
	poly->pad3 = (u16)((PS2_SUBPIX_MAGIC << 8) | (s_clipEmitSubpixValid[3] ? PS2Subpix_PackFrac(s_clipEmitSubpixXY[3]) : 0u));
#endif
}

static void DrawLevelOvr1P_SetClipRecordSourceDelta(struct DrawLevelOvr1PScratchVertex *projected, s16 delta)
{
	CTR_WriteU16LE(&projected->clipNear, (u16)delta);
}

static s16 DrawLevelOvr1P_GetClipRecordSourceDelta(const struct DrawLevelOvr1PScratchVertex *projected)
{
	return (s16)CTR_ReadU16LE(&projected->clipNear);
}

static void DrawLevelOvr1P_GetClipRecordSourceVector(const struct DrawLevelOvr1PScratchVertex *projected, SVECTOR *source)
{
	if (DrawLevelOvr1P_GetClipRecordSourceDelta(projected) < 0)
	{
		source->vx = projected->posScreen[0];
		source->vy = projected->posScreen[1];
		source->vz = (s16)projected->depth;
	}
	else
	{
		source->vx = projected->pos[0];
		source->vy = projected->pos[1];
		source->vz = projected->pos[2];
	}

	source->pad = 0;
}

static s32 DrawLevelOvr1P_ProjectClipRecordEmitVertices(struct DrawLevelOvr1PScratchVertex *dst, const struct DrawLevelOvr1PScratchVertex *projected,
                                                        const int *indices, int count)
{
#if defined(CTR_PS2)
	const struct DrawLevelOvr1PScratchVertex *workBase = DrawLevelOvr1P_GetClipRecordWorkspace();
	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		const int srcSlot = (int)(&projected[indices[vertexIndex]] - workBase) & 7;
		dst[vertexIndex] = projected[indices[vertexIndex]];
		s_clipEmitSubpixXY[vertexIndex] = DrawLevelOvr1P_ProjectClipCamFloat(s_clipCamPos[srcSlot], dst[vertexIndex].posScreen);
		s_clipEmitSubpixValid[vertexIndex] = 1;
	}
	{
		const u32 p0 = s_clipEmitSubpixXY[0];
		const u32 p1 = s_clipEmitSubpixXY[1];
		const u32 p2 = s_clipEmitSubpixXY[2];
		const float x0 = (float)(s16)p0, y0 = (float)(s16)(p0 >> 16);
		const float x1 = (float)(s16)p1, y1 = (float)(s16)(p1 >> 16);
		const float x2 = (float)(s16)p2, y2 = (float)(s16)(p2 >> 16);
		const float cross = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
		return (cross > 0.0f) ? 1 : ((cross < 0.0f) ? -1 : 0);
	}
#else
	SVECTOR source[4];
	s32 nclip;

	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		dst[vertexIndex] = projected[indices[vertexIndex]];
		DrawLevelOvr1P_GetClipRecordSourceVector(&projected[indices[vertexIndex]], &source[vertexIndex]);
	}

	CTR_GteLoadSV3(&source[0], &source[1], &source[2]);
	gte_rtpt();
	CTR_GteStoreSXY3(&dst[0].posScreen[0], &dst[1].posScreen[0], &dst[2].posScreen[0]);
	gte_nclip();
	gte_stopz(&nclip);

	if (count == 4)
	{
		CTR_GteLoadSV0(&source[3]);
		gte_rtps();
		CTR_GteStoreSXY(&dst[3].posScreen[0]);
	}

	return nclip;
#endif
}

static void DrawLevelOvr1P_ProjectClipRecordEmitVertex(struct DrawLevelOvr1PScratchVertex *dst, const struct DrawLevelOvr1PScratchVertex *projected)
{
#if defined(CTR_PS2)
	const struct DrawLevelOvr1PScratchVertex *workBase = DrawLevelOvr1P_GetClipRecordWorkspace();
	const int srcSlot = (int)(projected - workBase) & 7;
	*dst = *projected;
	s_clipEmitSubpixXY[3] = DrawLevelOvr1P_ProjectClipCamFloat(s_clipCamPos[srcSlot], dst->posScreen);
	s_clipEmitSubpixValid[3] = 1;
#else
	SVECTOR source;

	*dst = *projected;
	DrawLevelOvr1P_GetClipRecordSourceVector(projected, &source);

	CTR_GteLoadSV0(&source);
	gte_rtps();
	CTR_GteStoreSXY(&dst->posScreen[0]);
#endif
}

static int DrawLevelOvr1P_EmitClipRecordGT3(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, const struct DrawLevelOvr1PScratchVertex *projected,
                                            const int *indices, const struct DrawLevelOvr1PClipRecord *record);

static int DrawLevelOvr1P_EmitClipRecordGT4(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, const struct DrawLevelOvr1PScratchVertex *projected,
                                            const int *indices, const struct DrawLevelOvr1PClipRecord *record)
{
	struct DrawLevelOvr1PScratchVertex emit[4];
	int emitIndices[4] = {0, 1, 2, 3};
	int fallbackIndices[3] = {indices[1], indices[3], indices[2]};

	// NOTE(aalhendi): Retail 0x800aad44 projects the fourth vertex only after
	// the first triangle survives the NCLIP/header fold.
	s32 nclip = DrawLevelOvr1P_ProjectClipRecordEmitVertices(emit, projected, indices, 3);

	// NOTE(aalhendi): Retail GT4 helper 0x800aad44 falls back to the GT3 helper
	// with vertices 1/3/2 when the first triangle fails its NCLIP fold.
	if (!DrawLevelOvr1P_ShouldEmitClipRecordNclip(nclip, record))
	{
		return DrawLevelOvr1P_EmitClipRecordGT3(pb, primMem, otEntry, projected, fallbackIndices, record);
	}

	DrawLevelOvr1P_ProjectClipRecordEmitVertex(&emit[3], &projected[indices[3]]);

	if (DrawLevelOvr1P_IsProjectedFaceOffscreen(pb, emit, emitIndices))
	{
		return 1;
	}

	// NOTE(aalhendi): Retail relies on the 0x800aa848 per-record 0xd68 prim reserve.
	POLY_GT4 *prim = primMem->cursor;
	POLY_GT4 *nextPrim = prim + 1;
	u32 uv0 = DrawLevelOvr1P_StoreClipRecordUvScratch(&emit[0], DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_0);
	u32 uv1 = DrawLevelOvr1P_StoreClipRecordUvScratch(&emit[1], DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_1);
	u32 uv2 = DrawLevelOvr1P_StoreClipRecordUvScratch(&emit[2], DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_2);
	u32 code = DrawLevelOvr1P_SelectRawPrimitiveCode(uv1, 0x3e, 0x3c);

	DrawLevelOvr1P_WriteClipRecordGT4(prim, emit, code, uv0, uv1, uv2);
	DrawLevelOvr1P_AddRawPrimToOt(primMem, prim, 12, otEntry);
	primMem->cursor = nextPrim;
	return 1;
}

static int DrawLevelOvr1P_EmitClipRecordGT3(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, const struct DrawLevelOvr1PScratchVertex *projected,
                                            const int *indices, const struct DrawLevelOvr1PClipRecord *record)
{
	struct DrawLevelOvr1PScratchVertex emit[3];
	int emitIndices[3] = {0, 1, 2};

	s32 nclip = DrawLevelOvr1P_ProjectClipRecordEmitVertices(emit, projected, indices, 3);

	if (!DrawLevelOvr1P_ShouldEmitClipRecordNclip(nclip, record))
	{
		return 1;
	}

	if (DrawLevelOvr1P_IsProjectedTriOffscreen(pb, emit, emitIndices))
	{
		return 1;
	}

	// NOTE(aalhendi): Retail relies on the 0x800aa848 per-record 0xd68 prim reserve.
	POLY_GT3 *prim = primMem->cursor;
	POLY_GT3 *nextPrim = prim + 1;
	u32 uv0 = DrawLevelOvr1P_StoreClipRecordUvScratch(&emit[0], DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_0);
	u32 uv1 = DrawLevelOvr1P_StoreClipRecordUvScratch(&emit[1], DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_1);
	u32 uv2 = DrawLevelOvr1P_StoreClipRecordUvScratch(&emit[2], DRAW_LEVEL_OVR1P_UV_SCRATCH_SLOT_2);
	u32 code = DrawLevelOvr1P_SelectRawPrimitiveCode(uv1, 0x36, 0x34);

	DrawLevelOvr1P_WriteClipRecordGT3(prim, emit, code, uv0, uv1, uv2);
	DrawLevelOvr1P_AddRawPrimToOt(primMem, prim, 9, otEntry);
	primMem->cursor = nextPrim;
	return 1;
}

static void DrawLevelOvr1P_StoreCurrentIrVector(s16 *out)
{
	// NOTE(aalhendi): Native reads PsyCross-backed GTE IR registers directly.
	out[0] = (s16)MFC2_S(9);
	out[1] = (s16)MFC2_S(10);
	out[2] = (s16)MFC2_S(11);
}

static void DrawLevelOvr1P_PrepareClipRecordDepthScratch(struct DrawLevelOvr1PScratchVertex *projected, s32 threshold)
{
	// NOTE(aalhendi): Retail 0x800aaad0..0x800aab00 doubles the transformed
	// IR vector with MIPS `sll 1` wrap semantics and stores sourceZ-threshold.
	projected->posScreen[0] = (s16)CTR_MipsSll(projected->pos[0], 1);
	projected->posScreen[1] = (s16)CTR_MipsSll(projected->pos[1], 1);
	projected->depth = (u16)(s16)CTR_MipsSll(projected->pos[2], 1);
	DrawLevelOvr1P_SetClipRecordSourceDelta(projected, (s16)((s32)projected->pos[2] - threshold));
}

static void DrawLevelOvr1P_ProjectClipRecordRawVertex(struct DrawLevelOvr1PScratchVertex *projected, const struct DrawLevelOvr1PClipRecordVertex *src)
{
	CTR_COPY_VEC3(projected->pos, src->pos);
	projected->flags = src->flags;
	DrawLevelOvr1P_CopyColorWord(projected->color_hi, src->color_hi);

#if defined(CTR_PS2)
	{
		const struct DrawLevelOvr1PScratchVertex *workBase = DrawLevelOvr1P_GetClipRecordWorkspace();
		const int slot = (int)(projected - workBase) & 7;
		const u32 cIdx = ((u32)(uintptr_t)src >> 2) & PS2_CLIP_VERT_POSF_MASK;
		float fvx, fvy, fvz;
		if (s_clipVertPosFTag[cIdx] == (u32)(uintptr_t)src)
		{
			fvx = s_clipVertPosF[cIdx][0];
			fvy = s_clipVertPosF[cIdx][1];
			fvz = s_clipVertPosF[cIdx][2];
		}
		else
		{
			fvx = (float)src->pos[0];
			fvy = (float)src->pos[1];
			fvz = (float)src->pos[2];
		}
		const float cx = s_clipTx + s_clipR11 * fvx + s_clipR12 * fvy + s_clipR13 * fvz;
		const float cy = s_clipTy + s_clipR21 * fvx + s_clipR22 * fvy + s_clipR23 * fvz;
		const float cz = s_clipTz + s_clipR31 * fvx + s_clipR32 * fvy + s_clipR33 * fvz;
		s32 ix = (s32)cx, iy = (s32)cy, iz = (s32)cz;
		if (ix > 0x7fff) ix = 0x7fff; else if (ix < -0x8000) ix = -0x8000;
		if (iy > 0x7fff) iy = 0x7fff; else if (iy < -0x8000) iy = -0x8000;
		if (iz > 0x7fff) iz = 0x7fff; else if (iz < -0x8000) iz = -0x8000;
		s_clipCamPos[slot][0] = cx;
		s_clipCamPos[slot][1] = cy;
		s_clipCamPos[slot][2] = cz;
		projected->pos[0] = (s16)ix;
		projected->pos[1] = (s16)iy;
		projected->pos[2] = (s16)iz;
	}
#else
	s16 ir[3];
	CTR_GteLoadS16TripletV0(&projected->pos[0]);
	// NOTE(aalhendi): Retail 0x800aa86c/0x800aa8b0/0x800aa8e8/0x800aaee4
	// uses LLV0BK for this source-vector transform.
	gte_llv0bk_b();
	DrawLevelOvr1P_StoreCurrentIrVector(ir);

	projected->pos[0] = ir[0];
	projected->pos[1] = ir[1];
	projected->pos[2] = ir[2];
#endif
}

static void DrawLevelOvr1P_PrepareClipRecordDepthScratchRange(struct DrawLevelOvr1PScratchVertex *projected, int count)
{
	s32 threshold = DrawLevelOvr1P_GetDepthClipThreshold();

	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		DrawLevelOvr1P_PrepareClipRecordDepthScratch(&projected[vertexIndex], threshold);
	}
}

static u32 DrawLevelOvr1P_GetClipRecordProjectedNearMask(const struct DrawLevelOvr1PScratchVertex *projected, int count)
{
	static const u32 bits[4] = {0x4, 0x8, 0x10, 0x20};
	u32 mask = 0;

	for (s32 bitIndex = 0; bitIndex < count; bitIndex++)
	{
		if (((projected[bitIndex].color_hi[3]) != 0))
		{
			mask |= bits[bitIndex];
		}
	}

	return mask;
}

static void DrawLevelOvr1P_ClearClipRecordProjectedNearBytes(struct DrawLevelOvr1PScratchVertex *projected, int count)
{
	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		projected[vertexIndex].color_hi[3] = 0;
	}
}

static void DrawLevelOvr1P_InterpolateClipRecordVertex(struct DrawLevelOvr1PScratchVertex *dst, const struct DrawLevelOvr1PScratchVertex *inside,
                                                       const struct DrawLevelOvr1PScratchVertex *outside)
{
	const u8 *insideUv = (const u8 *)&inside->flags;
	const u8 *outsideUv = (const u8 *)&outside->flags;
	u8 *dstUv = (u8 *)&dst->flags;
	s32 threshold = DrawLevelOvr1P_GetDepthClipThreshold();
	s32 denom = (s16)outside->depth - (s16)inside->depth;
	s32 factor = (denom != 0) ? (CTR_MipsSll(threshold - (s32)(s16)inside->depth, 16) / denom) : 0;

	// NOTE(aalhendi): Retail 0x800aab00..0x800aac00 writes only offsets
	// 0x00, 0x02, and bytes 0x06..0x0a. Offset 0x04 and source delta 0x12
	// are preseeded by 0x800aa7f8.
	dst->pos[0] = DrawLevelOvr1P_LerpS16_16(inside->posScreen[0], outside->posScreen[0], factor);
	dst->pos[1] = DrawLevelOvr1P_LerpS16_16(inside->posScreen[1], outside->posScreen[1], factor);
	dstUv[0] = DrawLevelOvr1P_LerpU8_16(insideUv[0], outsideUv[0], factor);
	dstUv[1] = DrawLevelOvr1P_LerpU8_16(insideUv[1], outsideUv[1], factor);

	for (s32 colorChannel = 0; colorChannel < 3; colorChannel++)
	{
		dst->color_hi[colorChannel] = DrawLevelOvr1P_LerpU8_16(inside->color_hi[colorChannel], outside->color_hi[colorChannel], factor);
	}
#if defined(CTR_PS2)
	{
		const struct DrawLevelOvr1PScratchVertex *workBase = DrawLevelOvr1P_GetClipRecordWorkspace();
		const int dSlot = (int)(dst - workBase) & 7;
		const int inSlot = (int)(inside - workBase) & 7;
		const int outSlot = (int)(outside - workBase) & 7;
		const float halfThresh = (float)threshold * 0.5f;
		const float inZ = s_clipCamPos[inSlot][2];
		const float outZ = s_clipCamPos[outSlot][2];
		const float fDenom = outZ - inZ;
		float ft = (fDenom != 0.0f) ? ((halfThresh - inZ) / fDenom) : 0.0f;
		if (ft < 0.0f) ft = 0.0f;
		else if (ft > 1.0f) ft = 1.0f;
		s_clipCamPos[dSlot][0] = s_clipCamPos[inSlot][0] + (s_clipCamPos[outSlot][0] - s_clipCamPos[inSlot][0]) * ft;
		s_clipCamPos[dSlot][1] = s_clipCamPos[inSlot][1] + (s_clipCamPos[outSlot][1] - s_clipCamPos[inSlot][1]) * ft;
		s_clipCamPos[dSlot][2] = inZ + (outZ - inZ) * ft;
	}
#endif
}

static u32 DrawLevelOvr1P_GetClipRecordJumpAddress(int count, u32 nearMask)
{
	u32 tableOffset = count == 4 ? DRAW_LEVEL_OVR1P_GT4_CLIP_RECORD_JUMP_TABLE_OFFSET : DRAW_LEVEL_OVR1P_GT3_CLIP_RECORD_JUMP_TABLE_OFFSET;

	return *CTR_SCRATCHPAD_PTR(u32, tableOffset + (int)nearMask);
}

static int DrawLevelOvr1P_EmitClipRecordTableTri(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, const struct DrawLevelOvr1PScratchVertex *work,
                                                 const struct DrawLevelOvr1PClipRecord *record, int a, int b, int c)
{
	int indices[3] = {a, b, c};

	return DrawLevelOvr1P_EmitClipRecordGT3(pb, primMem, otEntry, work, indices, record);
}

static int DrawLevelOvr1P_EmitClipRecordTableQuad(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, const struct DrawLevelOvr1PScratchVertex *work,
                                                  const struct DrawLevelOvr1PClipRecord *record, int a, int b, int c, int d)
{
	int indices[4] = {a, b, c, d};

	return DrawLevelOvr1P_EmitClipRecordGT4(pb, primMem, otEntry, work, indices, record);
}

static int DrawLevelOvr1P_DispatchGT3ClipRecordLabel(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, struct DrawLevelOvr1PScratchVertex *work,
                                                     const struct DrawLevelOvr1PClipRecord *record, u32 handlerAddress)
{
	// NOTE(aalhendi): Retail 0x800aa96c..0x800aaad0 jump labels branch back to
	// 0x800aa848 after advancing the clipped-record cursor by 0x30.
	// Work records live at retail scratch 0x1b4/0x1c8/0x1dc/0x204/0x218.
	switch (handlerAddress)
	{
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_NONE:
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 0, 1, 2);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_V0:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[0]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[0]);
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 1, 2, 4, 5);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_V1:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[2], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[0], &work[1]);
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 2, 0, 4, 5);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_V0_V1:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[2], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[0]);
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 2, 5, 4);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[0], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[2]);
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 0, 1, 4, 5);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_V0_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[0]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[2]);
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 1, 5, 4);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_V1_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[0], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[0], &work[1]);
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 0, 5, 4);
	case OVR226_RETAIL_LABEL_GT3_CLIP_NEAR_ALL:
		return 1;
	default:
		return 1;
	}
}

static int DrawLevelOvr1P_EmitClipRecordGT3Table(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry,
                                                 const struct DrawLevelOvr1PScratchVertex *projected, const struct DrawLevelOvr1PClipRecord *record)
{
	struct DrawLevelOvr1PScratchVertex *work = DrawLevelOvr1P_GetClipRecordWorkspace();

	if (work != projected)
	{
		work[0] = projected[0];
		work[1] = projected[1];
		work[2] = projected[2];
	}

	// NOTE(aalhendi): Retail 0x800aa934..0x800aa968 reads the projected
	// scratch near bytes to select the GT3 table, then clears those bytes.
	u32 nearMask = DrawLevelOvr1P_GetClipRecordProjectedNearMask(work, 3);
	DrawLevelOvr1P_ClearClipRecordProjectedNearBytes(work, 3);
	u32 handlerAddress = DrawLevelOvr1P_GetClipRecordJumpAddress(3, nearMask);

	return DrawLevelOvr1P_DispatchGT3ClipRecordLabel(pb, primMem, otEntry, work, record, handlerAddress);
}

static int DrawLevelOvr1P_DispatchGT4ClipRecordLabel(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry, struct DrawLevelOvr1PScratchVertex *work,
                                                     const struct DrawLevelOvr1PClipRecord *record, u32 handlerAddress)
{
	// NOTE(aalhendi): Retail 0x800aaf70..0x800ab3d4 jump labels branch back to
	// 0x800aa848 after advancing the clipped-record cursor by 0x3c.
	//  Work records live at retail scratch 0x1b4..0x22c.
	switch (handlerAddress)
	{
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_NONE:
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 0, 1, 2, 3);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[0]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[0]);
		if (!DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 3, 2, 1))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 1, 2, 4, 5);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V1:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[3], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[0], &work[1]);
		if (!DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 3, 2, 4, 5))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 2, 0, 5, 6);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0_V1:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[3], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[2], &work[0]);
		if (!DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 3, 2, 4, 5))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 2, 6, 5);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[0], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[3], &work[2]);
		if (!DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 0, 1, 4, 5))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 1, 3, 5, 6);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[0]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[3], &work[2]);
		if (!DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 1, 5, 4))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 1, 3, 5, 6);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V1_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[0], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[0], &work[1]);
		if (!DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 0, 5, 4))
		{
			return 0;
		}
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[3], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[3], &work[1]);
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 3, 5, 4);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0_V1_V2:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[3], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[3], &work[2]);
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 3, 5, 4);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[2], &work[3]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[3]);
		if (!DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 0, 1, 2))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 2, 1, 4, 5);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[0]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[0]);
		if (!DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 1, 2, 4, 5))
		{
			return 0;
		}
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[3]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[3]);
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 1, 2, 4, 5);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V1_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[2], &work[3]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[0], &work[1]);
		if (!DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 2, 5, 4))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 2, 0, 5, 6);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0_V1_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[2], &work[3]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[2], &work[1]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[2], &work[0]);
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 4, 2, 5, 6);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V2_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[0], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[1], &work[3]);
		if (!DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 0, 1, 4, 5))
		{
			return 0;
		}
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 1, 6, 5);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V0_V2_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[1], &work[0]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[1], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[6], &work[1], &work[3]);
		return DrawLevelOvr1P_EmitClipRecordTableQuad(pb, primMem, otEntry, work, record, 4, 1, 5, 6);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_V1_V2_V3:
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[4], &work[0], &work[2]);
		DrawLevelOvr1P_InterpolateClipRecordVertex(&work[5], &work[0], &work[1]);
		return DrawLevelOvr1P_EmitClipRecordTableTri(pb, primMem, otEntry, work, record, 0, 5, 4);
	case OVR226_RETAIL_LABEL_GT4_CLIP_NEAR_ALL:
		return DrawLevelOvr1P_EmptyGT4ClipRecordLabel();
	default:
		return 1;
	}
}

static int DrawLevelOvr1P_EmitClipRecordGT4Table(struct PushBuffer *pb, struct PrimMem *primMem, u32 *otEntry,
                                                 const struct DrawLevelOvr1PScratchVertex *projected, const struct DrawLevelOvr1PClipRecord *record)
{
	struct DrawLevelOvr1PScratchVertex *work = DrawLevelOvr1P_GetClipRecordWorkspace();

	if (work != projected)
	{
		work[0] = projected[0];
		work[1] = projected[1];
		work[2] = projected[2];
		work[3] = projected[3];
	}

	// NOTE(aalhendi): Retail 0x800aaf28..0x800aaf6c mirrors the GT3 path for
	// GT4 records, including the table-select clear of the source near bytes.
	u32 nearMask = DrawLevelOvr1P_GetClipRecordProjectedNearMask(work, 4);
	DrawLevelOvr1P_ClearClipRecordProjectedNearBytes(work, 4);
	u32 handlerAddress = DrawLevelOvr1P_GetClipRecordJumpAddress(4, nearMask);

	return DrawLevelOvr1P_DispatchGT4ClipRecordLabel(pb, primMem, otEntry, work, record, handlerAddress);
}

static int DrawLevelOvr1P_ProjectFourthClipRecordAndDispatchGT4(struct PushBuffer *pb, struct PrimMem *primMem, struct DrawLevelOvr1PScratchVertex *projected,
                                                                const struct DrawLevelOvr1PClipRecord *record)
{
	u32 *otEntry = (u32 *)(u32)record->otEntry;

	DrawLevelOvr1P_ProjectClipRecordRawVertex(&projected[3], &record->vertex[3]);
	DrawLevelOvr1P_PrepareClipRecordDepthScratchRange(projected, 4);

	// NOTE(aalhendi): Retail 0x800aaf28..0x800aaf6c dispatches through scratch
	// 0x260; native keeps the handler bodies as C cases keyed by the copied
	// retail addresses.
	return DrawLevelOvr1P_EmitClipRecordGT4Table(pb, primMem, otEntry, projected, record);
}

static int DrawLevelOvr1P_HasClipRecordConsumerPrimReserve(const struct PrimMem *primMem);

static int DrawLevelOvr1P_ProjectFirstThreeClipRecordsAndDispatch(struct PushBuffer *pb, struct PrimMem *primMem, const struct DrawLevelOvr1PClipRecord *record)
{
	struct DrawLevelOvr1PScratchVertex *projected = DrawLevelOvr1P_GetClipRecordWorkspace();
	u32 header = record->header;

	// NOTE(aalhendi): Retail 0x800aa848 preflights primMem->end against
	// curr+0xd68 before each clipped record.
	if (!DrawLevelOvr1P_HasClipRecordConsumerPrimReserve(primMem))
	{
		return 0;
	}

	DrawLevelOvr1P_SetClipRecordPageScratch(record);

	for (s32 vertexIndex = 0; vertexIndex < 3; vertexIndex++)
	{
		DrawLevelOvr1P_ProjectClipRecordRawVertex(&projected[vertexIndex], &record->vertex[vertexIndex]);
	}

	// NOTE(aalhendi): Retail delay-slot stores the clipped-record header at
	// scratch 0x7c before selecting the GT3/GT4 consumer path.
	DrawLevelOvr1P_Scratch()->drawOrderOrHeader = header;

	if ((header & 1) != 0)
	{
		return DrawLevelOvr1P_ProjectFourthClipRecordAndDispatchGT4(pb, primMem, projected, record);
	}

	DrawLevelOvr1P_PrepareClipRecordDepthScratchRange(projected, 3);
	// NOTE(aalhendi): Retail 0x800aa934..0x800aa968 dispatches through scratch
	// 0x240; native keeps the handler bodies as C cases keyed by copied addresses.
	return DrawLevelOvr1P_EmitClipRecordGT3Table(pb, primMem, (u32 *)(u32)record->otEntry, projected, record);
}

static int DrawLevelOvr1P_TerminalPreamble(struct PushBuffer *pb, const u8 *cursor, const u8 *end)
{
	s16 threshold = (s16)(((u32)pb->distanceToScreen_PREV >> 1) + 1);

	// NOTE(aalhendi): Retail saves the terminal call return address at scratch
	// 0x2a0 before the empty-queue branch. Native models the scratch side
	// effect with the retail return PC; the host ABI owns the real return.
	*DrawLevelOvr1P_TerminalReturnPcScratch() = DRAW_LEVEL_OVR_RETAIL_LABEL_TERMINAL_RETURN;

	if (cursor == end)
	{
		return 0;
	}

	for (s32 controlWordIndex = 0; controlWordIndex < 8; controlWordIndex++)
	{
		CTC2(CTR_ReadU32At(&pb->matrix_ViewProj, controlWordIndex * 4), 8 + controlWordIndex);
	}

	CTC2((u32)(s32)pb->rect.w << 15, 24);
	CTC2((u32)(s32)pb->rect.h << 15, 25);
	CTC2((u32)pb->distanceToScreen_PREV, 26);
#if defined(CTR_PS2)
	{
		const float inv4096 = 1.0f / 4096.0f;
		s_clipR11 = (float)pb->matrix_ViewProj.m[0][0] * inv4096;
		s_clipR12 = (float)pb->matrix_ViewProj.m[0][1] * inv4096;
		s_clipR13 = (float)pb->matrix_ViewProj.m[0][2] * inv4096;
		s_clipR21 = (float)pb->matrix_ViewProj.m[1][0] * inv4096;
		s_clipR22 = (float)pb->matrix_ViewProj.m[1][1] * inv4096;
		s_clipR23 = (float)pb->matrix_ViewProj.m[1][2] * inv4096;
		s_clipR31 = (float)pb->matrix_ViewProj.m[2][0] * inv4096;
		s_clipR32 = (float)pb->matrix_ViewProj.m[2][1] * inv4096;
		s_clipR33 = (float)pb->matrix_ViewProj.m[2][2] * inv4096;
		s_clipTx = (float)pb->matrix_ViewProj.t[0];
		s_clipTy = (float)pb->matrix_ViewProj.t[1];
		s_clipTz = (float)pb->matrix_ViewProj.t[2];
		s_clipH16 = (float)(s32)(u16)pb->distanceToScreen_PREV * 16.0f;
		s_clipOfx16 = (float)((s32)pb->rect.w << 15) * inv4096;
		s_clipOfy16 = (float)((s32)pb->rect.h << 15) * inv4096;
	}
#endif

	// NOTE(aalhendi): Retail 0x800aa7f8 mirrors the clip threshold into the
	// temporary vertices used by the 0x800aab00 interpolation helper.
	for (s32 vertexIndex = 0; vertexIndex < 3; vertexIndex++)
	{
		struct DrawLevelOvr1PScratchVertex *vertex = DrawLevelOvr1P_TerminalClipVertex(vertexIndex);

		vertex->pos[2] = threshold;
		vertex->clipNear = 0;
	}
	DrawLevelOvr1P_Scratch()->clipWindowPacked = CTR_ReadU32At(&pb->rect, 4);

	CTC2(0x1000, 0);
	CTC2(0, 1);
	CTC2(0x1000, 2);
	CTC2(0, 3);
	CTC2(0x1000, 4);
	CTC2(0, 5);
	CTC2(0, 6);
	CTC2(0, 7);

	return 1;
}

static int DrawLevelOvr1P_HasClipRecordConsumerPrimReserve(const struct PrimMem *primMem)
{
	return (u8 *)primMem->cursor + DRAW_LEVEL_OVR1P_CLIP_RECORD_PRIM_RESERVE + sDrawLevelOvr1P_PrimReserveBias <= (u8 *)primMem->end;
}

static int DrawLevelOvr1P_HasBucketPrimReserve(const struct PrimMem *primMem, u32 reserve)
{
	u8 *curr = primMem->cursor;
	u8 *end = primMem->end;

	return curr <= end && (u32)(reserve + sDrawLevelOvr1P_PrimReserveBias) <= (u32)(end - curr);
}

void DrawLevelOvr1P_SetPrimReserveBias(u32 bias)
{
	sDrawLevelOvr1P_PrimReserveBias = bias;
}

void DrawLevelOvr1P_SetListHandlersSeedRenderedCursor(int enabled)
{
	sDrawLevelOvr1P_ListHandlersSeedRenderedCursor = enabled;
}

int DrawLevelOvr1P_ConsumeClipRecords(struct PushBuffer *pb, struct PrimMem *primMem)
{
	u8 *start = DrawLevelOvr1P_GetClipRecordStart();
	u8 *cursor = start;
	u8 *end = DrawLevelOvr1P_GetClipRecordCursor();
	u8 *bufferEnd = DrawLevelOvr1P_GetClipRecordEnd();

	if (start == NULL || end == NULL || bufferEnd == NULL)
	{
		return 1;
	}

	if (end < start || end > bufferEnd)
	{
		DrawLevelOvr1P_SetClipRecordCursor(start);
		return 1;
	}

	if (!DrawLevelOvr1P_TerminalPreamble(pb, cursor, end))
	{
		return 1;
	}

	while (cursor < end)
	{
		struct DrawLevelOvr1PClipRecord *record = (struct DrawLevelOvr1PClipRecord *)cursor;
		int count = (record->header & 1) != 0 ? 4 : 3;
		u32 recordSize = DrawLevelOvr1P_GetClipRecordSize(count);

		if (recordSize > (u32)(end - cursor))
		{
			break;
		}

		if (!DrawLevelOvr1P_ProjectFirstThreeClipRecordsAndDispatch(pb, primMem, record))
		{
			return 0;
		}

		cursor += recordSize;
	}

	DrawLevelOvr1P_SetClipRecordCursor(start);
	return 1;
}
