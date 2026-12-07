#pragma once

// Standalone Mic Icon & Voice Picker: a small draggable mic icon independent of csdm_ui. Clicking it opens a compact
// list of players (grouped by CT / T) so you can mute or unmute anyone while using CS2's built-in demoui.

void SetVoicePickerVisible(bool visible);
bool IsVoicePickerVisible();

#ifdef _WIN32
#include "imgui.h"

void DrawVoicePickerPanel(ImVec2 displaySize, float scale, float opacity);

bool VoicePickerHandleMouseDown(float x, float y);
bool VoicePickerHandleMouseMove(float x, float y, bool isLeftButtonHeld);
bool VoicePickerHandleMouseUp(float x, float y);
void VoicePickerCancelDrag();
bool VoicePickerIsMouseBusy();
#endif
