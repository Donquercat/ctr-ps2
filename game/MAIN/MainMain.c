#include <common.h>

char kartHwlPath[0x14] = "\\sounds\\kart.hwl;1";

char s_PathTo_Bigfile[0x14] = "\\BIGFILE.BIG;1";
s32 mainGameState;
LoadStage g_loadingStage = LOAD_IDLE;
u32 g_loadingLevIdToLoad = MAIN_MENU_LEVEL;
u32 g_loadingAddBitsConfig0 = 0;
u32 g_loadingRemBitsConfig0 = 0;
u32 g_loadingAddBitsConfig8 = 0;
u32 g_loadingRemBitsConfig8 = 0;
struct BigHeader *ptrBigfile1;
char **lngStrings CTR_PSX_MATCH_SECTION(".sbss.lngStrings");
s16 boolDraw3D_AdvMask;
s32 boolSoundPaused;
MainMenuState mainMenuState CTR_PSX_MATCH_SECTION(".bss.mainMenuState") = MAIN_MENU_TITLE;
// NOTE(aalhendi): MainMain shared the retail MAIN TU, so tracker and gamepad pointers use $gp.
extern struct GameTracker *g_gameTrackerPtr CTR_PSX_MATCH_SECTION(".sdata");
extern struct GamepadSystem *g_gamepadsPtr CTR_PSX_MATCH_SECTION(".sdata");

#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
#include <platform/native_perf.h>
#include <platform/native_replay_scheduler.h>
#include <platform/native_savestate.h>
#endif

#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
static struct NativePerfFrameInfo MainPerf_FrameInfo(struct GameTracker *gGT)
{
	struct NativePerfFrameInfo info;

	info.frameCounter = frameCounter;
	info.timer = gGT->timer;
	info.levelID = gGT->levelID;
	info.gameMode1 = gGT->gameMode1;
	info.loadingStage = g_loadingStage;
	info.boolDemoMode = gGT->boolDemoMode;
	info.numPlyrCurrGame = gGT->numPlyrCurrGame;
	info.elapsedTimeMS = gGT->elapsedTimeMS;
	info.vsyncTillFlip = vsyncTillFlip;
	info.vSync_between_drawSync = gGT->vSync_between_drawSync;
	info.frameTimer_VsyncCallback = gGT->frameTimer_VsyncCallback;

	return info;
}

static struct NativeReplaySchedulerFrameInfo MainReplayScheduler_FrameInfo(struct GameTracker *gGT)
{
	struct NativeReplaySchedulerFrameInfo info;

	info.frameTimer = gGT->frameTimer_VsyncCallback;
	info.frameCounter = frameCounter;
	info.timer = gGT->timer;
	info.framesInThisLEV = gGT->framesInThisLEV;
	info.elapsedTimeMS = gGT->elapsedTimeMS;
	info.msInThisLEV = gGT->msInThisLEV;
	info.elapsedEventTime = gGT->elapsedEventTime;
	info.mainGameState = mainGameState;
	info.loadingStage = g_loadingStage;
	info.levelID = gGT->levelID;
	info.mixRandomNumber = (u32)randomNumber;
	info.audioRNG = audioRNG;
	info.deadcoed0 = (u32)gGT->deadcoed_struct.state0;
	info.deadcoed1 = (u32)gGT->deadcoed_struct.state1;
	info.advRng0 = advRng.state0;
	info.advRng1 = advRng.state1;

	return info;
}
#endif

