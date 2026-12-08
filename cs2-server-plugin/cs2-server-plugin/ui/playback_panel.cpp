#include "playback_panel.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>

#include "imgui.h"
#include "maths.h"
#include "overlay_palette.h"
#include "playback_controls.h"
#include "playback_match_timeline.h"
#include "playback_state.h"
#include "playback_timeline.h"
#include "playback_widgets.h"
#include "ui/accuracy_panel.h"

constexpr float playbackPanelSizeScale = 1.05f;

static_assert(overlayPanelBackgroundColor.alpha == (int)(overlayDefaultBackgroundOpacity * 255.f + 0.5f),
              "The default background opacity must match the palette");

static ImVec2 lastPanelPosition;
static ImVec2 lastPanelSize;
static float customUiScale = 1.0f;
static bool isResizingUi = false;
static float resizeUiStartX = 0.f;
static float resizeUiStartScale = 1.0f;

static std::atomic<bool> hasRequestedPlacement{false};
static std::atomic<float> requestedFractionX{playbackPanelDefaultFractionX};
static std::atomic<float> requestedFractionY{playbackPanelDefaultFractionY};
static std::atomic<float> drawnFractionX{playbackPanelDefaultFractionX};
static std::atomic<float> drawnFractionY{playbackPanelDefaultFractionY};

static int selectedWeaponIndex = 0;

struct WeaponPreset {
    const char* label;
    float limit;
};

constexpr WeaponPreset weaponPresets[] = {
    {"AK-47 (73)", 73.f},
    {"M4A1-S (77)", 77.f},
    {"M4A4 (77)", 77.f},
    {"AWP (34)", 34.f},
    {"Deagle (78)", 78.f},
    {"USP-S (82)", 82.f},
};
constexpr int weaponPresetCount = sizeof(weaponPresets) / sizeof(weaponPresets[0]);

static const TimelineKill* FindDeathToSeekTo(const PlaybackTimeline& timeline, int tick, uint64_t victimSteamId,
                                             bool forward) {
    const TimelineKill* best = NULL;
    int bestTick = 0;
    int margin = playbackTickrate;
    for (const TimelineKill& kill : timeline.kills) {
        if (victimSteamId != 0 && kill.victimSteamId != victimSteamId) {
            continue;
        }
        int seekTick = GetKillSeekTick(kill);
        if (forward) {
            if (seekTick > tick + margin && (best == NULL || seekTick < bestTick)) {
                best = &kill;
                bestTick = seekTick;
            }
        } else {
            if (seekTick < tick - margin && (best == NULL || seekTick > bestTick)) {
                best = &kill;
                bestTick = seekTick;
            }
        }
    }
    return best;
}

void MovePlaybackPanelTo(float fractionX, float fractionY) {
    requestedFractionX = ClampToRange(fractionX, 0.f, 1.f);
    requestedFractionY = ClampToRange(fractionY, 0.f, 1.f);
    hasRequestedPlacement = true;
}


static int lastDrawnFrame = -1;

bool GetPlaybackPanelRect(ImVec2* position, ImVec2* size) {
    if (lastDrawnFrame != ImGui::GetFrameCount()) {
        return false;
    }
    *position = lastPanelPosition;
    *size = lastPanelSize;
    return true;
}

void GetPlaybackPanelPlacement(float* fractionX, float* fractionY) {
    *fractionX = hasRequestedPlacement ? requestedFractionX.load() : drawnFractionX.load();
    *fractionY = hasRequestedPlacement ? requestedFractionY.load() : drawnFractionY.load();
}

