static void DrawLevelOvr1P_ProjectFullDynamicLowFourth(struct LevVertex *vertices, const struct QuadBlock *block, struct DrawLevelOvr1PScratchVertex *projected)
{
	struct LevVertex *vertex = &vertices[block->index[3]];
	u32 depth;

	DrawLevelOvr1P_CopySourceVertex(&projected[3], vertex);

#if defined(CTR_PS2)
	{
		u32 sub;
		GTE_ProjectPointFast_PS2((float)vertex->pos.x, (float)vertex->pos.y, (float)vertex->pos.z,
		                         &projected[3].posScreen[0], &sub, &depth);
		DLSubpix_StoreDirect(&projected[3].posScreen[0], sub);
	}
#else
	CTR_GteLoadSVec3V0(&vertex->pos);
	gte_rtps();
	CTR_GteStoreSXY(&projected[3].posScreen[0]);
	gte_stsz(&depth);
#endif
	DrawLevelOvr1P_StoreProjectedDepthWord(&projected[3], depth);
}

static void DrawLevelOvr1P_ProjectFullDynamicLowQuad(struct LevVertex *vertices, const struct QuadBlock *block, struct DrawLevelOvr1PScratchVertex *projected)
{
	DrawLevelOvr1P_SetGridFaceSlot(projected, 0);
	DrawLevelOvr1P_ProjectVertexTripleFullDepth(vertices, block, projected, 0, 1, 2);
	DrawLevelOvr1P_ProjectFullDynamicLowFourth(vertices, block, projected);
	DrawLevelOvr1P_SetActiveDrawOrderLow(block);
}

static void DrawLevelOvr1P_SeedEntryScratchPointers(struct DrawLevelOvr1PRenderList *renderList, struct PushBuffer *pb)
{
	DrawLevelOvr1P_Scratch()->entry.clip.clipCursorPtr32 = (u32)PtrClipBuffer[0];
	DrawLevelOvr1P_Scratch()->pushBufferPtr32[0] = (u32)pb;
	DrawLevelOvr1P_Scratch()->renderListPtr32 = (u32)renderList;
}

void DrawLevelOvr1P_ClearProjectedScratch(void)
{
	u32 *projectedScratch = CTR_SCRATCHPAD_PTR(u32, DRAW_LEVEL_OVR1P_PROJECTED_FRAME0_OFFSET);

	// NOTE(aalhendi): Retail 0x800a0dc4 clears through scratch word 0x3d8.
	for (int offset = 0; offset < 0x228; offset += (int)sizeof(u32))
	{
		projectedScratch[offset / (int)sizeof(u32)] = 0;
	}
}

static void DrawLevelOvr1P_CopyProjectedSource(struct LevVertex *vertex, struct DrawLevelOvr1PScratchVertex *projected,
                                               enum DrawLevelOvr1PProjectedSource source, int copyColorHi)
{
	switch (source)
	{
	case DRAW_LEVEL_OVR1P_PROJECTED_SOURCE_POS_FLAGS:
		DrawLevelOvr1P_CopySourcePosFlags(projected, vertex);
		break;
	case DRAW_LEVEL_OVR1P_PROJECTED_SOURCE_WATER_COLOR_LO_FLAGS:
		CTR_COPY_VEC3(projected->pos, CTR_VECTOR_DATA(&vertex->pos));
		projected->flags = (u16)vertex->color_lo[0] | ((u16)vertex->color_lo[1] << 8);
		break;
	}

	if (copyColorHi)
	{
		DrawLevelOvr1P_CopyColorWord(projected->color_hi, vertex->color_hi);
	}
}

static int DrawLevelOvr1P_ProjectListVertexTriple(struct LevVertex *vertices, const struct QuadBlock *block, struct DrawLevelOvr1PScratchVertex *projected,
                                                  int index0, int index1, int index2, enum DrawLevelOvr1PProjectedSource source)
{
	struct LevVertex *vertex0 = &vertices[block->index[index0]];
	struct LevVertex *vertex1 = &vertices[block->index[index1]];
	struct LevVertex *vertex2 = &vertices[block->index[index2]];
	u32 depth0;
	u32 depth1;
	u32 depth2;
	s32 gteFlag;

#if defined(CTR_PS2)
	{
		u32 sub0, sub1, sub2;
		gteFlag = (s32)GTE_ProjectTripleFast_PS2(&vertex0->pos.x, &vertex1->pos.x, &vertex2->pos.x,
		                                         &projected[index0].posScreen[0], &projected[index1].posScreen[0], &projected[index2].posScreen[0],
		                                         &sub0, &sub1, &sub2, &depth0, &depth1, &depth2);
		DrawLevelOvr1P_CopyColorWord(projected[index0].color_hi, vertex0->color_hi);
		DrawLevelOvr1P_CopyColorWord(projected[index1].color_hi, vertex1->color_hi);
		DrawLevelOvr1P_CopyColorWord(projected[index2].color_hi, vertex2->color_hi);
		DrawLevelOvr1P_StoreProjectedDepthWord(&projected[index0], depth0);
		if (((u32)gteFlag & DRAW_LEVEL_OVR1P_GTE_RTPT_OVERFLOW) != 0)
		{
			return 1;
		}
		DLSubpix_StoreDirect(&projected[index0].posScreen[0], sub0);
		DLSubpix_StoreDirect(&projected[index1].posScreen[0], sub1);
		DLSubpix_StoreDirect(&projected[index2].posScreen[0], sub2);
	}
#else
	CTR_GteLoadSVec3V3(&vertex0->pos, &vertex1->pos, &vertex2->pos);
	gte_rtpt();

	DrawLevelOvr1P_CopyColorWord(projected[index0].color_hi, vertex0->color_hi);
	DrawLevelOvr1P_CopyColorWord(projected[index1].color_hi, vertex1->color_hi);
	DrawLevelOvr1P_CopyColorWord(projected[index2].color_hi, vertex2->color_hi);
	CTR_GteStoreSXY0(&projected[index0].posScreen[0]);
	gte_stflg(&gteFlag);
	depth0 = MFC2(17);
	DrawLevelOvr1P_StoreProjectedDepthWord(&projected[index0], depth0);
	if (((u32)gteFlag & DRAW_LEVEL_OVR1P_GTE_RTPT_OVERFLOW) != 0)
	{
		return 1;
	}

	CTR_GteStoreSXY1(&projected[index1].posScreen[0]);
	depth1 = MFC2(18);
	CTR_GteStoreSXY2(&projected[index2].posScreen[0]);
	depth2 = MFC2(19);
#endif
	DrawLevelOvr1P_CopyProjectedSource(vertex0, &projected[index0], source, 0);
	DrawLevelOvr1P_CopyProjectedSource(vertex1, &projected[index1], source, 0);
	DrawLevelOvr1P_CopyProjectedSource(vertex2, &projected[index2], source, 0);
	DrawLevelOvr1P_StoreProjectedDepthWord(&projected[index1], depth1);
	DrawLevelOvr1P_StoreProjectedDepthWord(&projected[index2], depth2);

	return 0;
}