// NOTE(aalhendi): Retail compiles state-0 initialization inline inside main
// (0x8003c614-0x8003c984). Native also exports StateZero() so host harnesses
// can observe boot initialization directly.
static inline void Main_StateZeroBody(void)
{
	u32 vramSize;

	memset(GAME_TRACKER, 0, sizeof(*GAME_TRACKER));

	// Set Video Mode to NTSC
	SetVideoMode(0);
	ResetCallback();

#define MEMPACK_SIZE 0x200000 // 2mb

	MEMPACK_Init(MEMPACK_SIZE);
	LOAD_InitCD();
	RaceFlag_SetFullyOffScreen();

	ResetGraph(0);
	SetGraphDebug(0);

	MainInit_VRAMClear();

	SetDispMask(1);

	SetDefDrawEnv(&GAME_TRACKER->db[0].drawEnv, 0, 0, 0x200, 0xd8);
	SetDefDrawEnv(&GAME_TRACKER->db[1].drawEnv, 0, 0x128, 0x200, 0xd8);
	SetDefDispEnv(&GAME_TRACKER->db[0].dispEnv, 0, 0x128, 0x200, 0xd8);
	SetDefDispEnv(&GAME_TRACKER->db[1].dispEnv, 0, 0, 0x200, 0xd8);

	GAME_TRACKER->db[0].dispEnv.screen.x = 0;
	GAME_TRACKER->db[0].dispEnv.screen.y = 0xc;
	GAME_TRACKER->db[0].dispEnv.screen.w = 0x100;
	GAME_TRACKER->db[0].dispEnv.screen.h = 0xd8;

	GAME_TRACKER->db[1].dispEnv.screen.x = 0;
	GAME_TRACKER->db[1].dispEnv.screen.y = 0xc;
	GAME_TRACKER->db[1].dispEnv.screen.w = 0x100;
	GAME_TRACKER->db[1].dispEnv.screen.h = 0xd8;

	GAME_TRACKER->db[0].drawEnv.isbg = 1;
	GAME_TRACKER->db[0].drawEnv.r0 = 0;
	GAME_TRACKER->db[0].drawEnv.g0 = 0;
	GAME_TRACKER->db[0].drawEnv.b0 = 0;

	GAME_TRACKER->db[1].drawEnv.isbg = 1;
	GAME_TRACKER->db[1].drawEnv.r0 = 0;
	GAME_TRACKER->db[1].drawEnv.g0 = 0;
	GAME_TRACKER->db[1].drawEnv.b0 = 0;

	// default number of lives in battle
	// this is left over from prototypes, useless in retail
	GAME_TRACKER->battleLifeLimit = 5;

	// 30 second counter
	GAME_TRACKER->constVal_9000 = 9000;

	GAME_TRACKER->battleSetup.enabledWeapons |= BATTLE_DEFAULT_WEAPON_FLAGS;

	// set lap count to 3
	GAME_TRACKER->numLaps = 3;
	GAME_TRACKER->numPlyrCurrGame = 1;
	GAME_TRACKER->numPlyrNextGame = 1;
#ifdef CTR_NATIVE
	GAME_TRACKER->battleSetup.teamOfEachPlayer[0] = 0;
	GAME_TRACKER->battleSetup.teamOfEachPlayer[1] = 1;
	GAME_TRACKER->battleSetup.teamOfEachPlayer[2] = 2;
	GAME_TRACKER->battleSetup.teamOfEachPlayer[3] = 3;
#else
	*(u32 *)&GAME_TRACKER->battleSetup.teamOfEachPlayer = 0x3020100;
#endif

	// traffic light countdown timer, set to negative one second
	GAME_TRACKER->trafficLightsTimer = 0xfffffc40;

	Timer_Init();
	EnterCriticalSection();
	MainDrawCb_DrawSyncPtr = (void *)(u32)DrawSyncCallback(&MainDrawCb_DrawSync);
	ExitCriticalSection();

	MEMCARD_InitCard();
	VSync(0);
	GAMEPAD_Init(g_gamepadsPtr);
	VSync(0);
	GAMEPAD_GetNumConnected(g_gamepadsPtr);

	// Get CD Position of BIGFILE
	ptrBigfile1 = LOAD_ReadDirectory(s_PathTo_Bigfile);

	// English=1
	LOAD_LangFile((int)ptrBigfile1, 1);
	GAMEPROG_NewGame_OnBoot();
	GAME_TRACKER->overlayIndex_null_notUsed = 0;

	GAME_TRACKER->levelID = NAUGHTY_DOG_CRATE;
#ifdef CTR_NATIVE
	memcpy(GAME_TRACKER->levelName, s_ndi, 4);
#else
	CTR_PSX_OBSERVE_MEMORY(GAME_TRACKER->levelID);
	*(u32 *)GAME_TRACKER->levelName = *(const u32 *)s_ndi_needToRename;
#endif

	InitGeom();
	SetGeomOffset(0x100, 0x78); // width/2, height/2
	SetGeomScreen(0x140);       // "distance" to screen, alters FOV

	// NOTE(aalhendi): Retail calls 0x8006ae74 here; keep the verified depth
	// scale setup on every target.
	RenderBucket_InitDepthGTE();
	// NOTE(aalhendi): Retail bakes these authored matrix tables in place.
	Vector_BakeMatrixTable();

	GAME_TRACKER->swapchainIndex = 0;
	GAME_TRACKER->backBuffer = &GAME_TRACKER->db[0];

	GAME_TRACKER->overlayIndex_EndOfRace = 0xff;
	GAME_TRACKER->overlayIndex_LOD = OVERLAY_INDEX_NONE;
	GAME_TRACKER->overlayIndex_Threads = OVERLAY_INDEX_NONE;

	PutDispEnv(&GAME_TRACKER->db[1].dispEnv);
	PutDrawEnv(&GAME_TRACKER->db[1].drawEnv);
	DrawSync(0);

	// Load Intro TIM for "SCEA Presents" from VRAM file
	LOAD_VramFile(ptrBigfile1, 0x1fd, NULL, &vramSize, -1);
	MainInit_VRAMDisplay();

	// \SOUNDS\KART.HWL;1
	howl_InitGlobals(kartHwlPath);

	VSyncCallback(MainDrawCb_Vsync);

	Music_SetIntro();
	CseqMusic_StopAll();
	CseqMusic_Start(CSEQ_SONG_LEVEL, 0, NULL, 0, 0);
	Music_Start(0);

	// "Start your engines, for Sony Computer..."
	CDSYS_XAPlay(CDSYS_XA_TYPE_EXTRA, 0x50);

	while (XA_State != 0)
	{
#ifdef CTR_NATIVE
		// NOTE(aalhendi): Retail hardware interrupts keep XA/audio moving while
		// this loop spins. Native owns VBlank in VSync(), so pump it here and
		// keep presenting the SCEA splash across host swapchain buffers.
		VSync(0);
		Platform_PresentVRAMDisplay();
#endif
		CDSYS_XAPauseAtEnd();
	}

	DecalGlobal_Clear(GAME_TRACKER);

	// This loads UI textures (shared.vrm)
	// This includes traffic lights, font, and more
	LOAD_VramFile(ptrBigfile1, 0x102, NULL, &vramSize, -1);

	mainGameState = 3;

	// start loading
	g_loadingStage = LOAD_TEN_STAGES_0;
	GAME_TRACKER->gameMode1 |= LOADING;
	GAME_TRACKER->clockEffectEnabled &= 0xfffe;
}

