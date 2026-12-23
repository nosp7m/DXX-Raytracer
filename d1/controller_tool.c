/*
 * controller.exe -- interactive gamepad (controller.map) configurator.
 *
 * A tiny console utility that runs in the same folder as descent1.exe. It
 * enumerates the first SDL1.2 joystick (the same library the game uses, so
 * the raw button/axis/hat numbers it reports are exactly what controller.map
 * needs), walks through each in-game action, asks you to press the
 * corresponding controller input, and on successful completion writes a new
 * controller.map. If you quit with Ctrl+C, it exits WITHOUT touching
 * controller.map.
 *
 * Build: part of the same CMake project (target "controller"), linking the
 * static SDL1.2 library + DirectInput/winmm, so it needs no extra DLLs of its
 * own -- it uses the same system APIs as the game.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SDL re-defines "main" on Win32; undef it so we keep a normal console main. */
#include <SDL.h>
#undef main

/* ------------------------------------------------------------------------- */

#define AXIS_TRIGGER  10000   /* |axis value| above this = a "press" */
#define AXIS_CENTER    2048   /* |axis value| below this = released/center */
#define POLL_MS          15

static volatile LONG g_stop = 0;   /* set by the Ctrl+C handler (another thread) */

static BOOL WINAPI ctrl_handler(DWORD type)
{
	if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
		InterlockedExchange(&g_stop, 1);   /* request clean abort */
		return TRUE;                       /* don't kill the process yet */
	}
	return FALSE;
}

typedef enum { AT_AXIS, AT_BUTTON } actype_t;

typedef struct action
{
	const char *name;      /* key written to controller.map */
	actype_t    type;      /* expect a stick axis, or a button/hat */
	const char *prompt;    /* text shown to the user */
} action_t;

static const action_t actions[] =
{
	{ "turn",            AT_AXIS,   "move the LEFT stick LEFT/RIGHT" },
	{ "pitch",           AT_AXIS,   "move the LEFT stick UP/DOWN" },
	{ "slide_lr",        AT_AXIS,   "move the RIGHT stick LEFT/RIGHT" },
	{ "slide_ud",        AT_AXIS,   "move the RIGHT stick UP/DOWN" },
	{ "accelerate",      AT_BUTTON, "press a button for FORWARD THRUST" },
	{ "reverse",         AT_BUTTON, "press a button for REVERSE THRUST" },
	{ "fire_primary",    AT_BUTTON, "press a button for FIRE PRIMARY weapon" },
	{ "fire_secondary",  AT_BUTTON, "press a button for FIRE SECONDARY weapon" },
	{ "cycle_primary",   AT_BUTTON, "press a button for CYCLE PRIMARY weapon" },
	{ "cycle_secondary", AT_BUTTON, "press a button for CYCLE SECONDARY weapon" },
	{ "fire_flare",      AT_BUTTON, "press a button for DROP FLARE" },
	{ "drop_bomb",       AT_BUTTON, "press a button for DROP BOMB" },
	{ "menu_up",         AT_BUTTON, "press the control for MENU UP" },
	{ "menu_down",       AT_BUTTON, "press the control for MENU DOWN" },
	{ "menu_left",       AT_BUTTON, "press the control for MENU LEFT" },
	{ "menu_right",      AT_BUTTON, "press the control for MENU RIGHT" },
	{ "menu_enter",      AT_BUTTON, "press the button for MENU CONFIRM (Enter)" },
	{ "menu_back",       AT_BUTTON, "press the button for MENU CANCEL (Esc)" },
};
#define NUM_ACTIONS (sizeof(actions) / sizeof(actions[0]))

static SDL_Joystick *joy = NULL;
static int naxes = 0, nbuttons = 0, nhats = 0;
static int hat_base = 0;     /* the game maps the D-pad hat to buttons AFTER
                                the regular buttons: hat_base = n_buttons */

/* Map an SDL hat value to the engine's hat button offset:
   +0=UP, +1=RIGHT, +2=DOWN, +3=LEFT (see the game's joy_hat_handler). */
static int hat_offset(Uint8 hat)
{
	if (hat == SDL_HAT_UP)    return 0;
	if (hat == SDL_HAT_RIGHT) return 1;
	if (hat == SDL_HAT_DOWN)  return 2;
	if (hat == SDL_HAT_LEFT)  return 3;
	/* diagonal: prefer horizontal, then vertical */
	if (hat & SDL_HAT_RIGHT)  return 1;
	if (hat & SDL_HAT_LEFT)   return 3;
	if (hat & SDL_HAT_UP)     return 0;
	return 2;   /* DOWN */
}

