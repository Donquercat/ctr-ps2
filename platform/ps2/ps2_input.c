/*
 * PlayStation 2 controller driver via PS2SDK libpad.
 * Replaces platform/native_input.c (SDL3) while preserving exact PS1 DualShock
 * packet layout (status, id, buttons[2], analog[4]) expected by CTR GAMEPAD.
 */

#include <platform/native_input.h>
#include <platform/native_log.h>

#include <macros.h>
#include "psx/libpad.h"

#include <libpad.h>
#include <string.h>

#define PS2_INPUT_MAX_PORTS         2
#define PS2_INPUT_PAD_PACKET_BYTES  8
#define PS2_INPUT_PAD_DIGITAL       0x41
#define PS2_INPUT_PAD_ANALOG        0x73
#define PS2_INPUT_PAD_DISCONNECT    0xff
#define PS2_INPUT_STATE_MAGIC       0x49525443
#define PS2_INPUT_STATE_VERSION     1

/* libpad requires 256-byte DMA buffers aligned to 64 bytes */
static char s_padBuf[PS2_INPUT_MAX_PORTS][256] __attribute__((aligned(64)));

global_variable u8 *s_padSlotData[PS2_INPUT_MAX_PORTS];
global_variable struct PlatformInputPadSnapshot s_snapshots[PLATFORM_INPUT_PAD_COUNT];
global_variable struct PlatformInputPadSnapshot s_installedSnapshots[PLATFORM_INPUT_PAD_COUNT];
global_variable s32 s_installedSnapshotsActive = 0;
global_variable s32 s_padInitialized = 0;
global_variable s32 s_portOpened[PS2_INPUT_MAX_PORTS];
/* DualShock 2 init state machine: 0=unconfigured, 1=mode sent, 2=actAlign sent, 3=ready */
global_variable s32 s_portConfigStep[PS2_INPUT_MAX_PORTS];

extern s32 g_padCommEnable;

internal void PS2Input_MakeDisconnected(struct PlatformInputPadSnapshot *snap)
{
	snap->connected = 0;
	snap->status = PS2_INPUT_PAD_DISCONNECT;
	snap->id = PS2_INPUT_PAD_DISCONNECT;
	snap->buttons[0] = 0xff;
	snap->buttons[1] = 0xff;
	snap->analog[0] = 0x80;
	snap->analog[1] = 0x80;
	snap->analog[2] = 0x80;
	snap->analog[3] = 0x80;
	memset(snap->reserved, 0, sizeof(snap->reserved));
}

internal void PS2Input_WritePacket(u8 *dst, const struct PlatformInputPadSnapshot *snap)
{
	if ((dst == NULL) || (snap == NULL))
	{
		return;
	}

	dst[0] = snap->status;
	dst[1] = snap->id;
	dst[2] = snap->buttons[0];
	dst[3] = snap->buttons[1];
	dst[4] = snap->analog[0];
	dst[5] = snap->analog[1];
	dst[6] = snap->analog[2];
	dst[7] = snap->analog[3];
}

internal void PS2Input_WriteBus(void)
{
	for (s32 port = 0; port < PS2_INPUT_MAX_PORTS; port++)
	{
		if (s_padSlotData[port] != NULL)
		{
			PS2Input_WritePacket(s_padSlotData[port], &s_snapshots[port]);
		}
	}
}