#ifdef CTR_NATIVE
void StateZero(void)
{
	Main_StateZeroBody();
}
#endif

#if defined(CTR_PS2)
#include <timer.h>
extern u64 g_ps2ProfLogicTicks;
#endif

#ifdef CTR_PS2_INTERP60
/*
 * Decoupled 30 Hz game logic + 60 FPS visual interpolation:
 * - MainFrame_GameLogic() runs strictly at authentic 30 Hz (100% PS1 physics, timers, AI, menus).
 * - During gameplay, each 30 Hz logic tick renders 2 visual 60 FPS frames:
 *   Frame A (midpoint t=0.5 between previous tick and current tick for cameras + 3D instances)
 *   Frame B (exact current tick t=1.0).
 * - After Frame A renders, exact current tick state is restored before Frame B and next logic tick.
 */
#define PS2_INTERP_MAX_INSTS 512

int g_ps2InterpSubframe = 0;
int g_ps2InterpActive = 0;

/* Sub-angle 12-bit camera matrix + float position midpoint for jitter-free 60 FPS ground/world */
#ifndef PS2_INTERP_CAM_MID_DEFINED
#define PS2_INTERP_CAM_MID_DEFINED
typedef struct PS2InterpCamMid
{
	int valid;
	float pos[3];
	s16 camMat[3][3];
} PS2InterpCamMid;
#endif

PS2InterpCamMid g_ps2InterpCamMid[4];

typedef struct
{
	struct Instance *inst;
	MATRIX matrix;
	SVec3 scale;
} PS2InterpInstSnap;

typedef struct
{
	int valid;
	s32 levelID;
	int numPlayers;
	SVec3 camPos[4];
	SVec3 camRot[4];
	int instCount;
	PS2InterpInstSnap insts[PS2_INTERP_MAX_INSTS];
} PS2InterpSnap;

static PS2InterpSnap s_interpPrev;
static PS2InterpSnap s_interpCurr;

static inline s16 PS2Interp_AngleMid(s16 prev, s16 curr)
{
	s32 diff = ((s32)curr - (s32)prev) & 4095;
	if (diff >= 2048)
	{
		diff -= 4096;
	}
	return (s16)(prev + (diff >> 1));
}

static inline s32 PS2Interp_Abs32(s32 v)
{
	return (v < 0) ? -v : v;
}