/* Wait until every axis has returned to center (so a fresh press is caught). */
static void wait_axes_center(void)
{
	while (!g_stop) {
		SDL_JoystickUpdate();
		int any = 0;
		for (int i = 0; i < naxes; i++) {
			int v = SDL_JoystickGetAxis(joy, i);
			if (v < 0) v = -v;
			if (v >= AXIS_CENTER) { any = 1; break; }
		}
		if (!any)
			return;
		Sleep(POLL_MS);
	}
}

/* Wait until every button is released and the hat is centered. */
static void wait_buttons_clear(void)
{
	while (!g_stop) {
		SDL_JoystickUpdate();
		int any = 0;
		for (int i = 0; i < nbuttons; i++)
			if (SDL_JoystickGetButton(joy, i)) { any = 1; break; }
		if (!any && SDL_JoystickGetHat(joy, 0) == SDL_HAT_CENTERED)
			return;
		Sleep(POLL_MS);
	}
}

/* Detect a stick axis being pushed; returns the axis index, or -1 on abort. */
static int detect_axis(void)
{
	wait_axes_center();
	if (g_stop)
		return -1;
	for (;;) {
		if (g_stop)
			return -1;
		SDL_JoystickUpdate();
		for (int i = 0; i < naxes; i++) {
			int v = SDL_JoystickGetAxis(joy, i);
			int a = v < 0 ? -v : v;
			if (a >= AXIS_TRIGGER)
				return i;   /* fresh press after centering */
		}
		Sleep(POLL_MS);
	}
}

/* Detect a button press or a D-pad (hat) press; returns the button index
   (hat directions are turned into the engine's hat-button number), or -1. */
static int detect_button(void)
{
	wait_buttons_clear();
	if (g_stop)
		return -1;
	for (;;) {
		if (g_stop)
			return -1;
		SDL_JoystickUpdate();
		for (int i = 0; i < nbuttons; i++)
			if (SDL_JoystickGetButton(joy, i))
				return i;
		Uint8 hat = SDL_JoystickGetHat(joy, 0);
		if (hat != SDL_HAT_CENTERED)
			return hat_base + hat_offset(hat);
		Sleep(POLL_MS);
	}
}