internal void PS2Input_StepDualShockConfig(int port)
{
	if (s_portConfigStep[port] == 0)
	{
		int modes = padInfoMode(port, 0, PAD_MODETABLE, -1);
		if (modes > 0)
		{
			for (int i = 0; i < modes; i++)
			{
				if (padInfoMode(port, 0, PAD_MODETABLE, i) == 7)
				{
					/* Switch DualShock 2 to analog mode (ID 0x73) once */
					padSetMainMode(port, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_UNLOCK);
					s_portConfigStep[port] = 1;
					return;
				}
			}
		}
		/* Digital-only pad */
		s_portConfigStep[port] = 3;
		return;
	}

	if (s_portConfigStep[port] == 1)
	{
		if (padInfoAct(port, 0, -1, 0) > 0)
		{
			static char actAlign[6] = {0, 1, 0xff, 0xff, 0xff, 0xff};
			padSetActAlign(port, 0, actAlign);
			s_portConfigStep[port] = 2;
			return;
		}
		s_portConfigStep[port] = 3;
		return;
	}

	if (s_portConfigStep[port] == 2)
	{
		s_portConfigStep[port] = 3;
	}
}

int Platform_InputInit(void)
{
	if (s_padInitialized)
	{
		return 1;
	}

	for (s32 i = 0; i < PLATFORM_INPUT_PAD_COUNT; i++)
	{
		PS2Input_MakeDisconnected(&s_snapshots[i]);
	}

	padInit(0);

	for (s32 port = 0; port < PS2_INPUT_MAX_PORTS; port++)
	{
		s_portConfigStep[port] = 0;
		s_portOpened[port] = (padPortOpen(port, 0, s_padBuf[port]) != 0) ? 1 : 0;
	}

	s_padInitialized = 1;
	PS2Input_WriteBus();
	return 1;
}

void Platform_InputShutdown(void)
{
	if (!s_padInitialized)
	{
		return;
	}

	for (s32 port = 0; port < PS2_INPUT_MAX_PORTS; port++)
	{
		if (s_portOpened[port])
		{
			padPortClose(port, 0);
			s_portOpened[port] = 0;
		}
	}

	padEnd();
	s_padInitialized = 0;
}

void Platform_InputUpdate(void)
{
	if (!s_padInitialized)
	{
		return;
	}

	if (s_installedSnapshotsActive)
	{
		for (s32 i = 0; i < PLATFORM_INPUT_PAD_COUNT; i++)
		{
			s_snapshots[i] = s_installedSnapshots[i];
		}
		PS2Input_WriteBus();
		return;
	}

	for (s32 port = 0; port < PS2_INPUT_MAX_PORTS; port++)
	{
		struct padButtonStatus buttons;
		int state;

		if (!s_portOpened[port])
		{
			PS2Input_MakeDisconnected(&s_snapshots[port]);
			continue;
		}

		state = padGetState(port, 0);
		if ((state == PAD_STATE_DISCONN) || (state == PAD_STATE_ERROR))
		{
			s_portConfigStep[port] = 0;
			PS2Input_MakeDisconnected(&s_snapshots[port]);
			continue;
		}

		if ((state != PAD_STATE_STABLE) && (state != PAD_STATE_FINDCTP1))
		{
			/* Pad is busy executing a mode/act command — keep previous snapshot without resetting config! */
			continue;
		}

		if (s_portConfigStep[port] < 3)
		{
			PS2Input_StepDualShockConfig(port);
			continue;
		}

		if (padRead(port, 0, &buttons) != 0)
		{
			/* DualShock 2 button bitfield matches PS1 active-low wire format! */
			u16 rawBtns = buttons.btns;
			int modeId = padInfoMode(port, 0, PAD_MODECURID, 0);

			s_snapshots[port].connected = 1;
			s_snapshots[port].status = 0;
			s_snapshots[port].id = (modeId == 7) ? PS2_INPUT_PAD_ANALOG : PS2_INPUT_PAD_DIGITAL;
			s_snapshots[port].buttons[0] = (u8)(rawBtns & 0xff);
			s_snapshots[port].buttons[1] = (u8)((rawBtns >> 8) & 0xff);
			s_snapshots[port].analog[0] = buttons.rjoy_h;
			s_snapshots[port].analog[1] = buttons.rjoy_v;
			s_snapshots[port].analog[2] = buttons.ljoy_h;
			s_snapshots[port].analog[3] = buttons.ljoy_v;
		}
		else
		{
			PS2Input_MakeDisconnected(&s_snapshots[port]);
		}
	}

	PS2Input_WriteBus();
}