static void DrawLevelOvr1P_SetGridSlotMode(const struct DrawLevelOvr1PScratchVertex *projected, enum DrawLevelOvr1PGridSlotMode slotMode)
{
	switch (slotMode)
	{
	case DRAW_LEVEL_OVR1P_GRID_SLOT_NONE:
		break;
	case DRAW_LEVEL_OVR1P_GRID_SLOT_FACE:
		DrawLevelOvr1P_SetGridFaceSlot(projected, 0);
		break;
	case DRAW_LEVEL_OVR1P_GRID_SLOT_WORD:
		DrawLevelOvr1P_SetGridFaceSlotWord(projected, 0);
		break;
	}
}

static int DrawLevelOvr1P_ProjectListGrid(struct LevVertex *vertices, const struct QuadBlock *block, struct DrawLevelOvr1PScratchVertex *projected,
                                          enum DrawLevelOvr1PProjectedSource source, enum DrawLevelOvr1PGridSlotMode slotMode)
{
	DrawLevelOvr1P_SetGridSlotMode(projected, slotMode);

	if (DrawLevelOvr1P_ProjectListVertexTriple(vertices, block, projected, 0, 1, 2, source))
	{
		return 1;
	}

	if (DrawLevelOvr1P_ProjectListVertexTriple(vertices, block, projected, 3, 4, 5, source))
	{
		return 1;
	}

	DrawLevelOvr1P_SetActiveDrawOrderLow(block);
	return DrawLevelOvr1P_ProjectListVertexTriple(vertices, block, projected, 6, 7, 8, source);
}

static void DrawLevelOvr1P_ProjectRenderedVertexTriple(struct LevVertex *vertices, const struct QuadBlock *block, struct DrawLevelOvr1PScratchVertex *projected,
                                                       int index0, int index1, int index2, enum DrawLevelOvr1PProjectedSource source)
{
	struct LevVertex *vertex0 = &vertices[block->index[index0]];
	struct LevVertex *vertex1 = &vertices[block->index[index1]];
	struct LevVertex *vertex2 = &vertices[block->index[index2]];
	u32 depth0;
	u32 depth1;
	u32 depth2;

	DrawLevelOvr1P_CopyProjectedSource(vertex0, &projected[index0], source, 1);
	DrawLevelOvr1P_CopyProjectedSource(vertex1, &projected[index1], source, 1);
	DrawLevelOvr1P_CopyProjectedSource(vertex2, &projected[index2], source, 1);

#if defined(CTR_PS2)
	{
		u32 sub0, sub1, sub2;
		GTE_ProjectTripleFast_PS2(&vertex0->pos.x, &vertex1->pos.x, &vertex2->pos.x,
		                          &projected[index0].posScreen[0], &projected[index1].posScreen[0], &projected[index2].posScreen[0],
		                          &sub0, &sub1, &sub2, &depth0, &depth1, &depth2);
		DLSubpix_StoreDirect(&projected[index0].posScreen[0], sub0);
		DLSubpix_StoreDirect(&projected[index1].posScreen[0], sub1);
		DLSubpix_StoreDirect(&projected[index2].posScreen[0], sub2);
	}
#else
	CTR_GteLoadSVec3V3(&vertex0->pos, &vertex1->pos, &vertex2->pos);
	gte_rtpt();
	CTR_GteStoreSXY3(&projected[index0].posScreen[0], &projected[index1].posScreen[0], &projected[index2].posScreen[0]);
	gte_stsz3(&depth0, &depth1, &depth2);
#endif

	DrawLevelOvr1P_SetProjectedDepth(&projected[index0], depth0, DRAW_LEVEL_OVR1P_CLIP_BYTES_RENDERED);
	DrawLevelOvr1P_SetProjectedDepth(&projected[index1], depth1, DRAW_LEVEL_OVR1P_CLIP_BYTES_RENDERED);
	DrawLevelOvr1P_SetProjectedDepth(&projected[index2], depth2, DRAW_LEVEL_OVR1P_CLIP_BYTES_RENDERED);
}

static void DrawLevelOvr1P_ProjectRenderedGrid(struct LevVertex *vertices, const struct QuadBlock *block, struct DrawLevelOvr1PScratchVertex *projected,
                                               enum DrawLevelOvr1PProjectedSource source, enum DrawLevelOvr1PGridSlotMode slotMode)
{
	DrawLevelOvr1P_SetGridSlotMode(projected, slotMode);
	DrawLevelOvr1P_ProjectRenderedVertexTriple(vertices, block, projected, 0, 1, 2, source);
	DrawLevelOvr1P_ProjectRenderedVertexTriple(vertices, block, projected, 3, 4, 5, source);
	DrawLevelOvr1P_SetActiveDrawOrderLow(block);
	DrawLevelOvr1P_ProjectRenderedVertexTriple(vertices, block, projected, 6, 7, 8, source);
}

static u32 DrawLevelOvr1P_GetProjectedColorWord(const struct DrawLevelOvr1PScratchVertex *projected);