PlaybackPanelActions DrawPlaybackPanel(const PlaybackPanelState& state, const PlaybackTimeline& timeline) {
    PlaybackPanelActions actions = {};

    ImGuiIO& io = ImGui::GetIO();
    ImVec2 displaySize = io.DisplaySize;
    if (displaySize.x <= 0.f || displaySize.y <= 0.f) {
        return actions;
    }

    float displayScale = displaySize.y / 1080.f * state.scale;
    float scale = displayScale * playbackPanelSizeScale * customUiScale;
    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::PushFont(NULL, style.FontSizeBase * scale);
    float fontSize = ImGui::GetFontSize();
    float controlHeight = 32.f * scale;
    float spacing = 7.f * scale;
    float padding = 12.f * scale;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.f * scale, (controlHeight - fontSize) * 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing, spacing));

    float backgroundOpacity = GetShownBackgroundOpacity(state);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ToBackgroundColor(overlayPanelBackgroundColor, backgroundOpacity * 0.35f));
    ImVec4 borderCol = overlayBorderColor.ToVec4();
    borderCol.w *= 0.45f;
    ImGui::PushStyleColor(ImGuiCol_Border, borderCol);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ToBackgroundColor(overlayMenuBackgroundColor, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(28, 33, 42, 210));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(46, 54, 68, 230));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(64, 74, 92, 255));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(28, 33, 42, 210));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(46, 54, 68, 230));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(64, 74, 92, 255));

    ImVec2 pivot = ImVec2(0.5f, 1.f);
    if (hasRequestedPlacement) {
        ImVec2 pos = ImVec2(requestedFractionX * displaySize.x, requestedFractionY * displaySize.y);
        ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
        hasRequestedPlacement = false;
    } else {
        ImGui::SetNextWindowPos(
            ImVec2(displaySize.x * playbackPanelDefaultFractionX, displaySize.y * playbackPanelDefaultFractionY),
            ImGuiCond_Once, pivot);
    }

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoNav;

    if (ImGui::Begin("csdm_playback", NULL, flags)) {
        lastPanelPosition = ImGui::GetWindowPos();
        lastDrawnFrame = ImGui::GetFrameCount();
        lastPanelSize = ImGui::GetWindowSize();
        drawnFractionX = (lastPanelPosition.x + lastPanelSize.x * 0.5f) / displaySize.x;
        drawnFractionY = (lastPanelPosition.y + lastPanelSize.y) / displaySize.y;

        float contentWidth = ClampToRange(displaySize.x * 0.68f * customUiScale, 720.f * scale, displaySize.x - 40.f);

        // Row 1: Pause | < Death | < Kill | Kill > | Death > | [x] Only my kills | Weapon (Limit) | 0.05x 0.1x 0.5x 1x 2x
        if (ImGui::Button(state.isPaused ? "Play" : "Pause", ImVec2(0.f, controlHeight))) {
            AddAction(actions, MakeAction(PLAYBACK_ACTION_TOGGLE_PAUSE));
        }

        const TimelineKill* prevDeath = FindDeathToSeekTo(timeline, state.tick, state.spectatedSteamId, false);
        const TimelineKill* prevKill = FindKillToSeekTo(timeline, state.tick, state.spectatedSteamId, false);
        const TimelineKill* nextKill = FindKillToSeekTo(timeline, state.tick, state.spectatedSteamId, true);
        const TimelineKill* nextDeath = FindDeathToSeekTo(timeline, state.tick, state.spectatedSteamId, true);

        ImGui::SameLine();
        if (ImGui::Button("< Death", ImVec2(0.f, controlHeight)) && prevDeath != NULL) {
            AddKillSeekAction(actions, *prevDeath);
        }
        ImGui::SameLine();
        if (ImGui::Button("< Kill", ImVec2(0.f, controlHeight)) && prevKill != NULL) {
            AddKillSeekAction(actions, *prevKill);
        }
        ImGui::SameLine();
        if (ImGui::Button("Kill >", ImVec2(0.f, controlHeight)) && nextKill != NULL) {
            AddKillSeekAction(actions, *nextKill);
        }
        ImGui::SameLine();
        if (ImGui::Button("Death >", ImVec2(0.f, controlHeight)) && nextDeath != NULL) {
            AddKillSeekAction(actions, *nextDeath);
        }

        ImGui::SameLine(0.f, spacing * 2.f);
        bool onlyMine = state.isRoundTimelineSpectatedOnly;
        if (ImGui::Checkbox("Only my kills and deaths", &onlyMine)) {
            AddAction(actions, MakeAction(PLAYBACK_ACTION_TOGGLE_ROUND_TIMELINE_SPECTATED_ONLY));
        }

        ImGui::SameLine(0.f, spacing * 1.5f);
        ImGui::SetNextItemWidth(115.f * scale);
        if (ImGui::BeginCombo("##weapon_limit", weaponPresets[selectedWeaponIndex].label)) {
            for (int w = 0; w < weaponPresetCount; w++) {
                bool isSel = (w == selectedWeaponIndex);
                if (ImGui::Selectable(weaponPresets[w].label, isSel)) {
                    selectedWeaponIndex = w;
                    SetAccuracyLimit(weaponPresets[w].limit);
                }
                if (isSel) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }

        const float quickSpeeds[] = {0.05f, 0.1f, 0.5f, 1.f, 2.f};
        const char* quickLabels[] = {"0.05x", "0.1x", "0.5x", "1x", "2x"};
        ImGui::SameLine(0.f, spacing * 1.5f);
        for (int qs = 0; qs < 5; qs++) {
            if (qs > 0) ImGui::SameLine(0.f, 4.f * scale);
            bool isCur = fabsf(state.speed - quickSpeeds[qs]) < 0.02f;
            if (isCur) {
                ImGui::PushStyleColor(ImGuiCol_Border, overlayTerroristColor.ToVec4());
            }
            if (ImGui::Button(quickLabels[qs], ImVec2(0.f, controlHeight))) {
                PlaybackAction act = MakeAction(PLAYBACK_ACTION_SET_SPEED);
                act.speed = quickSpeeds[qs];
                AddAction(actions, act);
            }
            if (isCur) {
                ImGui::PopStyleColor();
            }
        }

        // Row 2: Round X · 0:15 · tick 966
        int roundNum = RoundAtTick(timeline, state.tick);
        int elapsedSec = (state.tick < 0 ? 0 : state.tick) / playbackTickrate;
        char statusLine[96];
        if (roundNum > 0) {
            snprintf(statusLine, sizeof(statusLine), "Round %d  ·  %d:%02d  ·  tick %d", roundNum, elapsedSec / 60,
                     elapsedSec % 60, state.tick);
        } else {
            snprintf(statusLine, sizeof(statusLine), "%d:%02d  ·  tick %d", elapsedSec / 60, elapsedSec % 60, state.tick);
        }
        ImGui::TextColored(overlayMutedTextColor.ToVec4(), "%s", statusLine);

        // Row 3: Match timeline (R1/R2... dividers, green kills, red deaths, small white dots for other kills)
        if (state.totalTicks > 0) {
            DrawMatchTimeline(state, timeline, actions, contentWidth, scale);
        } else {
            ImGui::Dummy(ImVec2(contentWidth, 24.f * scale));
        }

        // Bottom-right corner resize grip
        ImVec2 winMin = ImGui::GetWindowPos();
        ImVec2 winMax = ImVec2(winMin.x + ImGui::GetWindowSize().x, winMin.y + ImGui::GetWindowSize().y);
        float grip = 16.f * scale;
        ImVec2 mouse = io.MousePos;
        bool overGrip = mouse.x >= winMax.x - grip && mouse.x <= winMax.x && mouse.y >= winMax.y - grip && mouse.y <= winMax.y;
        if (overGrip && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            isResizingUi = true;
            resizeUiStartX = mouse.x;
            resizeUiStartScale = customUiScale;
        }
        if (isResizingUi) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                customUiScale = ClampToRange(resizeUiStartScale + (mouse.x - resizeUiStartX) / 400.f, 0.65f, 1.8f);
            } else {
                isResizingUi = false;
            }
        }
        ImDrawList* wdl = ImGui::GetWindowDrawList();
        ImU32 gripCol = (overGrip || isResizingUi) ? overlayTextColor.ToU32() : overlayMutedTextColor.ToU32();
        float g = 9.f * scale;
        wdl->AddLine(ImVec2(winMax.x - g - 3.f * scale, winMax.y - 3.f * scale),
                     ImVec2(winMax.x - 3.f * scale, winMax.y - g - 3.f * scale), gripCol, 1.5f * scale);
    }
    ImGui::End();

    ImGui::PopStyleColor(9);
    ImGui::PopStyleVar(7);
    ImGui::PopFont();

    return actions;
}
