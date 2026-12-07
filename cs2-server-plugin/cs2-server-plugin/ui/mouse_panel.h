#pragma once

#include <cstdint>

// Mouse movement & recoil control widget: plots per-tick view angle deltas (delta yaw, delta pitch) of the spectated
// player as a 2D trail, highlighting ticks where the player is firing so recoil compensation is visible.
//
// The data side builds on every platform. The drawing side is Windows only for now (ImGui drawn by the plugin).

void SetMousePanelVisible(bool visible);
bool IsMousePanelVisible();

// Maximum degrees per tick shown at the edge of the 2D plot (default 4.0 deg/tick).
void SetMousePanelRange(float maxDegreesPerTick);

// Called from the game thread for the spectated player. Only the first call of each demo tick records a delta sample.
void MousePanelAddSample(int tick, float pitch, float yaw, uint64_t buttons);

// Forgets everything, on a seek, a player change or when the panel is switched on.
void MousePanelReset();

#ifdef _WIN32
#include "imgui.h"

void DrawMousePanel(ImVec2 anchorPosition, ImVec2 anchorSize, ImVec2 displaySize, float scale, float opacity);

bool MousePanelHandleMouseDown(float x, float y);
bool MousePanelHandleMouseMove(float x, float y, bool isLeftButtonHeld);
bool MousePanelHandleMouseUp(float x, float y);
void MousePanelCancelDrag();
bool MousePanelIsMouseBusy();
#endif