static u32 DrawLevelOvr1P_ApplyWaterColorFade(u32 color, s16 x, s16 z)
{
	const s16 *center = CTR_VECTOR_DATA(&(DrawLevelOvr1P_Scratch()->projectedCenter));
	s32 deltaX = (s32)x - center[0];
	s32 deltaZ = (s32)z - center[2];

	if (deltaX < 0)
	{
		deltaX = -deltaX;
	}

	if (deltaZ < 0)
	{
		deltaZ = -deltaZ;
	}

	s32 major = deltaX;
	s32 minor = deltaZ;
	if (deltaX < deltaZ)
	{
		major = deltaZ;
		minor = deltaX;
	}

	s32 falloff = major + (minor >> 2) - 0x1000;
	if (falloff >= 0)
	{
		return 0;
	}

	s32 factor = (s32)((u32)falloff << 2) + 0x1000;
	// NOTE(aalhendi): Retail water-list and water-rendered paths both fade
	// vertex colors with DPCS using the same distance falloff.
	MTC2(color, 6);
	if (factor < 0)
	{
		return color;
	}

	MTC2(factor, 8);
	gte_dpcs();
	return MFC2(22);
}

static void DrawLevelOvr1P_ApplyWaterColorFades(struct DrawLevelOvr1PScratchVertex *projected)
{
	for (s32 waterVertexIndex = 0; waterVertexIndex < 9; waterVertexIndex++)
	{
		CTR_WriteU32LE(projected[waterVertexIndex].color_hi,
		               DrawLevelOvr1P_ApplyWaterColorFade(DrawLevelOvr1P_GetProjectedColorWord(&projected[waterVertexIndex]),
		                                                  projected[waterVertexIndex].pos[0], projected[waterVertexIndex].pos[2]));
	}
}

static inline int DrawLevelOvr1P_NclipProjected(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	const struct DrawLevelOvr1PScratchVertex *vertex0 = &projected[indices[0]];
	const struct DrawLevelOvr1PScratchVertex *vertex1 = &projected[indices[1]];
	const struct DrawLevelOvr1PScratchVertex *vertex2 = &projected[indices[2]];
#if defined(CTR_PS2)
	const u32 i0 = DLSubpix_Idx(&vertex0->posScreen[0]);
	const u32 i1 = DLSubpix_Idx(&vertex1->posScreen[0]);
	const u32 i2 = DLSubpix_Idx(&vertex2->posScreen[0]);
	if ((s_dlScratchSubpixValid[i0] & s_dlScratchSubpixValid[i1] & s_dlScratchSubpixValid[i2]) != 0)
	{
		const u32 p0 = s_dlScratchSubpixXY[i0];
		const u32 p1 = s_dlScratchSubpixXY[i1];
		const u32 p2 = s_dlScratchSubpixXY[i2];
		const float x0 = (float)(s16)p0, y0 = (float)(s16)(p0 >> 16);
		const float x1 = (float)(s16)p1, y1 = (float)(s16)(p1 >> 16);
		const float x2 = (float)(s16)p2, y2 = (float)(s16)(p2 >> 16);
		const float cross = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
		return (cross > 0.0f) ? 1 : ((cross < 0.0f) ? -1 : 0);
	}
	{
		const s32 sx0 = vertex0->posScreen[0];
		const s32 sy0 = vertex0->posScreen[1];
		const s32 sx1 = vertex1->posScreen[0];
		const s32 sy1 = vertex1->posScreen[1];
		const s32 sx2 = vertex2->posScreen[0];
		const s32 sy2 = vertex2->posScreen[1];

		return sx0 * (sy1 - sy2) + sx1 * (sy2 - sy0) + sx2 * (sy0 - sy1);
	}
#else
	u32 sxy2;
	s32 nclip;

	u32 sxy0 = (u16)vertex0->posScreen[0] | ((u32)(u16)vertex0->posScreen[1] << 16);
	u32 sxy1 = (u16)vertex1->posScreen[0] | ((u32)(u16)vertex1->posScreen[1] << 16);
	sxy2 = (u16)vertex2->posScreen[0] | ((u32)(u16)vertex2->posScreen[1] << 16);

	// NOTE(aalhendi): Retail helper paths use GTE NCLIP/MAC0 for this sign
	// fold; using the GTE also avoids host signed-overflow behavior here.
	MTC2(sxy0, 12);
	MTC2(sxy1, 13);
	MTC2(sxy2, 14);
	gte_nclip();
	gte_stopz(&nclip);

	return nclip;
#endif
}

static u32 DrawLevelOvr1P_PackProjectedSxy(const struct DrawLevelOvr1PScratchVertex *projected)
{
	return CTR_PackS16Pair(projected->posScreen[0], projected->posScreen[1]);
}

static inline int DrawLevelOvr1P_IsProjectedPolyOffscreenPacked(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int count)
{
	u32 packedWindow = DrawLevelOvr1P_Scratch()->clipWindowPacked;
	u32 s0 = DrawLevelOvr1P_PackProjectedSxy(&projected[indices[0]]);
	u32 s1 = DrawLevelOvr1P_PackProjectedSxy(&projected[indices[1]]);
	u32 s2 = DrawLevelOvr1P_PackProjectedSxy(&projected[indices[2]]);
	u32 packedAnd = s0 & s1 & s2;
	u32 packedSubOr = (s0 - packedWindow) | (s1 - packedWindow) | (s2 - packedWindow);

	if (count == 4)
	{
		u32 s3 = DrawLevelOvr1P_PackProjectedSxy(&projected[indices[3]]);
		packedAnd &= s3;
		packedSubOr |= (s3 - packedWindow);
	}

	// NOTE(aalhendi): Retail uses packed SXY sign bits to reject polys that are
	// wholly left/right/top/bottom of the pushbuffer rectangle.
	u32 packedReject = ~packedSubOr | packedAnd;
	return ((s32)packedReject < 0) || ((s32)(packedReject << 16) < 0);
}

static int DrawLevelOvr1P_IsProjectedFaceOffscreen(struct PushBuffer *pb, const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	(void)pb;

	return DrawLevelOvr1P_IsProjectedPolyOffscreenPacked(projected, indices, 4);
}

static int DrawLevelOvr1P_IsProjectedTriOffscreen(struct PushBuffer *pb, const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	(void)pb;

	return DrawLevelOvr1P_IsProjectedPolyOffscreenPacked(projected, indices, 3);
}

