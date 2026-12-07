#include "ui/voice_picker_panel.h"

#include <atomic>

namespace {
std::atomic<bool> isVoicePickerVisible{true};
}

void SetVoicePickerVisible(bool visible) { isVoicePickerVisible = visible; }

bool IsVoicePickerVisible() { return isVoicePickerVisible; }

#ifdef _WIN32

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "maths.h"
#include "overlay.h"
#include "overlay_palette.h"
#include "playback_overlay_state.h"
#include "player_voices.h"
#include "ui/playback_controls.h"

namespace {

struct PickerRect {
    float x0, y0, x1, y1;
    bool Contains(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};

enum PickerActionKind {
    ACTION_ALL,
    ACTION_NONE,
    ACTION_TOGGLE_SLOT,
};

struct PickerRowHitbox {
    PickerRect rect;
    PickerActionKind kind;
    int slot;
};

std::atomic<float> pickerFracX{0.96f};
std::atomic<float> pickerFracY{0.38f};
std::atomic<bool> isPopupOpen{false};
std::atomic<bool> isDraggingIcon{false};
bool hasDraggedFar = false;

std::mutex hitboxMutex;
PickerRect iconRect = {};
PickerRect popupRect = {};
std::vector<PickerRowHitbox> rowHitboxes;

std::atomic<float> pubDispW{0.f};
std::atomic<float> pubDispH{0.f};
float dragStartMouseX = 0.f;
float dragStartMouseY = 0.f;
float dragOffsetX = 0.f;
float dragOffsetY = 0.f;

void DrawMicGlyph(ImDrawList* drawList, ImVec2 center, float size, ImU32 color) {
    float w = size * 0.28f;
    float h = size * 0.44f;
    // Capsule body
    drawList->AddRectFilled(ImVec2(center.x - w, center.y - h * 0.75f), ImVec2(center.x + w, center.y + h * 0.25f),
                            color, w);
    // U-shaped cradle
    float arcR = w * 1.45f;
    drawList->PathArcTo(ImVec2(center.x, center.y - h * 0.05f), arcR, 0.1f, 3.04f, 12);
    drawList->PathStroke(color, 0, size * 0.085f);
    // Stand + base
    float stemTop = center.y - h * 0.05f + arcR;
    float stemBot = stemTop + size * 0.16f;
    drawList->AddLine(ImVec2(center.x, stemTop), ImVec2(center.x, stemBot), color, size * 0.085f);
    drawList->AddLine(ImVec2(center.x - w * 0.9f, stemBot), ImVec2(center.x + w * 0.9f, stemBot), color,
                      size * 0.085f);
}

void ApplyPickerAction(const PickerRowHitbox& hit) {
    if (hit.kind == ACTION_ALL) {
        SetListenVoiceMask(UINT32_MAX, UINT32_MAX);
    } else if (hit.kind == ACTION_NONE) {
        SetListenVoiceMask(0, 0);
    } else if (hit.kind == ACTION_TOGGLE_SLOT) {
        uint32_t bitLow = 0, bitHigh = 0;
        GetVoiceSlotBit(hit.slot, &bitLow, &bitHigh);
        SetListenVoiceMask(voiceMaskLow ^ bitLow, voiceMaskHigh ^ bitHigh);
    }
}

}  // namespace

bool VoicePickerHandleMouseDown(float x, float y) {
    if (!isVoicePickerVisible) {
        return false;
    }

    std::lock_guard<std::mutex> lock(hitboxMutex);
    if (iconRect.Contains(x, y)) {
        isDraggingIcon = true;
        hasDraggedFar = false;
        dragStartMouseX = x;
        dragStartMouseY = y;
        dragOffsetX = x - iconRect.x0;
        dragOffsetY = y - iconRect.y0;
        return true;
    }

    if (isPopupOpen && popupRect.Contains(x, y)) {
        for (const PickerRowHitbox& hit : rowHitboxes) {
            if (hit.rect.Contains(x, y)) {
                ApplyPickerAction(hit);
                break;
            }
        }
        return true;
    }

    if (isPopupOpen) {
        isPopupOpen = false;
    }
    return false;
}

bool VoicePickerHandleMouseMove(float x, float y, bool isLeftButtonHeld) {
    if (!isDraggingIcon) {
        return false;
    }
    if (!isLeftButtonHeld) {
        isDraggingIcon = false;
        return false;
    }

    if (fabsf(x - dragStartMouseX) > 4.f || fabsf(y - dragStartMouseY) > 4.f) {
        hasDraggedFar = true;
    }

    if (!hasDraggedFar) {
        return true;
    }

    float dw = pubDispW;
    float dh = pubDispH;
    if (dw <= 0.f || dh <= 0.f) {
        return true;
    }

    PickerRect r;
    {
        std::lock_guard<std::mutex> lock(hitboxMutex);
        r = iconRect;
    }
    float w = r.x1 - r.x0;
    float h = r.y1 - r.y0;
    float nx = ClampToRange(x - dragOffsetX, 0.f, (std::max)(0.f, dw - w));
    float ny = ClampToRange(y - dragOffsetY, 0.f, (std::max)(0.f, dh - h));
    pickerFracX = (nx + w * 0.5f) / dw;
    pickerFracY = (ny + h * 0.5f) / dh;
    return true;
}

bool VoicePickerHandleMouseUp(float x, float y) {
    (void)x;
    (void)y;
    if (!isDraggingIcon) {
        return false;
    }
    isDraggingIcon = false;
    if (!hasDraggedFar) {
        isPopupOpen = !isPopupOpen;
    }
    return true;
}

void VoicePickerCancelDrag() { isDraggingIcon = false; }

bool VoicePickerIsMouseBusy() {
    if (isDraggingIcon) {
        return true;
    }
    float x, y;
    if (!isVoicePickerVisible || !OverlayGetCursorPositionInWindow(&x, &y)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(hitboxMutex);
    return iconRect.Contains(x, y) || (isPopupOpen && popupRect.Contains(x, y));
}

void DrawVoicePickerPanel(ImVec2 displaySize, float scale, float opacity) {
    if (!isVoicePickerVisible || displaySize.x <= 0.f || displaySize.y <= 0.f) {
        std::lock_guard<std::mutex> lock(hitboxMutex);
        iconRect = {};
        popupRect = {};
        rowHitboxes.clear();
        return;
    }

    pubDispW = displaySize.x;
    pubDispH = displaySize.y;

    PlaybackPlayer playersCopy[playbackMaxPlayers];
    int playerCount = 0;
    {
        std::lock_guard<std::mutex> lock(playbackPlayersMutex);
        playerCount = std::clamp(playbackPlayerCount, 0, playbackMaxPlayers);
        if (playerCount > 0) {
            memcpy(playersCopy, playbackPlayers, sizeof(PlaybackPlayer) * playerCount);
        }
    }

    uint32_t maskLow = voiceMaskLow;
    uint32_t maskHigh = voiceMaskHigh;
    int enabledCount = 0;
    for (int i = 0; i < playerCount; i++) {
        if (IsVoiceSlotEnabled(maskLow, maskHigh, playersCopy[i].slot)) {
            enabledCount++;
        }
    }

    float iconW = 54.f * scale;
    float iconH = 34.f * scale;
    float ix = ClampToRange(pickerFracX * displaySize.x - iconW * 0.5f, 0.f, displaySize.x - iconW);
    float iy = ClampToRange(pickerFracY * displaySize.y - iconH * 0.5f, 0.f, displaySize.y - iconH);

    bool hovered = VoicePickerIsMouseBusy();
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    ImVec2 iMin(ix, iy), iMax(ix + iconW, iy + iconH);

    drawList->AddRectFilled(iMin, iMax,
                            ImGui::ColorConvertFloat4ToU32(ToBackgroundColor(overlayPanelBackgroundColor, opacity)),
                            8.f * scale);
    drawList->AddRect(iMin, iMax,
                      (isPopupOpen || hovered) ? overlayActiveBorderColor.ToU32() : overlayBorderColor.ToU32(),
                      8.f * scale, 0, 1.5f * scale);

    ImU32 white = overlayTextColor.ToU32();
    ImU32 muted = overlayMutedTextColor.ToU32();
    ImU32 green = IM_COL32(74, 222, 128, 255);
    ImU32 red = IM_COL32(244, 63, 94, 255);

    DrawMicGlyph(drawList, ImVec2(ix + 16.f * scale, iy + iconH * 0.5f), 20.f * scale,
                 enabledCount > 0 ? green : red);

    char countText[16];
    snprintf(countText, sizeof(countText), "%d", enabledCount);
    float fontSize = ImGui::GetFontSize() * scale;
    ImVec2 countSize = ImGui::GetFont()->CalcTextSizeA(fontSize * 0.95f, FLT_MAX, 0.f, countText);
    drawList->AddText(ImGui::GetFont(), fontSize * 0.95f,
                      ImVec2(ix + 31.f * scale, iy + (iconH - countSize.y) * 0.5f), white, countText);

    std::vector<PickerRowHitbox> newHits;
    PickerRect newPopup = {};

    if (isPopupOpen) {
        float rowH = 22.f * scale;
        float pad = 10.f * scale;
        float popW = 210.f * scale;
        int totalRows = 1 + (playerCount > 0 ? playerCount : 1);
        float popH = pad * 2 + totalRows * rowH + 8.f * scale;

        float px = ix - popW - 6.f * scale;
        if (px < 0.f) {
            px = ix + iconW + 6.f * scale;
        }
        px = ClampToRange(px, 0.f, displaySize.x - popW);
        float py = ClampToRange(iy, 0.f, displaySize.y - popH);

        newPopup = {px, py, px + popW, py + popH};
        drawList->AddRectFilled(ImVec2(px, py), ImVec2(px + popW, py + popH),
                                ImGui::ColorConvertFloat4ToU32(ToBackgroundColor(overlayPanelBackgroundColor, 0.92f)),
                                8.f * scale);
        drawList->AddRect(ImVec2(px, py), ImVec2(px + popW, py + popH), overlayBorderColor.ToU32(), 8.f * scale, 0,
                          1.5f * scale);

        float curY = py + pad;
        float halfW = (popW - pad * 2 - 6.f * scale) * 0.5f;

        // ALL / NONE buttons
        PickerRect allR = {px + pad, curY, px + pad + halfW, curY + rowH - 2.f * scale};
        PickerRect noneR = {allR.x1 + 6.f * scale, curY, px + popW - pad, curY + rowH - 2.f * scale};
        drawList->AddRectFilled(ImVec2(allR.x0, allR.y0), ImVec2(allR.x1, allR.y1), overlayIdleColor.ToU32(),
                                4.f * scale);
        drawList->AddRectFilled(ImVec2(noneR.x0, noneR.y0), ImVec2(noneR.x1, noneR.y1), overlayIdleColor.ToU32(),
                                4.f * scale);
        drawList->AddText(ImGui::GetFont(), fontSize * 0.85f, ImVec2(allR.x0 + 8.f * scale, allR.y0 + 3.f * scale),
                          white, "ALL ON");
        drawList->AddText(ImGui::GetFont(), fontSize * 0.85f, ImVec2(noneR.x0 + 8.f * scale, noneR.y0 + 3.f * scale),
                          muted, "MUTE ALL");
        newHits.push_back({allR, ACTION_ALL, -1});
        newHits.push_back({noneR, ACTION_NONE, -1});
        curY += rowH + 4.f * scale;

        if (playerCount == 0) {
            drawList->AddText(ImGui::GetFont(), fontSize * 0.85f, ImVec2(px + pad, curY + 2.f * scale), muted,
                              "No players yet");
        } else {
            // Draw CT first, then T, then others
            const int teams[3] = {playbackTeamCT, playbackTeamT, 0};
            for (int t = 0; t < 3; t++) {
                for (int i = 0; i < playerCount; i++) {
                    const PlaybackPlayer& p = playersCopy[i];
                    if (t < 2 ? (p.team != teams[t]) : (p.team == playbackTeamCT || p.team == playbackTeamT)) {
                        continue;
                    }
                    bool on = IsVoiceSlotEnabled(maskLow, maskHigh, p.slot);
                    PickerRect rr = {px + pad, curY, px + popW - pad, curY + rowH - 2.f * scale};
                    ImU32 teamCol = p.team == playbackTeamCT ? overlayCounterTerroristColor.ToU32()
                                                             : (p.team == playbackTeamT ? overlayTerroristColor.ToU32() : muted);
                    float boxS = 11.f * scale;
                    ImVec2 boxMin(rr.x0 + 2.f * scale, rr.y0 + (rowH - 2.f * scale - boxS) * 0.5f);
                    ImVec2 boxMax(boxMin.x + boxS, boxMin.y + boxS);
                    drawList->AddRect(boxMin, boxMax, on ? green : muted, 3.f * scale, 0, 1.5f * scale);
                    if (on) {
                        drawList->AddRectFilled(ImVec2(boxMin.x + 2.5f * scale, boxMin.y + 2.5f * scale),
                                                ImVec2(boxMax.x - 2.5f * scale, boxMax.y - 2.5f * scale), green,
                                                2.f * scale);
                    }
                    drawList->AddText(ImGui::GetFont(), fontSize * 0.85f,
                                      ImVec2(boxMax.x + 7.f * scale, rr.y0 + 2.f * scale), on ? teamCol : muted, p.name);
                    newHits.push_back({rr, ACTION_TOGGLE_SLOT, p.slot});
                    curY += rowH;
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(hitboxMutex);
        iconRect = {ix, iy, ix + iconW, iy + iconH};
        popupRect = newPopup;
        rowHitboxes.swap(newHits);
    }
}

#endif
