#pragma once

#include <cstdint>

// Accuracy graph: the speed of the spectated player over the last seconds, the weapon's accuracy limit, and separate
// markers for each fired bullet (X = fired too fast, O = fired accurately, green ring = hit, red dot = damage taken).
//
// The data side builds on every platform. The drawing side is Windows only for now (ImGui drawn by the plugin).

void SetAccuracyPanelVisible(bool visible);
bool IsAccuracyPanelVisible();

// Accuracy limit in units per second: 34% of the weapon's maximum speed (AK-47 215 -> 73, M4A1-S 225 -> 77).
void SetAccuracyLimit(float limit);

// Number of demo ticks the speed is averaged over.
void SetAccuracySmoothingTicks(float ticks);

// Called from the game thread for every frame of the spectated player. Only the first call of each demo tick adds a
// speed sample. Mouse clicks are no longer counted as shots.
void AccuracyPanelAddPosition(int tick, float x, float y, uint64_t buttons);

// Called after AccuracyPanelAddPosition with the weapon the player holds and the bullets left in its magazine. A
// magazine that loses bullets while the weapon stays the same means bullets were fired.
void AccuracyPanelAddAmmo(int tick, int weaponId, int clip);

// Called with the player's health, current burst shots fired, and round damage dealt to detect hits and damage taken.
void AccuracyPanelAddCombat(int tick, int health, int shotsFired, float roundDamageDealt);

// Forgets everything, on a seek, a player change or when the panel is switched on.
void AccuracyPanelReset();

#ifdef _WIN32
#include "imgui.h"

void DrawAccuracyPanel(ImVec2 anchorPosition, ImVec2 anchorSize, ImVec2 displaySize, float scale, float opacity);

bool AccuracyPanelHandleMouseDown(float x, float y);
bool AccuracyPanelHandleMouseMove(float x, float y, bool isLeftButtonHeld);
bool AccuracyPanelHandleMouseUp(float x, float y);
void AccuracyPanelCancelDrag();
bool AccuracyPanelIsMouseBusy();
#endif