static int DrawLevelOvr1P_IsProjectedFaceFullyNear(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	return projected[indices[0]].clipHalfNear && projected[indices[1]].clipHalfNear && projected[indices[2]].clipHalfNear && projected[indices[3]].clipHalfNear;
}

static inline u32 DrawLevelOvr1P_GetProjectedNearMaskAtScratchOffset(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, u32 scratchOffset)
{
	u32 threshold = *CTR_SCRATCHPAD_PTR(u32, scratchOffset);
	u32 mask = 0;

	if (DrawLevelOvr1P_MipsSubuSignBit(projected[indices[0]].depth, threshold)) mask |= 0x4u;
	if (DrawLevelOvr1P_MipsSubuSignBit(projected[indices[1]].depth, threshold)) mask |= 0x8u;
	if (DrawLevelOvr1P_MipsSubuSignBit(projected[indices[2]].depth, threshold)) mask |= 0x10u;
	if (DrawLevelOvr1P_MipsSubuSignBit(projected[indices[3]].depth, threshold)) mask |= 0x20u;

	return mask;
}

static u32 DrawLevelOvr1P_GetProjectedNearMask(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	return DrawLevelOvr1P_GetProjectedNearMaskAtScratchOffset(projected, indices, 0x24);
}

static u32 DrawLevelOvr1P_GetProjectedRecursiveNearMask(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	// NOTE(aalhendi): Retail helper recursion switches from the top-level
	// 0x24 threshold to scratch 0x28 before selecting the next child handler.
	return DrawLevelOvr1P_GetProjectedNearMaskAtScratchOffset(projected, indices, 0x28);
}

static u32 DrawLevelOvr1P_GetProjectedWaterNearMask(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	// NOTE(aalhendi): Retail water shared bodies test s8 against scratch 0x1b4;
	// recursive frames use scratch 0x28 before selecting the next child.
	if (projected == DrawLevelOvr1P_GetScratchVertices())
	{
		return DrawLevelOvr1P_GetProjectedNearMask(projected, indices);
	}

	return DrawLevelOvr1P_GetProjectedRecursiveNearMask(projected, indices);
}

static void DrawLevelOvr1P_StoreProjectedDepthWord(struct DrawLevelOvr1PScratchVertex *projected, u32 depth)
{
	projected->depth = (u16)depth;
	projected->clipNear = (u8)(depth >> 16);
	projected->clipHalfNear = (u8)(depth >> 24);
}

static void DrawLevelOvr1P_BuildSubdivideMidpoint(struct DrawLevelOvr1PScratchVertex *dstA, struct DrawLevelOvr1PScratchVertex *dstB,
                                                  struct DrawLevelOvr1PScratchVertex *dstMid, const struct DrawLevelOvr1PScratchVertex *srcA,
                                                  const struct DrawLevelOvr1PScratchVertex *srcB, int writeClipBytes)
{
	const u8 *srcAUv = (const u8 *)&srcA->flags;
	const u8 *srcBUv = (const u8 *)&srcB->flags;
	u8 *dstAUv = (u8 *)&dstA->flags;
	u8 *dstMidUv = (u8 *)&dstMid->flags;
	u32 depth;

	dstA->pos[0] = srcA->pos[0];
	dstA->pos[1] = srcA->pos[1];
	dstA->pos[2] = srcA->pos[2];
	dstA->color_hi[0] = srcA->color_hi[0];
	dstA->color_hi[1] = srcA->color_hi[1];
	dstA->color_hi[2] = srcA->color_hi[2];
	dstAUv[0] = srcAUv[0];
	dstAUv[1] = srcAUv[1];

	if (dstB != NULL)
	{
		u8 *dstBUv = (u8 *)&dstB->flags;
		dstB->pos[0] = srcB->pos[0];
		dstB->pos[1] = srcB->pos[1];
		dstB->pos[2] = srcB->pos[2];
		dstB->color_hi[0] = srcB->color_hi[0];
		dstB->color_hi[1] = srcB->color_hi[1];
		dstB->color_hi[2] = srcB->color_hi[2];
		dstBUv[0] = srcBUv[0];
		dstBUv[1] = srcBUv[1];
	}

	dstMid->color_hi[0] = (u8)(((u32)srcA->color_hi[0] + (u32)srcB->color_hi[0]) >> 1);
	dstMid->color_hi[1] = (u8)(((u32)srcA->color_hi[1] + (u32)srcB->color_hi[1]) >> 1);
	dstMid->color_hi[2] = (u8)(((u32)srcA->color_hi[2] + (u32)srcB->color_hi[2]) >> 1);
	dstMidUv[0] = (u8)(((u32)srcAUv[0] + (u32)srcBUv[0]) >> 1);
	dstMidUv[1] = (u8)(((u32)srcAUv[1] + (u32)srcBUv[1]) >> 1);

#if defined(CTR_PS2)
	{
		const u32 idxA = DLSubpix_Idx(&srcA->posScreen[0]);
		const u32 idxB = DLSubpix_Idx(&srcB->posScreen[0]);
		const u32 idxMid = DLSubpix_Idx(&dstMid->posScreen[0]);
		const float ax = s_dlScratchPosFValid[idxA] ? s_dlScratchPosF[idxA][0] : (float)srcA->pos[0];
		const float ay = s_dlScratchPosFValid[idxA] ? s_dlScratchPosF[idxA][1] : (float)srcA->pos[1];
		const float az = s_dlScratchPosFValid[idxA] ? s_dlScratchPosF[idxA][2] : (float)srcA->pos[2];
		const float bx = s_dlScratchPosFValid[idxB] ? s_dlScratchPosF[idxB][0] : (float)srcB->pos[0];
		const float by = s_dlScratchPosFValid[idxB] ? s_dlScratchPosF[idxB][1] : (float)srcB->pos[1];
		const float bz = s_dlScratchPosFValid[idxB] ? s_dlScratchPosF[idxB][2] : (float)srcB->pos[2];
		const float mx = (ax + bx) * 0.5f;
		const float my = (ay + by) * 0.5f;
		const float mz = (az + bz) * 0.5f;
		u32 subMid;

		dstMid->pos[0] = (s16)(((s32)srcA->pos[0] + (s32)srcB->pos[0]) >> 1);
		dstMid->pos[1] = (s16)(((s32)srcA->pos[1] + (s32)srcB->pos[1]) >> 1);
		dstMid->pos[2] = (s16)(((s32)srcA->pos[2] + (s32)srcB->pos[2]) >> 1);
		DrawLevelOvr1P_CopyProjectedScreenDepth(dstA, srcA);
		if (dstB != NULL)
		{
			DrawLevelOvr1P_CopyProjectedScreenDepth(dstB, srcB);
		}
		GTE_ProjectPointFast_PS2(mx, my, mz, &dstMid->posScreen[0], &subMid, &depth);
		s_dlScratchSubpixXY[idxMid] = subMid;
		s_dlScratchSubpixValid[idxMid] = 1;
		s_dlScratchPosF[idxMid][0] = mx;
		s_dlScratchPosF[idxMid][1] = my;
		s_dlScratchPosF[idxMid][2] = mz;
		s_dlScratchPosFValid[idxMid] = 1;
	}
#else
	dstMid->pos[0] = (s16)(((s32)srcA->pos[0] + (s32)srcB->pos[0]) >> 1);
	dstMid->pos[1] = (s16)(((s32)srcA->pos[1] + (s32)srcB->pos[1]) >> 1);
	dstMid->pos[2] = (s16)(((s32)srcA->pos[2] + (s32)srcB->pos[2]) >> 1);
	CTR_GteLoadS16TripletV0(&dstMid->pos[0]);
	gte_rtps();
	DrawLevelOvr1P_CopyProjectedScreenDepth(dstA, srcA);
	if (dstB != NULL)
	{
		DrawLevelOvr1P_CopyProjectedScreenDepth(dstB, srcB);
	}
	CTR_GteStoreSXY(&dstMid->posScreen[0]);
	gte_stsz(&depth);
#endif
	if (writeClipBytes)
	{
		DrawLevelOvr1P_SetProjectedDepth(dstMid, depth, DRAW_LEVEL_OVR1P_CLIP_BYTES_RENDERED);
	}
	else
	{
		DrawLevelOvr1P_StoreProjectedDepthWord(dstMid, depth);
	}
}

