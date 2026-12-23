/*
 *
 * Gamepad / controller support loader.
 *
 * Reads a "controller.map" text file from the working directory and applies
 * it to the game's existing raw-SDL joystick binding table (kc_joystick[]).
 * It also forces the joystick control mode on and provides menu/UI
 * navigation by translating mapped controller buttons into synthetic key
 * events while a menu window is on top.
 *
 * This adds no menu/UI of its own - it is file-driven only.
 *
 */

#ifndef _CONTROLLER_H
#define _CONTROLLER_H

// Load "controller.map" from the working directory and apply it.
// Idempotent; safe to call more than once.
void controller_init(void);

// If the given joystick button maps to a menu-navigation action AND a menu
// window is currently on top, send a synthetic key event and return 1.
// Otherwise return 0 (caller sends the normal joystick event).
int controller_menu_nav(int button, int is_down);

// One-time diagnostic, only active when controller.map sets "debug = 1".
// Logs each button/hat/axis that fires so the user can enumerate the actual
// SDL1.2 indices of their pad and tune controller.map.
void controller_debug_button(int button, int state);
void controller_debug_axis(int axis, int value);

#endif /* _CONTROLLER_H */
