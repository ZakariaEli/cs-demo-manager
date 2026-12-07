#include "icvar.h"
#include "log.h"
#include "ui/mouse_panel.h"

static void OnMouseGraphChanged(CConVar<bool>* convar, CSplitScreenSlot slot, const bool* newValue,
                                const bool* oldValue) {
    SetMousePanelVisible(*newValue);
    Log("Mouse movement & recoil graph %s", *newValue ? "enabled" : "disabled");
}

static CConVar<bool> csdm_mouse_graph(
    "csdm_mouse_graph", FCVAR_RELEASE,
    "Draws a compact 2D mouse movement and recoil-control trail for the spectated player. Needs "
    "csdm_buttons_overlay 1. 0 to hide it, 1 to show it.",
    false, OnMouseGraphChanged);

static void OnMouseGraphRangeChanged(CConVar<float>* convar, CSplitScreenSlot slot, const float* newValue,
                                     const float* oldValue) {
    SetMousePanelRange(*newValue);
    Log("Mouse graph range set to %g deg/tick", *newValue);
}

static CConVar<float> csdm_mouse_graph_range(
    "csdm_mouse_graph_range", FCVAR_RELEASE,
    "Maximum view angle delta in degrees per tick shown at the edge of the mouse movement graph (1 to 15).",
    4.0f, true, 1.0f, true, 15.0f, OnMouseGraphRangeChanged);