static void DrawLevelOvr1P_BuildGround4x1SubdivisionFrame(struct DrawLevelOvr1PScratchVertex *sub, const struct DrawLevelOvr1PScratchVertex *projected,
                                                          const int *indices, int writeClipBytes)
{
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[0], &sub[1], &sub[4], &projected[indices[0]], &projected[indices[1]], writeClipBytes);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[2], &sub[3], &sub[8], &projected[indices[2]], &projected[indices[3]], writeClipBytes);
}

static void DrawLevelOvr1P_BuildGround4x2ListSubdivisionFrame(struct DrawLevelOvr1PScratchVertex *sub, const struct DrawLevelOvr1PScratchVertex *projected,
                                                              const int *indices)
{
	DrawLevelOvr1P_BuildGround4x1SubdivisionFrame(sub, projected, indices, 0);

	if (DrawLevelOvr1P_IsDeepestSubdivisionFrame(sub))
	{
		return;
	}

	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[2], NULL, &sub[5], &projected[indices[2]], &projected[indices[0]], 0);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[1], NULL, &sub[6], &projected[indices[1]], &projected[indices[2]], 0);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[3], NULL, &sub[7], &projected[indices[3]], &projected[indices[1]], 0);
}

static void DrawLevelOvr1P_BuildGround4x2RenderedSubdivisionFrame(struct DrawLevelOvr1PScratchVertex *sub, const struct DrawLevelOvr1PScratchVertex *projected,
                                                                  const int *indices)
{
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[0], NULL, &sub[4], &projected[indices[0]], &projected[indices[1]], 1);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[2], NULL, &sub[8], &projected[indices[2]], &projected[indices[3]], 1);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[2], NULL, &sub[5], &projected[indices[2]], &projected[indices[0]], 1);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[1], NULL, &sub[6], &projected[indices[1]], &projected[indices[2]], 1);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[3], NULL, &sub[7], &projected[indices[3]], &projected[indices[1]], 1);
}

static void DrawLevelOvr1P_BuildDynamicSubdivisionFrame(struct DrawLevelOvr1PScratchVertex *sub, const struct DrawLevelOvr1PScratchVertex *projected,
                                                        const int *indices, int wideCenter, int writeClipBytes)
{
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[0], NULL, &sub[4], &projected[indices[0]], &projected[indices[1]], writeClipBytes);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[1], NULL, &sub[7], &projected[indices[1]], &projected[indices[3]], writeClipBytes);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[2], NULL, &sub[5], &projected[indices[2]], &projected[indices[0]], writeClipBytes);
	DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[3], NULL, &sub[8], &projected[indices[3]], &projected[indices[2]], writeClipBytes);
	if (wideCenter)
	{
		DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[4], NULL, &sub[6], &sub[4], &sub[8], writeClipBytes);
	}
	else
	{
		DrawLevelOvr1P_BuildSubdivideMidpoint(&sub[1], NULL, &sub[6], &projected[indices[1]], &projected[indices[2]], writeClipBytes);
	}
}

static u32 DrawLevelOvr1P_GetProjectedMaxDepth(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	u32 maxDepth = projected[indices[0]].depth;

	for (s32 vertexIndex = 1; vertexIndex < 4; vertexIndex++)
	{
		if (maxDepth < projected[indices[vertexIndex]].depth)
		{
			maxDepth = projected[indices[vertexIndex]].depth;
		}
	}

	return maxDepth;
}

