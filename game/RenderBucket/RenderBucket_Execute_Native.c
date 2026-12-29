void RenderBucket_Execute(void *bucketEntry, struct PrimMem *primMem)
{
	struct RenderBucketEntry *entry = (struct RenderBucketEntry *)bucketEntry;
	struct RenderBucketExecuteScratch *scratch = RenderBucket_Scratch();

	// Native uses the explicit RenderBucketDrawContext scratch/register ABI.
	scratch->primMemPtr32 = (u32)primMem;
	scratch->pushBufferPtr32 = 0;
	for (; entry->inst != 0; entry++)
	{
#if defined(CTR_PS2)
		/* Avoid zeroing 3.5 KiB stack/packedStack per instance (~350 KiB/frame); PrepareDrawContext initializes all live scalars */
		struct RenderBucketDrawContext ctx;
#else
		struct RenderBucketDrawContext ctx = {0};
#endif

		scratch->nextEntryPtr32 = (u32)(entry + 1);

		if (RenderBucket_PrepareDrawContext(&ctx, entry->inst, entry->instPlayerBase, primMem) == 0)
		{
			continue;
		}

		RenderBucket_DispatchDrawFunc(&ctx);
	}
	scratch->nextEntryPtr32 = (u32)(entry + 1);
}