void Platform_InputControllerAdded(int deviceIndex)
{
	(void)deviceIndex;
}

void Platform_InputControllerRemoved(int instanceId)
{
	(void)instanceId;
}

int Platform_InputCycleKeyboardController(void)
{
	return 0;
}

int Platform_InputCycleGamepadController(void)
{
	return 0;
}

const char *Platform_InputGetGamepadName(int player)
{
	if ((player >= 0) && (player < PS2_INPUT_MAX_PORTS) && s_snapshots[player].connected)
	{
		return "PS2 DualShock 2";
	}
	return "Disconnected";
}

void Platform_InputPadInit(int slot, unsigned char *padData)
{
	if ((slot < 0) || (slot >= PS2_INPUT_MAX_PORTS))
	{
		return;
	}

	s_padSlotData[slot] = padData;
	PS2Input_WriteBus();
}

int Platform_InputPadGetState(int port)
{
	s32 physicalSlot = (port >> 4) & 1;
	s32 tap = port & 3;

	if ((tap != 0) || (physicalSlot < 0) || (physicalSlot >= PS2_INPUT_MAX_PORTS))
	{
		return PadStateDiscon;
	}

	return s_snapshots[physicalSlot].connected ? PadStateStable : PadStateDiscon;
}

void Platform_InputPadVibrate(int port, unsigned char *table, int len)
{
	s32 physicalSlot = (port >> 4) & 1;
	s32 tap = port & 3;
	char actDirect[6] = {0, 0, 0, 0, 0, 0};

	if ((tap != 0) || (physicalSlot < 0) || (physicalSlot >= PS2_INPUT_MAX_PORTS) || (table == NULL) || (len <= 0))
	{
		return;
	}

	if (s_portConfigStep[physicalSlot] < 3)
	{
		return;
	}

	actDirect[0] = table[0] ? 1 : 0;
	actDirect[1] = (len > 1) ? (char)table[1] : 0;
	padSetActDirect(physicalSlot, 0, actDirect);
}

int Platform_InputCapturePadSnapshots(struct PlatformInputPadSnapshot *dst, int count)
{
	if ((dst == NULL) || (count < PLATFORM_INPUT_PAD_COUNT))
	{
		return 0;
	}

	for (s32 i = 0; i < PLATFORM_INPUT_PAD_COUNT; i++)
	{
		dst[i] = s_snapshots[i];
	}

	return PLATFORM_INPUT_PAD_COUNT;
}

int Platform_InputInstallPadSnapshots(const struct PlatformInputPadSnapshot *src, int count)
{
	if ((src == NULL) || (count < PLATFORM_INPUT_PAD_COUNT))
	{
		return 0;
	}

	for (s32 i = 0; i < PLATFORM_INPUT_PAD_COUNT; i++)
	{
		s_installedSnapshots[i] = src[i];
	}

	s_installedSnapshotsActive = 1;
	Platform_InputUpdate();
	return PLATFORM_INPUT_PAD_COUNT;
}

void Platform_InputClearInstalledPadSnapshots(void)
{
	s_installedSnapshotsActive = 0;
}

int Platform_InputGetStateSize(void)
{
	return (int)sizeof(s_snapshots);
}

int Platform_InputCaptureState(void *dst, int dstSize)
{
	if ((dst == NULL) || (dstSize < (int)sizeof(s_snapshots)))
	{
		return 0;
	}

	memcpy(dst, s_snapshots, sizeof(s_snapshots));
	return 1;
}

int Platform_InputRestoreState(const void *src, int srcSize)
{
	if ((src == NULL) || (srcSize < (int)sizeof(s_snapshots)))
	{
		return 0;
	}

	memcpy(s_snapshots, src, sizeof(s_snapshots));
	PS2Input_WriteBus();
	return 1;
}