static int DrawLevelOvr1P_GetProjectedOtIndex(const struct QuadBlock *block, const struct DrawLevelOvr1PScratchVertex *projected, u32 maxDepth, int faceIndex)
{
	s32 otIndex;

	if (faceIndex < 0)
	{
		otIndex = (s32)(maxDepth >> 6) + (s8)(block->draw_order_low & 0xff);
	}
	else
	{
		u32 slotWord = DrawLevelOvr1P_GetProjectedOtSlotWord(projected, faceIndex);
		s8 drawOrder = DrawLevelOvr1P_ReadRetailQuadBlockByte(block, 0x18 + (slotWord >> 2));

		otIndex = (s32)(maxDepth >> 6) + drawOrder;
	}

	if (otIndex < 0)
	{
		return 0;
	}

	if (otIndex > DRAW_LEVEL_OVR1P_MAX_OT_INDEX)
	{
		return DRAW_LEVEL_OVR1P_MAX_OT_INDEX;
	}

	return otIndex;
}

static void DrawLevelOvr1P_SetFullDynamicInheritedOtIndex(const struct QuadBlock *block, const struct DrawLevelOvr1PScratchVertex *projected, u32 maxDepth,
                                                          int faceIndex)
{
	// NOTE(aalhendi): Retail full-dynamic paths keep the selected OT entry in `gp`
	// until 0x800a1cc4 links the direct primitive.
	sDrawLevelOvr1P_FullDynamicInheritedOtIndex = DrawLevelOvr1P_GetProjectedOtIndex(block, projected, maxDepth, faceIndex);
}

static int DrawLevelOvr1P_ResolveProjectedOtIndex(const struct QuadBlock *block, const struct DrawLevelOvr1PScratchVertex *projected, u32 maxDepth,
                                                  int faceIndex, int otIndexOverride)
{
	if (otIndexOverride >= 0)
	{
		return otIndexOverride;
	}

	return DrawLevelOvr1P_GetProjectedOtIndex(block, projected, maxDepth, faceIndex);
}

static u32 DrawLevelOvr1P_GetWaterTopFrameOtDepth(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices)
{
	s32 depth0 = projected[indices[0]].depth;
	s32 depth1 = projected[indices[1]].depth;
	s32 depth2 = projected[indices[2]].depth;
	s32 depth3 = projected[indices[3]].depth;
	s32 delta;
	s32 deltaToDepth3;
	u32 selectedDepth;

	selectedDepth = depth0;
	delta = depth0 - depth1;
	if (delta <= 0)
	{
		selectedDepth = depth1;
	}

	delta = (s32)selectedDepth - depth2;
	deltaToDepth3 = (s32)selectedDepth - depth3;
	if (delta <= 0)
	{
		selectedDepth = depth2;
	}

	// NOTE(aalhendi): Retail water top-frame OT setup compares vertex 3 from the
	// pre-depth2 selected value in the branch delay slot.
	if (deltaToDepth3 <= 0)
	{
		selectedDepth = depth3;
	}

	return selectedDepth;
}

static u32 *DrawLevelOvr1P_ResolveWaterInheritedOtEntry(struct PushBuffer *pb, const struct QuadBlock *block,
                                                        const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int faceIndex,
                                                        u32 *inheritedOtEntry)
{
	if (inheritedOtEntry != NULL)
	{
		return inheritedOtEntry;
	}

	// NOTE(aalhendi): Retail water-list and water-rendered paths compute GP only
	// on the top scratch frame without clamping the signed OT index; recursive
	// children inherit the resolved pointer.
	if (projected != DrawLevelOvr1P_GetScratchVertices())
	{
		return NULL;
	}

	u32 selectedDepth = DrawLevelOvr1P_GetWaterTopFrameOtDepth(projected, indices);
	u32 slotWord = DrawLevelOvr1P_GetProjectedOtSlotWord(projected, faceIndex);
	s8 drawOrder = DrawLevelOvr1P_ReadRetailQuadBlockByte(block, 0x18 + (slotWord >> 2));
	s32 otIndex = (s32)(selectedDepth >> 6) + drawOrder;

	return &pb->ptrOT[otIndex];
}

static inline void DrawLevelOvr1P_AddRawPrimToOt(struct PrimMem *primMem, void *packet, u32 wordCount, u32 *otEntry)
{
	u32 *packetTag = packet;

	*packetTag = CtrGpu_PackOTTag(*otEntry, wordCount << 24);
	*otEntry = CtrGpu_PrimToOTLink24(packet);
	// NOTE(aalhendi): Retail keeps the overlay primitive count in `sp`, seeded
	// from PrimMem+0x14 and stored back at the epilogue.
	primMem->primitiveCount++;
}

static inline u32 DrawLevelOvr1P_GetProjectedColorCode(const struct DrawLevelOvr1PScratchVertex *projected, u32 code)
{
	return CTR_ReadU32LE(projected->color_hi) | (code << 24);
}

static inline u32 DrawLevelOvr1P_GetProjectedColorWord(const struct DrawLevelOvr1PScratchVertex *projected)
{
	return CTR_ReadU32LE(projected->color_hi);
}

static inline void DrawLevelOvr1P_WriteProjectedGT3(POLY_GT3 *poly, const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, u32 code, u32 uv0,
                                                    u32 uv1, u32 uv2)
{
	CtrGpu_WriteColorCode(&poly->r0, DrawLevelOvr1P_GetProjectedColorCode(&projected[indices[0]], code));
	CtrGpu_WritePackedXY(&poly->x0, DrawLevelOvr1P_PackProjectedSxy(&projected[indices[0]]));
	CtrGpu_WritePackedUVWord(&poly->u0, uv0);
	CtrGpu_WriteColorCode(&poly->r1, DrawLevelOvr1P_GetProjectedColorCode(&projected[indices[1]], 0));
	CtrGpu_WritePackedXY(&poly->x1, DrawLevelOvr1P_PackProjectedSxy(&projected[indices[1]]));
	CtrGpu_WritePackedUVWord(&poly->u1, uv1);
	CtrGpu_WriteColorCode(&poly->r2, DrawLevelOvr1P_GetProjectedColorCode(&projected[indices[2]], 0));
	CtrGpu_WritePackedXY(&poly->x2, DrawLevelOvr1P_PackProjectedSxy(&projected[indices[2]]));
	CtrGpu_WritePackedUVWord(&poly->u2, uv2);
#if defined(CTR_PS2)
	poly->p1 = DLSubpix_GetFracByte(&projected[indices[0]].posScreen[0]);
	poly->p2 = DLSubpix_GetFracByte(&projected[indices[1]].posScreen[0]);
	poly->pad2 = (u16)((PS2_SUBPIX_MAGIC << 8) | DLSubpix_GetFracByte(&projected[indices[2]].posScreen[0]));
#endif
}

