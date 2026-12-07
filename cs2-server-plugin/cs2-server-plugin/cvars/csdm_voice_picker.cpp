#include "icvar.h"
#include "log.h"
#include "ui/voice_picker_panel.h"

static void OnVoicePickerChanged(CConVar<bool>* convar, CSplitScreenSlot slot, const bool* newValue,
                                 const bool* oldValue) {
    SetVoicePickerVisible(*newValue);
    Log("Voice picker icon %s", *newValue ? "enabled" : "disabled");
}

static CConVar<bool> csdm_voice_picker(
    "csdm_voice_picker", FCVAR_RELEASE,
    "Draws a standalone draggable mic icon to mute/unmute players without opening csdm_ui. 0 to hide, 1 to show.",
    true, OnVoicePickerChanged);
