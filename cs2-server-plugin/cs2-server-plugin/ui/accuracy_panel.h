#pragma once

#include <cstdint>

// Two panels, each one can be moved and resized in the game:
//  - the accuracy graph: the speed of the spectated player over the last seconds, the weapon's accuracy limit and a marker
//    for every bullet fired (X = fired above the limit, filled circle = fired at or below it);
//  - the mouse graph: where the player's aim went over the last seconds, with the bullets on that path, to study
//    how good players control the recoil.
//
// The data side builds on every platform. The drawing side is Windows only for now (ImGui drawn by the plugin).

void SetAccuracyPanelVisible(bool visible);
bool IsAccuracyPanelVisible();

// Accuracy limit in units per second: 34% of the weapon's maximum speed (AK-47 215 -> 73, M4A1-S 225 -> 77).
void SetAccuracyLimit(float limit);

// Number of demo ticks the speed is averaged over.
void SetAccuracySmoothingTicks(float ticks);

void SetMouseTraceVisible(bool visible);
bool IsMouseTraceVisible();

// Zoom of the mouse graph in pixels per degree (at 1080p).
void SetMouseTraceScale(float pixelsPerDegree);

// Called from the game thread for every frame of the spectated player. Only the first call of each demo tick adds a
// speed sample. `buttons` is an InputBitMask_t value, a rising edge of the attack button counts as a shot while the
// ammo can't be read.
void AccuracyPanelAddPosition(int tick, float x, float y, uint64_t buttons);

// Called after AccuracyPanelAddPosition with the weapon the player holds and the bullets left in its magazine. A
// magazine that loses bullets while the weapon stays the same means bullets were fired, one shot per bullet, which
// includes every bullet of a spray. Once this has been called, clicks no longer count as shots.
void AccuracyPanelAddAmmo(int tick, int weaponId, int clip);

// The player's view angles in degrees, once per frame like the other feeds.
void AccuracyPanelAddAngles(int tick, float pitch, float yaw);

// Forgets everything, on a seek, a player change or when a panel is switched on.
void AccuracyPanelReset();

#ifdef _WIN32
#include "imgui.h"

// Draws the visible panels. keys* is the keys panel: the places the panels start at, until the user moves them.
// `scale` is the resolution based scale times the user's overlay scale, `opacity` the background opacity.
void DrawAccuracyPanels(ImVec2 keysPosition, ImVec2 keysSize, ImVec2 displaySize, float scale, float opacity);

// A panel stops being clickable when the whole overlay is hidden.
void AccuracyPanelsHide();

// Mouse handling, called before the keys panel's own: they return true when the panels used the event.
bool AccuracyPanelsHandleMouseDown(float x, float y);
bool AccuracyPanelsHandleMouseMove(float x, float y, bool isLeftButtonHeld);
bool AccuracyPanelsHandleMouseUp(float x, float y);
void AccuracyPanelsCancelDrag();
bool AccuracyPanelsIsMouseBusy();
#endif