static inline void DrawLevelOvr1P_WriteProjectedGT4(POLY_GT4 *poly, const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, u32 code, u32 uv0,
                                                    u32 uv1, u32 uv2)
{
	DrawLevelOvr1P_WriteProjectedGT3((POLY_GT3 *)poly, projected, indices, code, uv0, uv1, uv2);
	CtrGpu_WriteColorCode(&poly->r3, DrawLevelOvr1P_GetProjectedColorCode(&projected[indices[3]], 0));
	CtrGpu_WritePackedXY(&poly->x3, DrawLevelOvr1P_PackProjectedSxy(&projected[indices[3]]));
	CtrGpu_WritePackedUVWord(&poly->u3, uv2 >> 16);
#if defined(CTR_PS2)
	poly->p3 = (u8)poly->pad2;
	poly->pad3 = (u16)((PS2_SUBPIX_MAGIC << 8) | DLSubpix_GetFracByte(&projected[indices[3]].posScreen[0]));
#endif
}

static u32 DrawLevelOvr1P_SelectRawPrimitiveCode(u32 uv1Word, u32 semiTransCode, u32 opaqueCode)
{
	return ((uv1Word & 0x00600000) != 0x00600000) ? semiTransCode : opaqueCode;
}

static int DrawLevelOvr1P_EmitPreparedProjectedQuadRawCodeAtOtEntry(struct PushBuffer *pb, struct PrimMem *primMem, const struct QuadBlock *block,
                                                                    const struct DrawLevelOvr1PScratchVertex *projected, const int *indices,
                                                                    const struct TextureLayout *texture, u32 *otEntry, int primCodeOverride)
{
	(void)pb;
	(void)block;

	POLY_GT4 *prim = primMem->cursor;
	POLY_GT4 *nextPrim = prim + 1;

	DrawLevelOvr1P_StoreProjectedDirectUvScratch(projected, indices, 4);
	u32 uv0 = DrawLevelOvr1P_Scratch()->uv.uv0.packed;
	u32 uv1 = DrawLevelOvr1P_Scratch()->uv.uv1.packed;
	u32 uv2 = DrawLevelOvr1P_Scratch()->uv.uv2.packed;

	// NOTE(aalhendi): Generic retail raw GT4 writers select from scratch
	// UV1/tpage; water terminal labels pass a fixed-code override.
	(void)texture;
	u32 code = primCodeOverride >= 0 ? (u32)primCodeOverride : DrawLevelOvr1P_SelectRawPrimitiveCode(uv1, 0x3e, 0x3c);

	DrawLevelOvr1P_WriteProjectedGT4(prim, projected, indices, code, uv0, uv1, uv2);
	DrawLevelOvr1P_AddRawPrimToOt(primMem, prim, 12, otEntry);
	primMem->cursor = nextPrim;
	return 1;
}

static int DrawLevelOvr1P_EmitPreparedProjectedQuadRawCodeAtOt(struct PushBuffer *pb, struct PrimMem *primMem, const struct QuadBlock *block,
                                                               const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int faceIndex,
                                                               const struct TextureLayout *texture, u32 maxDepth, int otIndexOverride, int primCodeOverride)
{
	int otIndex = DrawLevelOvr1P_ResolveProjectedOtIndex(block, projected, maxDepth, faceIndex, otIndexOverride);

	return DrawLevelOvr1P_EmitPreparedProjectedQuadRawCodeAtOtEntry(pb, primMem, block, projected, indices, texture, &pb->ptrOT[otIndex], primCodeOverride);
}

static int DrawLevelOvr1P_EmitPreparedProjectedTriRawCodeAtOtEntry(struct PushBuffer *pb, struct PrimMem *primMem, const struct QuadBlock *block,
                                                                   const struct DrawLevelOvr1PScratchVertex *projected, const int *indices,
                                                                   const struct TextureLayout *texture, u32 *otEntry, int primCodeOverride)
{
	(void)pb;
	(void)block;

	POLY_GT3 *prim = primMem->cursor;
	POLY_GT3 *nextPrim = prim + 1;

	DrawLevelOvr1P_StoreProjectedDirectUvScratch(projected, indices, 3);
	u32 uv0 = DrawLevelOvr1P_Scratch()->uv.uv0.packed;
	u32 uv1 = DrawLevelOvr1P_Scratch()->uv.uv1.packed;
	u32 uv2 = DrawLevelOvr1P_Scratch()->uv.uv2.packed;

	// NOTE(aalhendi): Generic retail raw GT3 writers select from scratch
	// UV1/tpage; water terminal labels pass a fixed-code override.
	(void)texture;
	u32 code = primCodeOverride >= 0 ? (u32)primCodeOverride : DrawLevelOvr1P_SelectRawPrimitiveCode(uv1, 0x36, 0x34);

	DrawLevelOvr1P_WriteProjectedGT3(prim, projected, indices, code, uv0, uv1, uv2);
	DrawLevelOvr1P_AddRawPrimToOt(primMem, prim, 9, otEntry);
	primMem->cursor = nextPrim;
	return 1;
}

static int DrawLevelOvr1P_EmitPreparedProjectedTriRawCodeAtOt(struct PushBuffer *pb, struct PrimMem *primMem, const struct QuadBlock *block,
                                                              const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int faceIndex,
                                                              const struct TextureLayout *texture, u32 maxDepth, int otIndexOverride, int primCodeOverride)
{
	int otIndex = DrawLevelOvr1P_ResolveProjectedOtIndex(block, projected, maxDepth, faceIndex, otIndexOverride);

	return DrawLevelOvr1P_EmitPreparedProjectedTriRawCodeAtOtEntry(pb, primMem, block, projected, indices, texture, &pb->ptrOT[otIndex], primCodeOverride);
}

