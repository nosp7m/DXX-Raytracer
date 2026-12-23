/*
 *
 * Gamepad / controller loader.
 *
 * This module reads a "controller.map" text file from the working directory
 * and applies it to the game's existing raw-SDL joystick binding table
 * (kc_joystick[]), and forces the joystick control mode on. It also converts
 * controller buttons into synthetic key events for menu/UI navigation.
 *
 * The mapping is purely file-driven: no menu/UI is added.
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pstypes.h"
#include "playsave.h"
#include "kconfig.h"
#include "key.h"
#include "game.h"
#include "window.h"
#include "event.h"
#include "logger.h"

// ---------------------------------------------------------------------------
// Logical control names -> kc_joystick[] slot index
// kc_joystick is authored in kconfig.c with fixed meanings (see its table).
// We only override the "primary" slot for each logical control.
// ---------------------------------------------------------------------------

typedef struct ctrl_map_slot {
	const char *name;		// name used in controller.map
	int kc_index;			// primary kc_joystick[] slot
	int is_axis;			// 1 = BT_JOY_AXIS, 0 = BT_JOY_BUTTON
	int invert_slot;		// paired BT_INVERT slot, -1 if none
} ctrl_map_slot;

static const ctrl_map_slot ctrl_slots[] = {
	{ "pitch",       13, 1, 14 },
	{ "turn",        15, 1, 16 },
	{ "slide_lr",    17, 1, 18 },
	{ "slide_ud",    19, 1, 20 },
	{ "bank",        21, 1, 22 },
	{ "throttle",    23, 1, 24 },

	{ "fire_primary",   0, 0, -1 },
	{ "fire_secondary", 1, 0, -1 },
	{ "accelerate",     2, 0, -1 },
	{ "reverse",        3, 0, -1 },
	{ "fire_flare",     4, 0, -1 },
	{ "slide_on",       5, 0, -1 },
	{ "slide_left",     6, 0, -1 },
	{ "slide_right",    7, 0, -1 },
	{ "slide_up",       8, 0, -1 },
	{ "slide_down",     9, 0, -1 },
	{ "bank_on",       10, 0, -1 },
	{ "bank_left",     11, 0, -1 },
	{ "bank_right",    12, 0, -1 },
	{ "rear_view",     25, 0, -1 },
	{ "drop_bomb",     26, 0, -1 },
	{ "automap",       27, 0, -1 },
	{ "cycle_primary", 44, 0, -1 },
	{ "cycle_secondary",45, 0, -1 },
};
#define NUM_CTRL_SLOTS (sizeof(ctrl_slots) / sizeof(ctrl_slots[0]))

// Menu-navigation button bindings (raw SDL1.2 joystick button indices).
static int menu_left_btn  = -1;
static int menu_right_btn = -1;
static int menu_up_btn    = -1;
static int menu_down_btn  = -1;
static int menu_enter_btn = -1;
static int menu_back_btn  = -1;

// When 1 (controller.map "debug = 1"), every button/axis/hat firing is logged
// so the user can enumerate the pad's actual SDL1.2 indices.
static int controller_debug_enabled = 0;

// ---------------------------------------------------------------------------
// File parsing helpers
// ---------------------------------------------------------------------------

static void trim(char *s)
{
	char *e;
	while (*s == ' ' || *s == '\t') s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
		*--e = 0;
}

// Parse one "name = value" (numeric) line. Returns -1 on failure, else 1.
static int parse_int_line(char *line, char *name_out, size_t name_sz, int *value_out)
{
	char *eq;

	trim(line);
	if (line[0] == 0 || line[0] == '#' || line[0] == ';')
		return 0;	// blank / comment

	eq = strchr(line, '=');
	if (!eq)
		return 0;

	*eq = 0;
	trim(line);
	trim(eq + 1);

	snprintf(name_out, name_sz, "%s", line);
	*value_out = atoi(eq + 1);
	return 1;
}

// ---------------------------------------------------------------------------
// Apply parsed value to a logical control
// ---------------------------------------------------------------------------

static void set_axis_slot(const ctrl_map_slot *slot, int value)
{
	if (slot->invert_slot >= 0)
	{
		kc_joystick[slot->invert_slot].value = 0;	// not inverted by default
		PlayerCfg.KeySettings[1][slot->invert_slot] = 0;
	}
	kc_joystick[slot->kc_index].value = (ubyte)value;
	PlayerCfg.KeySettings[1][slot->kc_index] = (ubyte)value;
}

static void set_button_slot(const ctrl_map_slot *slot, int value)
{
	kc_joystick[slot->kc_index].value = (ubyte)value;
	PlayerCfg.KeySettings[1][slot->kc_index] = (ubyte)value;
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

int controller_menu_nav(int button, int is_down)
{
	// Only translate when a menu window is on top (not during active flight).
	window *front = window_get_front();
	if (!front || front == Game_wind)
		return 0;

	// Only while joystick control is active (so we don't hijack pure-keyboard play).
	if (!(PlayerCfg.ControlType & CONTROL_USING_JOYSTICK))
		return 0;

	int keycode = 0;
	if      (button == menu_up_btn)    keycode = KEY_UP;
	else if (button == menu_down_btn)  keycode = KEY_DOWN;
	else if (button == menu_left_btn)  keycode = KEY_LEFT;
	else if (button == menu_right_btn) keycode = KEY_RIGHT;
	else if (button == menu_enter_btn) keycode = KEY_ENTER;
	else if (button == menu_back_btn)  keycode = KEY_ESC;
	else
		return 0;

	// Synthesize a key command / release event. The engine's event_key_get()
	// casts the payload to { event_type type; int keycode; }.
	struct { event_type type; int keycode; } ke;
	ke.type  = is_down ? EVENT_KEY_COMMAND : EVENT_KEY_RELEASE;
	ke.keycode = keycode;
	event_send((d_event *)&ke);
	return 1;
}

void controller_init(void)
{
	FILE *fp;
	char line[256];

	fp = fopen("controller.map", "r");	if (!fp)
	{
		RT_LOG(RT_LOGSERVERITY_MEDIUM, "controller: no 'controller.map' in working dir; leaving joystick bindings as-is.\n");
		return;
	}

	RT_LOG(RT_LOGSERVERITY_MEDIUM, "controller: loading 'controller.map'\n");

	while (fgets(line, sizeof(line), fp))
	{
		char name[128];
		int value;
		if (parse_int_line(line, name, sizeof(name), &value) <= 0)
			continue;

		// Menu navigation bindings
		if      (!strcmp(name, "menu_up"))    menu_up_btn    = value;
		else if (!strcmp(name, "menu_down"))  menu_down_btn  = value;
		else if (!strcmp(name, "menu_left"))  menu_left_btn  = value;
		else if (!strcmp(name, "menu_right")) menu_right_btn = value;
		else if (!strcmp(name, "menu_enter")) menu_enter_btn = value;
		else if (!strcmp(name, "menu_back"))  menu_back_btn  = value;
		else if (!strcmp(name, "debug"))      controller_debug_enabled = value ? 1 : 0;
		else
		{
			// Flight control binding
			size_t i;
			for (i = 0; i < NUM_CTRL_SLOTS; i++)
			{
				if (!strcmp(name, ctrl_slots[i].name))
				{
					if (ctrl_slots[i].is_axis)
						set_axis_slot(&ctrl_slots[i], value);
					else
						set_button_slot(&ctrl_slots[i], value);
					break;
				}
			}
		}
	}

	fclose(fp);

	// Force joystick control mode so the bindings above take effect.
	PlayerCfg.ControlType |= CONTROL_USING_JOYSTICK;

	RT_LOG(RT_LOGSERVERITY_MEDIUM, "controller: applied. To change, edit 'controller.map'.\n");
}

// One-time diagnostic: log every button/hat press/release so the user can
// identify which raw button number each physical control is.
void controller_debug_button(int button, int state)
{
	if (!controller_debug_enabled)
		return;
	RT_LOGF(RT_LOGSERVERITY_MEDIUM,
		"controller: button %d %s\n",
		button, state ? "down" : "up");
}

// One-time diagnostic: log every axis movement so the user can identify which
// raw axis number each physical stick/trigger is.
void controller_debug_axis(int axis, int value)
{
	if (!controller_debug_enabled)
		return;
	RT_LOGF(RT_LOGSERVERITY_MEDIUM, "controller: axis %d = %d\n", axis, value);
}