static void PS2Interp_CaptureSnap(struct GameTracker *gGT, PS2InterpSnap *dst)
{
	int nPlyr = gGT->numPlyrCurrGame;
	if (nPlyr < 1) nPlyr = 1;
	if (nPlyr > 4) nPlyr = 4;

	dst->valid = 1;
	dst->levelID = gGT->levelID;
	dst->numPlayers = nPlyr;
	for (int p = 0; p < nPlyr; p++)
	{
		dst->camPos[p] = gGT->pushBuffer[p].pos;
		dst->camRot[p] = gGT->pushBuffer[p].rot;
	}

	int count = 0;
	struct JitPool *instPool = &gGT->JitPools.instance;
	if (instPool->taken.first != NULL)
	{
		for (struct Instance *inst = (struct Instance *)instPool->taken.first; (inst != NULL) && (count < PS2_INTERP_MAX_INSTS); inst = inst->next)
		{
			dst->insts[count].inst = inst;
			dst->insts[count].matrix = inst->matrix;
			dst->insts[count].scale = inst->scale;
			count++;
		}
	}
	dst->instCount = count;
}

static void PS2Interp_ApplyMidpoint(struct GameTracker *gGT)
{
	PS2Interp_CaptureSnap(gGT, &s_interpCurr);

	for (int p = 0; p < 4; p++)
	{
		g_ps2InterpCamMid[p].valid = 0;
	}

	/* 1. Interpolate cameras (skip if teleported > 1024 units in 1 tick, e.g. camera cut/respawn) */
	int nPlyr = s_interpCurr.numPlayers;
	if (nPlyr > s_interpPrev.numPlayers)
	{
		nPlyr = s_interpPrev.numPlayers;
	}
	for (int p = 0; p < nPlyr; p++)
	{
		const SVec3 prevP = s_interpPrev.camPos[p];
		const SVec3 currP = s_interpCurr.camPos[p];
		const s32 manhattan = PS2Interp_Abs32((s32)currP.x - (s32)prevP.x) +
		                      PS2Interp_Abs32((s32)currP.y - (s32)prevP.y) +
		                      PS2Interp_Abs32((s32)currP.z - (s32)prevP.z);
		if (manhattan < 1024)
		{
			gGT->pushBuffer[p].pos.x = (s16)(((s32)prevP.x + (s32)currP.x) >> 1);
			gGT->pushBuffer[p].pos.y = (s16)(((s32)prevP.y + (s32)currP.y) >> 1);
			gGT->pushBuffer[p].pos.z = (s16)(((s32)prevP.z + (s32)currP.z) >> 1);
			gGT->pushBuffer[p].rot.x = PS2Interp_AngleMid(s_interpPrev.camRot[p].x, s_interpCurr.camRot[p].x);
			gGT->pushBuffer[p].rot.y = PS2Interp_AngleMid(s_interpPrev.camRot[p].y, s_interpCurr.camRot[p].y);
			gGT->pushBuffer[p].rot.z = PS2Interp_AngleMid(s_interpPrev.camRot[p].z, s_interpCurr.camRot[p].z);

			/* Compute exact 12-bit orthonormal midpoint rotation matrix to eliminate integer-angle camera jitter */
			MATRIX prevM, currM;
			ConvertRotToMatrix(&prevM, &s_interpPrev.camRot[p]);
			ConvertRotToMatrix(&currM, &s_interpCurr.camRot[p]);
			int validMat = 1;
			for (int r = 0; r < 3; r++)
			{
				float a0 = 0.5f * ((float)prevM.m[r][0] + (float)currM.m[r][0]);
				float a1 = 0.5f * ((float)prevM.m[r][1] + (float)currM.m[r][1]);
				float a2 = 0.5f * ((float)prevM.m[r][2] + (float)currM.m[r][2]);
				float len2 = a0 * a0 + a1 * a1 + a2 * a2;
				if (len2 < 1000000.0f)
				{
					validMat = 0;
					break;
				}
				/* Fast 2-step Newton-Raphson invSqrt to avoid libm sqrtf overhead */
				float invLen = 1.0f / 4096.0f;
				float x = len2 * (1.0f / 16777216.0f);
				float y = 1.5f - 0.5f * x;
				y = y * (1.5f - 0.5f * x * y * y);
				invLen = y;
				g_ps2InterpCamMid[p].camMat[r][0] = (s16)(a0 * invLen + (a0 >= 0.0f ? 0.5f : -0.5f));
				g_ps2InterpCamMid[p].camMat[r][1] = (s16)(a1 * invLen + (a1 >= 0.0f ? 0.5f : -0.5f));
				g_ps2InterpCamMid[p].camMat[r][2] = (s16)(a2 * invLen + (a2 >= 0.0f ? 0.5f : -0.5f));
			}
			if (validMat)
			{
				g_ps2InterpCamMid[p].pos[0] = 0.5f * ((float)prevP.x + (float)currP.x);
				g_ps2InterpCamMid[p].pos[1] = 0.5f * ((float)prevP.y + (float)currP.y);
				g_ps2InterpCamMid[p].pos[2] = 0.5f * ((float)prevP.z + (float)currP.z);
				g_ps2InterpCamMid[p].valid = 1;
			}
		}
	}

	/* 2. Interpolate active 3D instances (karts, racers, wheels, items, crates, hazards) */
	for (int i = 0; i < s_interpCurr.instCount; i++)
	{
		struct Instance *inst = s_interpCurr.insts[i].inst;
		const PS2InterpInstSnap *prevSnap = NULL;

		/* Fast path: pool order rarely changes between consecutive ticks */
		if ((i < s_interpPrev.instCount) && (s_interpPrev.insts[i].inst == inst))
		{
			prevSnap = &s_interpPrev.insts[i];
		}
		else
		{
			for (int j = 0; j < s_interpPrev.instCount; j++)
			{
				if (s_interpPrev.insts[j].inst == inst)
				{
					prevSnap = &s_interpPrev.insts[j];
					break;
				}
			}
		}
		if (prevSnap == NULL)
		{
			continue;
		}

		const MATRIX *pm = &prevSnap->matrix;
		const MATRIX *cm = &s_interpCurr.insts[i].matrix;
		const s32 delta = PS2Interp_Abs32(cm->t[0] - pm->t[0]) +
		                  PS2Interp_Abs32(cm->t[1] - pm->t[1]) +
		                  PS2Interp_Abs32(cm->t[2] - pm->t[2]);
		if (delta >= 1024)
		{
			continue;
		}

		inst->matrix.t[0] = (pm->t[0] + cm->t[0]) >> 1;
		inst->matrix.t[1] = (pm->t[1] + cm->t[1]) >> 1;
		inst->matrix.t[2] = (pm->t[2] + cm->t[2]) >> 1;
		for (int r = 0; r < 3; r++)
		{
			inst->matrix.m[r][0] = (s16)(((s32)pm->m[r][0] + (s32)cm->m[r][0]) >> 1);
			inst->matrix.m[r][1] = (s16)(((s32)pm->m[r][1] + (s32)cm->m[r][1]) >> 1);
			inst->matrix.m[r][2] = (s16)(((s32)pm->m[r][2] + (s32)cm->m[r][2]) >> 1);
		}
		inst->scale.x = (s16)(((s32)prevSnap->scale.x + (s32)s_interpCurr.insts[i].scale.x) >> 1);
		inst->scale.y = (s16)(((s32)prevSnap->scale.y + (s32)s_interpCurr.insts[i].scale.y) >> 1);
		inst->scale.z = (s16)(((s32)prevSnap->scale.z + (s32)s_interpCurr.insts[i].scale.z) >> 1);
	}
}