static int DrawLevelOvr1P_AreProjectedVerticesHalfNear(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int count)
{
	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		if (!((projected[indices[vertexIndex]].clipHalfNear) != 0))
		{
			return 0;
		}
	}

	return 1;
}

static int DrawLevelOvr1P_HasProjectedVertexNear(const struct DrawLevelOvr1PScratchVertex *projected, const int *indices, int count)
{
	for (s32 vertexIndex = 0; vertexIndex < count; vertexIndex++)
	{
		if (((projected[indices[vertexIndex]].clipNear) != 0))
		{
			return 1;
		}
	}

	return 0;
}

static s16 DrawLevelOvr1P_LerpS16_16(s16 a, s16 b, s32 factor)
{
	return (s16)((s32)a + CTR_MipsMulShift((s32)b - (s32)a, factor, 16));
}

static u8 DrawLevelOvr1P_LerpU8_16(u8 a, u8 b, s32 factor)
{
	return (u8)((s32)a + CTR_MipsMulShift((s32)b - (s32)a, factor, 16));
}

static void DrawLevelOvr1P_AdjustFullDynamicMidVertex(struct DrawLevelOvr1PScratchVertex *projected, struct LevVertex *vertices, const struct QuadBlock *block,
                                                      int midIndex, int endpointAIndex, int endpointBIndex)
{
	struct DrawLevelOvr1PScratchVertex *mid = &projected[midIndex];
	const struct DrawLevelOvr1PScratchVertex *endpointA = &projected[endpointAIndex];
	const struct DrawLevelOvr1PScratchVertex *endpointB = &projected[endpointBIndex];
	const struct LevVertex *levMid = &vertices[block->index[midIndex]];
	s16 midpoint[3];

	s32 factor = (s32)((CTR_ReadU32At(mid, 0x10) - DrawLevelOvr1P_RenderScratch()->fullDynamicFadeDepthStart) << 2);
	if (factor < 0)
	{
		return;
	}

	for (s32 axisIndex = 0; axisIndex < 3; axisIndex++)
	{
		midpoint[axisIndex] = (s16)(((s32)endpointA->pos[axisIndex] + (s32)endpointB->pos[axisIndex]) >> 1);
	}

	u32 color = CTR_ReadU32At(levMid, 0xc);

	if (factor < 0x1000)
	{
		u32 farColor = color << 4;

		// NOTE(aalhendi): Retail full-dynamic helper 0x800a1408 uses DPCS/GPL12
		// to fade the projected midpoint toward the endpoint midpoint.
		MTC2(factor, 8);
		MTC2(CTR_ReadU32At(mid, 0x8), 6);
		CTC2((farColor >> 16) & 0xff0, 23);
		CTC2((farColor >> 8) & 0xff0, 22);
		CTC2(farColor & 0xff0, 21);
		gte_dpcs();
		color = MFC2(22);

		MTC2((u32)(s32)mid->pos[0], 25);
		MTC2((u32)(s32)(midpoint[0] - mid->pos[0]), 9);
		MTC2((u32)(s32)mid->pos[1], 26);
		MTC2((u32)(s32)(midpoint[1] - mid->pos[1]), 10);
		MTC2((u32)(s32)mid->pos[2], 27);
		MTC2((u32)(s32)(midpoint[2] - mid->pos[2]), 11);
		gte_gpl12();

		midpoint[0] = (s16)MFC2_S(25);
		midpoint[1] = (s16)MFC2_S(26);
		midpoint[2] = (s16)MFC2_S(27);
	}

	mid->pos[0] = midpoint[0];
	mid->pos[1] = midpoint[1];
	mid->pos[2] = midpoint[2];
	CTR_WriteU32LE(mid->color_hi, color);

	u32 depth;
#if defined(CTR_PS2)
	{
		const u32 idxMid = DLSubpix_Idx(&mid->posScreen[0]);
		float fvx, fvy, fvz;
		u32 subMid;
		if (factor >= 0x1000)
		{
			fvx = (float)((s32)endpointA->pos[0] + (s32)endpointB->pos[0]) * 0.5f;
			fvy = (float)((s32)endpointA->pos[1] + (s32)endpointB->pos[1]) * 0.5f;
			fvz = (float)((s32)endpointA->pos[2] + (s32)endpointB->pos[2]) * 0.5f;
			s_dlScratchPosF[idxMid][0] = fvx;
			s_dlScratchPosF[idxMid][1] = fvy;
			s_dlScratchPosF[idxMid][2] = fvz;
			s_dlScratchPosFValid[idxMid] = 1;
		}
		else
		{
			fvx = (float)midpoint[0];
			fvy = (float)midpoint[1];
			fvz = (float)midpoint[2];
			s_dlScratchPosFValid[idxMid] = 0;
		}
		GTE_ProjectPointFast_PS2(fvx, fvy, fvz, &mid->posScreen[0], &subMid, &depth);
		s_dlScratchSubpixXY[idxMid] = subMid;
		s_dlScratchSubpixValid[idxMid] = 1;
	}
#else
	MTC2(CTR_ReadU32At(&mid->pos[0], 0), 0);
	MTC2((u32)(s32)mid->pos[2], 1);
	gte_rtps();
	CTR_GteStoreSXY(&mid->posScreen[0]);
	gte_stsz(&depth);
#endif
	DrawLevelOvr1P_StoreProjectedDepthWord(mid, depth);
}

static void DrawLevelOvr1P_AdjustFullDynamicMidVertices(struct DrawLevelOvr1PScratchVertex *projected, struct LevVertex *vertices,
                                                        const struct QuadBlock *block)
{
	DrawLevelOvr1P_AdjustFullDynamicMidVertex(projected, vertices, block, 4, 0, 1);
	DrawLevelOvr1P_AdjustFullDynamicMidVertex(projected, vertices, block, 5, 0, 2);
	DrawLevelOvr1P_AdjustFullDynamicMidVertex(projected, vertices, block, 6, 1, 2);
	DrawLevelOvr1P_AdjustFullDynamicMidVertex(projected, vertices, block, 7, 1, 3);
	DrawLevelOvr1P_AdjustFullDynamicMidVertex(projected, vertices, block, 8, 2, 3);
}