int main(int argc, char **argv)
{
	static int bind[NUM_ACTIONS];
	int i, rc = 0;
	int monitor = 0;

	if (argc > 1 && (strcmp(argv[1], "-m") == 0 ||
	                 strcmp(argv[1], "--monitor") == 0 ||
	                 strcmp(argv[1], "/m") == 0))
		monitor = 1;

	(void)rc;

	if (!SetConsoleCtrlHandler(ctrl_handler, TRUE)) {
		fprintf(stderr, "warning: could not install Ctrl+C handler.\n");
	}

	printf("\n");
	printf("=== DXX-Raytracer controller configurator ===\n");
	printf("Runs the SAME SDL 1.2 joystick as descent1.exe, so the numbers\n");
	printf("recorded here match controller.map exactly.\n\n");

	if (SDL_Init(SDL_INIT_JOYSTICK) < 0) {
		fprintf(stderr, "Could not init SDL joystick: %s\n", SDL_GetError());
		return 1;
	}

	if (SDL_NumJoysticks() < 1) {
		fprintf(stderr, "No controller found. Plug in the 8BitDo and try again.\n");
		SDL_Quit();
		return 1;
	}

	joy = SDL_JoystickOpen(0);
	if (!joy) {
		fprintf(stderr, "Could not open controller: %s\n", SDL_GetError());
		SDL_Quit();
		return 1;
	}
	/* Ensure joystick events/state tracking are enabled so the poll calls
	   (SDL_JoystickGetButton/Axis/Hat) report live device state. */
	SDL_JoystickEventState(SDL_ENABLE);

	naxes    = SDL_JoystickNumAxes(joy);
	nbuttons = SDL_JoystickNumButtons(joy);
	nhats    = SDL_JoystickNumHats(joy);
	hat_base = nbuttons;   /* engine maps the first hat to buttons nbuttons.. */

	printf("Controller: %s\n", SDL_JoystickName(0));
	printf("           %d axes, %d buttons, %d hats (%d banks of buttons).\n",
	       naxes, nbuttons, nhats, hat_base);
	printf("\nFor each action, press the input you want to bind.\n");
	printf("  * Stick moves are used for the flight-analogue actions.\n");
	printf("  * Buttons AND the D-pad can be used for the action/menu binds.\n");
	printf("Press Ctrl+C at any time to exit WITHOUT saving controller.map.\n\n");

	if (monitor) {
		Sint16 prev_axis[32];
		Uint8   prev_btn[32];
		Uint8   prev_hat = SDL_HAT_CENTERED;
		int     k;
		printf("--- LIVE INPUT MONITOR (Ctrl+C to exit) ---\n");
		printf("Watch the values move as you press each physical control;\n");
		printf("an input the pad exposes will move/show a number here.\n\n");
		for (k = 0; k < 32; k++) { prev_axis[k] = 0; prev_btn[k] = 0; }
		while (!g_stop) {
			SDL_JoystickUpdate();
			for (k = 0; k < naxes; k++) {
				Sint16 v = SDL_JoystickGetAxis(joy, k);
				if (v < 0) v = -v;
				if (v != prev_axis[k]) {
					prev_axis[k] = v;
					if (v >= AXIS_TRIGGER)
						printf("axis %d = %d\n", k, SDL_JoystickGetAxis(joy, k));
				}
			}
			for (k = 0; k < nbuttons; k++) {
				Uint8 b = SDL_JoystickGetButton(joy, k);
				if (b != prev_btn[k]) {
					prev_btn[k] = b;
					if (b)
						printf("button %d down\n", k);
					else
						printf("button %d up\n", k);
				}
			}
			{
				Uint8 h = SDL_JoystickGetHat(joy, 0);
				if (h != prev_hat) {
					prev_hat = h;
					if (h != SDL_HAT_CENTERED)
						printf("hat(button %d..%d) direction\n",
						       hat_base, hat_base + 3);
				}
			}
			Sleep(30);
		}
		printf("\nMonitor closed. controller.map was NOT modified.\n");
		rc = 0;
		goto done;
	}

	for (i = 0; i < (int)NUM_ACTIONS; i++) {
		int hit = -1;
		printf("[%2d/%2d] %-16s : %s\n", i + 1, (int)NUM_ACTIONS,
		       actions[i].name, actions[i].prompt);
		printf("      waiting for input (release any held input first) ...\n");

		if (actions[i].type == AT_AXIS)
			hit = detect_axis();
		else
			hit = detect_button();

		if (hit < 0) {
			printf("\nAborted by Ctrl+C. controller.map was NOT updated.\n");
			rc = 1;
			goto done;
		}
		bind[i] = hit;
		if (actions[i].type == AT_AXIS)
			printf("      -> axis %d recorded\n", hit);
		else
			printf("      -> button %d recorded%s\n", hit,
			       hit >= hat_base ? " (D-pad hat)" : "");
	}

	/* ---- everything captured: write controller.map ------------------ */
	{
		FILE *fp = fopen("controller.map", "w");
		if (!fp) {
			fprintf(stderr, "Could not open controller.map for writing.\n");
			rc = 1;
			goto done;
		}
		fprintf(fp, "# controller.map -- generated by controller.exe\n");
		fprintf(fp, "# Edit by hand and re-run controller.exe to rebuild.\n\n");

		fprintf(fp, "# ---- flight analogue (sticks) ----\n");
		for (i = 0; i < (int)NUM_ACTIONS; i++) {
			if (actions[i].type == AT_AXIS)
				fprintf(fp, "%-16s = %d\n", actions[i].name, bind[i]);
		}
		fprintf(fp, "\n# ---- flight buttons ----\n");
		for (i = 0; i < (int)NUM_ACTIONS; i++) {
			if (actions[i].type == AT_BUTTON) {
				const char *name = actions[i].name;
				if (strncmp(name, "menu_", 5) == 0)
					continue;   /* menu handled below */
				fprintf(fp, "%-16s = %d\n", name, bind[i]);
			}
		}
		fprintf(fp, "\n# ---- menu / UI navigation ----\n");
		for (i = 0; i < (int)NUM_ACTIONS; i++) {
			if (actions[i].type == AT_BUTTON)
				if (strncmp(actions[i].name, "menu_", 5) == 0)
					fprintf(fp, "%-16s = %d\n", actions[i].name, bind[i]);
		}
		fclose(fp);
		printf("\ncontroller.map written to the current folder.\n");
		printf("Copy it next to descent1.exe if needed, then launch the game.\n");
		rc = 0;
	}

done:
	SDL_JoystickClose(joy);
	SDL_Quit();
	return rc;
}