static void PS2Interp_RestoreCurr(struct GameTracker *gGT)
{
	for (int p = 0; p < s_interpCurr.numPlayers; p++)
	{
		gGT->pushBuffer[p].pos = s_interpCurr.camPos[p];
		gGT->pushBuffer[p].rot = s_interpCurr.camRot[p];
	}
	for (int i = 0; i < s_interpCurr.instCount; i++)
	{
		struct Instance *inst = s_interpCurr.insts[i].inst;
		inst->matrix = s_interpCurr.insts[i].matrix;
		inst->scale = s_interpCurr.insts[i].scale;
	}
}
#endif

#ifdef CTR_NATIVE
u32 CTR_Main(void)
#else
int main(void)
#endif
{
	while (mainGameState != 5)
	{
		LOAD_NextQueuedFile();
		CDSYS_XAPauseAtEnd();

		switch (mainGameState)
		{
		// Initialize Game (happens once)
		case 0:
#ifdef CTR_NATIVE
			StateZero();
#else
			Main_StateZeroBody();
#endif
			break;

		// Reset stage, reset music
		case 2:
			Audio_SetState_Safe(1);
			MEMPACK_PopState();

			// ignore threads, because we PopState,
			// so the threadpool will reset anyway
			LevInstDef_RePack(GAME_TRACKER->level1->ptr_mesh_info, 0);

			mainGameState = 1;
			break;

		// Happens on first frame that loading ends
		case 1:
			ElimBG_Deactivate(GAME_TRACKER);
			MainStats_RestartRaceCountLoss();
			Voiceline_ClearTimeStamp();

			// Disable End-Of-Race menu
			GAME_TRACKER->gameMode1 &= ~END_OF_RACE;

			if ((GAME_TRACKER->levelID != MAIN_MENU_LEVEL) && (RaceFlag_IsFullyOnScreen() != 0))
			{
				RaceFlag_BeginTransition(2);
			}
			else if ((GAME_TRACKER->levelID == MAIN_MENU_LEVEL) && (RaceFlag_IsFullyOffScreen() != 0))
			{
				RaceFlag_SetFullyOnScreen();
			}

			DropRain_Reset(GAME_TRACKER);
			GAMEPROG_GetPtrHighScoreTrack();
			MainInit_FinalizeInit(GAME_TRACKER);
			GAMEPAD_GetNumConnected(g_gamepadsPtr);

			boolSoundPaused = 0;
			VehBirth_EngineAudio_AllPlayers();

			// 9 = intro cutscene, 10 = traffic lights, 11 = racing
			if ((u32)GAME_TRACKER->levelID < NITRO_COURT)
			{
				Audio_SetState_Safe(9);
			}
			else if ((u32)(GAME_TRACKER->levelID - NITRO_COURT) < 7)
			{
				Audio_SetState_Safe(10);
			}

			mainGameState = 3;
			GAME_TRACKER->clockEffectEnabled &= 0xfffe;
			break;

		// Main Gameplay Update
		// Makes up all normal interaction with the game
		case 3:
			// if loading, or gameplay interrupted
			if (g_loadingStage != LOAD_IDLE)
			{
				struct GameTracker *gGT;
				int stage;

				if ((RaceFlag_IsFullyOnScreen() == 1) || (GAME_TRACKER->levelID == NAUGHTY_DOG_CRATE) || (pause_state != 0))
				{
					GAME_TRACKER->gameMode1 |= LOADING;
				}

				gGT = GAME_TRACKER;
				stage = g_loadingStage;

				// elapsed milliseconds per frame, locked 32 here
				// impacts speed of flag wave during "loading...", but does not impact speed of flying text
				gGT->elapsedTimeMS = 32;

				// if restarting race
				if (stage == LOAD_RESTART)
				{
					if (RaceFlag_IsFullyOnScreen() == 1)
					{
						// reinitialize world, does not reinitialize pools
						mainGameState = 2;
						g_loadingStage = LOAD_IDLE;
						GAME_TRACKER->gameMode1 &= ~LOADING;
						break;
					}
				}
				// if waiting for checkered flag to cover screen,
				// right before loading the next requested level
				else if (stage == -4)
				{
					if (RaceFlag_IsFullyOnScreen() == 1)
					{
						struct GameTracker *loadGT = GAME_TRACKER;
						u32 add0 = g_loadingAddBitsConfig0;
						u32 rem0 = g_loadingRemBitsConfig0;
						u32 add8 = g_loadingAddBitsConfig8;
						u32 rem8 = g_loadingRemBitsConfig8;

						g_loadingAddBitsConfig0 = 0;
						g_loadingRemBitsConfig0 = 0;
						g_loadingAddBitsConfig8 = 0;
						g_loadingRemBitsConfig8 = 0;

						loadGT->hudFlags &= HUD_FLAG_CLEAR_INTRO_RACE_TITLE_BARS_MASK;

						loadGT->gameMode1 |= add0;
						loadGT->gameMode2 |= add8;
						loadGT->gameMode1 &= ~rem0;
						loadGT->gameMode2 &= ~rem8;

						MainRaceTrack_StartLoad(g_loadingLevIdToLoad);
					}
					else if (RaceFlag_IsFullyOffScreen() == 1)
					{
						RaceFlag_BeginTransition(1);
					}
				}
				// if loading VLC
				else if (stage == LOAD_VLC)
				{
					if (bool_IsLoaded_VlcTable == 1)
					{
						g_loadingStage = LOAD_IDLE;
						mainGameState = 1;
						gGT->gameMode1 &= ~LOADING;
					}
					break;
				}
				// if something is being loaded
				else
				{
					g_loadingStage = LOAD_TenStages(gGT, stage, ptrBigfile1);

					// If just finished loading stage 9
					if (g_loadingStage == LOAD_FINISHED)
					{
						gGT = GAME_TRACKER;
						if ((gGT->levelID == MAIN_MENU_LEVEL) || (gGT->levelID == SCRAPBOOK))
						{
							MainLoadVLC();
							g_loadingStage = LOAD_VLC;
							break;
						}

						g_loadingStage = LOAD_IDLE;
						mainGameState = 1;
						gGT->gameMode1 &= ~LOADING;
						break;
					}
				}
			}

			// =========== Main Game Loop ======================

			if ((-960 < GAME_TRACKER->trafficLightsTimer) && ((GAME_TRACKER->gameMode1 & (START_OF_RACE | PAUSE_ALL)) == 0))
			{
				GAME_TRACKER->trafficLightsTimer -= GAME_TRACKER->elapsedTimeMS;
				if (GAME_TRACKER->trafficLightsTimer < -960)
				{
					GAME_TRACKER->trafficLightsTimer = 0xfffffc40;
				}
			}

			frameCounter++;

#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
			{
				struct NativeReplaySchedulerFrameInfo replayFrameInfo = MainReplayScheduler_FrameInfo(GAME_TRACKER);

				if (NativeReplayScheduler_BeginFrame(&replayFrameInfo) != 0)
				{
					return 0;
				}
				NativeSaveState_BeginFrame();
			}
			{
				struct NativePerfFrameInfo perfFrameInfo = MainPerf_FrameInfo(GAME_TRACKER);

				NativePerf_BeginFrame(&perfFrameInfo);
			}
#endif
			GAMEPAD_ProcessAnyoneVars(g_gamepadsPtr);

			// Start new frame (ClearOTagR)
			MainFrame_ResetDB(GAME_TRACKER, g_gamepadsPtr);

			if ((GAME_TRACKER->boolDemoMode != 0) && (GAME_TRACKER->hudFlags &= HUD_FLAG_CLEAR_RACE_HUD_MASK, g_loadingStage == LOAD_IDLE))
			{
				// 30-second timer within Demo Mode
				GAME_TRACKER->demoCountdownTimer--;

				if (GAME_TRACKER->demoCountdownTimer < 1)
				{
					GAME_TRACKER->boolDemoMode = 0;
					GAME_TRACKER->numPlyrNextGame = 1;
					mainMenuState = MAIN_MENU_TITLE;
					MainRaceTrack_RequestLoad(MAIN_MENU_LEVEL);
				}
				else if (g_gamepadsPtr->anyoneHeldCurr != 0)
				{
					GAME_TRACKER->boolDemoMode = 0;
					MainRaceTrack_RequestLoad(MAIN_MENU_LEVEL);
				}

				if (GAME_TRACKER->numPlyrCurrGame == 1)
				{
					DecalFont_DrawMultiLine(lngStrings[LNG_DEMO_MODE_PRESS_ANY_BUTTON_TO_EXIT], 0x100, 0x23, 0x200, FONT_SMALL, JUSTIFY_CENTER | ORANGE);
				}
				else
				{
					DecalFont_DrawMultiLine(lngStrings[LNG_DEMO_MODE_PRESS_ANY_BUTTON_TO_EXIT], 0x100, 100, 0x200, FONT_SMALL, JUSTIFY_CENTER | ORANGE);
				}
			}

#ifdef CTR_PS2_INTERP60
			/* Snapshot previous 30 Hz visual state before running 30 Hz game logic */
			{
				const int canSnap = (g_loadingStage == LOAD_IDLE) &&
				                    ((GAME_TRACKER->gameMode1 & (LOADING | PAUSE_ALL | GAME_CUTSCENE | MAIN_MENU)) == 0) &&
				                    (ptrActiveMenu == 0) &&
				                    (GAME_TRACKER->level1 != NULL);
				if (canSnap)
				{
					PS2Interp_CaptureSnap(GAME_TRACKER, &s_interpPrev);
				}
				else
				{
					s_interpPrev.valid = 0;
				}
			}
#endif

			if ((GAME_TRACKER->gameMode1 & LOADING) == 0)
			{
#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
				NativePerf_BeginScope(NATIVE_PERF_BUCKET_GAME_LOGIC);
#endif
#if defined(CTR_PS2)
				u32 tLog0 = cpu_ticks();
#endif
				MainFrame_GameLogic(GAME_TRACKER, g_gamepadsPtr);
#if defined(CTR_PS2)
				g_ps2ProfLogicTicks += (u32)(cpu_ticks() - tLog0);
#endif
#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
				NativePerf_EndScope(NATIVE_PERF_BUCKET_GAME_LOGIC);
#endif
			}

			if (GAME_TRACKER->boolDemoMode != 0)
			{
				GAME_TRACKER->hudFlags &= HUD_FLAG_CLEAR_RACE_HUD_MASK;
			}

			// reset vsync calls between drawsync
			GAME_TRACKER->vSync_between_drawSync = 0;

#ifdef CTR_PS2_INTERP60
			{
				const int canInterp = (g_loadingStage == LOAD_IDLE) &&
				                      ((GAME_TRACKER->gameMode1 & (LOADING | PAUSE_ALL | GAME_CUTSCENE | MAIN_MENU)) == 0) &&
				                      (ptrActiveMenu == 0) &&
				                      (GAME_TRACKER->level1 != NULL) &&
				                      s_interpPrev.valid &&
				                      (s_interpPrev.levelID == GAME_TRACKER->levelID);
				if (canInterp)
				{
					g_ps2InterpActive = 1;

					/* Sub-frame A (t = 0.5 midpoint between previous 30 Hz tick and current 30 Hz tick) */
					PS2Interp_ApplyMidpoint(GAME_TRACKER);
					g_ps2InterpSubframe = 1;
					Platform_BeginFrame();
					MainFrame_RenderFrame(GAME_TRACKER, g_gamepadsPtr);
					Platform_EndFrame();
					PS2Interp_RestoreCurr(GAME_TRACKER);

					/* Reset DB for Sub-frame B (exact current 30 Hz tick t = 1.0) */
					MainFrame_ResetDB(GAME_TRACKER, g_gamepadsPtr);
					g_ps2InterpSubframe = 0;
					GAME_TRACKER->vSync_between_drawSync = 0;

					Platform_BeginFrame();
					MainFrame_RenderFrame(GAME_TRACKER, g_gamepadsPtr);
					Platform_EndFrame();
				}
				else
				{
					g_ps2InterpActive = 0;
					g_ps2InterpSubframe = 0;
					Platform_BeginFrame();
					MainFrame_RenderFrame(GAME_TRACKER, g_gamepadsPtr);
					Platform_EndFrame();
				}
			}
#else
#ifdef CTR_NATIVE
			Platform_BeginFrame();
#endif
#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
			NativePerf_BeginScope(NATIVE_PERF_BUCKET_RENDER_FRAME);
#endif
			MainFrame_RenderFrame(GAME_TRACKER, g_gamepadsPtr);
#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
			NativePerf_EndScope(NATIVE_PERF_BUCKET_RENDER_FRAME);
#endif
#ifdef CTR_NATIVE
			Platform_EndFrame();
#endif
#endif

			// if mask is talking in Adventure Hub
			if (boolDraw3D_AdvMask != 0)
			{
				AH_MaskHint_Update();
			}
#if defined(CTR_NATIVE) && defined(CTR_INTERNAL)
			{
				struct NativeReplaySchedulerFrameInfo replayFrameInfo = MainReplayScheduler_FrameInfo(GAME_TRACKER);

				if (NativeReplayScheduler_EndFrame(&replayFrameInfo) != 0)
				{
					return 0;
				}
			}
			{
				struct NativePerfFrameInfo perfFrameInfo = MainPerf_FrameInfo(GAME_TRACKER);

				NativePerf_EndFrame(&perfFrameInfo);
			}
#endif
			break;

#ifndef CTR_NATIVE
		// Left over from demos that timed out and restarted after sitting idle
		case 4:
			MEMPACK_PopState();
			MEMPACK_PopState();
			MEMPACK_PopState();

			CTR_ErrorScreen(0, 0, 0);
			Music_Stop();

			howl_StopAudio(1, 1, 1);
			Bank_DestroyAll();
			howl_Disable();

			GAMEPAD_SetMainMode(g_gamepadsPtr);

			VSync(30);

			mainGameState = 0;
			break;
#endif
		}
	}

#ifndef CTR_NATIVE
	MainKillGame_StopCTR();
#endif
	return 0;
}
