#include "ui/mouse_panel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <vector>

#include "maths.h"

namespace {

constexpr int HISTORY_TICKS = 128;
constexpr int MAX_GAP_TICKS = 32;
constexpr uint64_t BUTTON_ATTACK = 0x1;

struct MouseDeltaSample {
    int tick;
    float deltaYaw;    // Positive = mouse moved right
    float deltaPitch;  // Positive = mouse pulled down
    bool isFiring;
};

std::mutex mouseDataMutex;
std::deque<MouseDeltaSample> rawDeltas;
std::deque<MouseDeltaSample> deltaSamples;
bool hasLastAngles = false;
int lastSampleTick = 0;
float lastPitch = 0.f;
float lastYaw = 0.f;

std::atomic<bool> isMouseVisible{false};
std::atomic<float> mouseRangeDegrees{1.5f};

float NormalizeAngleDelta(float delta) {
    while (delta > 180.f) {
        delta -= 360.f;
    }
    while (delta < -180.f) {
        delta += 360.f;
    }
    return delta;
}

void ClearMouseLocked() {
    rawDeltas.clear();
    deltaSamples.clear();
    hasLastAngles = false;
    lastSampleTick = 0;
}

}  // namespace

void SetMousePanelVisible(bool visible) {
    isMouseVisible = visible;
    MousePanelReset();
}

bool IsMousePanelVisible() { return isMouseVisible; }

void SetMousePanelRange(float maxDegreesPerTick) {
    mouseRangeDegrees = ClampToRange(maxDegreesPerTick, 1.0f, 15.0f);
}

void MousePanelReset() {
    std::lock_guard<std::mutex> lock(mouseDataMutex);
    ClearMouseLocked();
}

void MousePanelAddSample(int tick, float pitch, float yaw, uint64_t buttons) {
    std::lock_guard<std::mutex> lock(mouseDataMutex);

    if (hasLastAngles && tick == lastSampleTick) {
        return;
    }

    if (hasLastAngles) {
        int elapsedTicks = tick - lastSampleTick;
        if (elapsedTicks < 0 || elapsedTicks > MAX_GAP_TICKS) {
            ClearMouseLocked();
        } else {
            float dYaw = -NormalizeAngleDelta(yaw - lastYaw);
            float dPitch = pitch - lastPitch;
            bool isFiring = (buttons & BUTTON_ATTACK) != 0;

            rawDeltas.push_back({tick, dYaw, dPitch, isFiring});
            while (rawDeltas.size() > 3) {
                rawDeltas.pop_front();
            }
            // 3-tick rolling average to remove 64-tick network quantization jitter.
            float sumYaw = 0.f, sumPitch = 0.f;
            for (const MouseDeltaSample& r : rawDeltas) {
                sumYaw += r.deltaYaw;
                sumPitch += r.deltaPitch;
            }
            float n = (float)rawDeltas.size();
            deltaSamples.push_back({tick, sumYaw / n, sumPitch / n, isFiring});
            while (!deltaSamples.empty() && tick - deltaSamples.front().tick > HISTORY_TICKS) {
                deltaSamples.pop_front();
            }
        }
    }

    hasLastAngles = true;
    lastSampleTick = tick;
    lastPitch = pitch;
    lastYaw = yaw;
}

#ifdef _WIN32

#include "overlay.h"
#include "overlay_palette.h"

namespace {

constexpr float MOUSE_RESIZE_GRIP = 16.f;

std::atomic<bool> hasMouseCustomPos{false};
std::atomic<float> mouseCustomFracX{0.25f};
std::atomic<float> mouseCustomFracY{0.75f};
std::atomic<float> mouseBaseSize{190.f};

std::atomic<bool> isDraggingMouse{false};
std::atomic<bool> isResizingMouse{false};

std::atomic<float> mousePubLeft{0.f};
std::atomic<float> mousePubTop{0.f};
std::atomic<float> mousePubWidth{0.f};
std::atomic<float> mousePubHeight{0.f};
std::atomic<float> mousePubScale{1.f};
std::atomic<float> mousePubDispW{0.f};
std::atomic<float> mousePubDispH{0.f};

float mouseDragOffsetX = 0.f;
float mouseDragOffsetY = 0.f;
float mouseResizeStartX = 0.f;
float mouseResizeStartY = 0.f;
float mouseResizeStartSize = 190.f;

bool IsInsideMousePanel(float x, float y) {
    float l = mousePubLeft;
    float t = mousePubTop;
    float w = mousePubWidth;
    float h = mousePubHeight;
    return w > 0.f && x >= l && x <= l + w && y >= t && y <= t + h;
}

bool IsInsideMouseGrip(float x, float y) {
    float l = mousePubLeft;
    float t = mousePubTop;
    float w = mousePubWidth;
    float h = mousePubHeight;
    float grip = MOUSE_RESIZE_GRIP * mousePubScale;
    return w > 0.f && x >= l + w - grip && x <= l + w && y >= t + h - grip && y <= t + h;
}

void AddMouseLabel(ImDrawList* drawList, ImVec2 position, float fontSize, ImU32 color, const char* text) {
    drawList->AddText(ImGui::GetFont(), fontSize, position, color, text);
}

ImU32 WithAlpha(ImU32 color, float alphaFactor) {
    ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
    c.w = ClampToRange(c.w * alphaFactor, 0.f, 1.f);
    return ImGui::ColorConvertFloat4ToU32(c);
}

}  // namespace

bool MousePanelHandleMouseDown(float x, float y) {
    if (!isMouseVisible || !IsInsideMousePanel(x, y)) {
        return false;
    }
    if (IsInsideMouseGrip(x, y)) {
        isResizingMouse = true;
        mouseResizeStartX = x;
        mouseResizeStartY = y;
        mouseResizeStartSize = mouseBaseSize;
        return true;
    }
    isDraggingMouse = true;
    mouseDragOffsetX = x - mousePubLeft;
    mouseDragOffsetY = y - mousePubTop;
    return true;
}

bool MousePanelHandleMouseMove(float x, float y, bool isLeftButtonHeld) {
    if (!isDraggingMouse && !isResizingMouse) {
        return false;
    }
    if (!isLeftButtonHeld) {
        isDraggingMouse = false;
        isResizingMouse = false;
        return false;
    }

    float dw = mousePubDispW;
    float dh = mousePubDispH;
    float s = mousePubScale > 0.01f ? mousePubScale.load() : 1.f;
    if (dw <= 0.f || dh <= 0.f) {
        return true;
    }

    if (isResizingMouse) {
        float delta = std::max((x - mouseResizeStartX) / s, (y - mouseResizeStartY) / s);
        mouseBaseSize = ClampToRange(mouseResizeStartSize + delta, 130.f, 420.f);
        return true;
    }

    float w = mousePubWidth;
    float h = mousePubHeight;
    float nx = ClampToRange(x - mouseDragOffsetX, 0.f, std::max(0.f, dw - w));
    float ny = ClampToRange(y - mouseDragOffsetY, 0.f, std::max(0.f, dh - h));
    hasMouseCustomPos = true;
    mouseCustomFracX = (nx + w * 0.5f) / dw;
    mouseCustomFracY = (ny + h * 0.5f) / dh;
    return true;
}

bool MousePanelHandleMouseUp(float x, float y) {
    (void)x;
    (void)y;
    if (!isDraggingMouse && !isResizingMouse) {
        return false;
    }
    isDraggingMouse = false;
    isResizingMouse = false;
    return true;
}

void MousePanelCancelDrag() {
    isDraggingMouse = false;
    isResizingMouse = false;
}

bool MousePanelIsMouseBusy() {
    if (isDraggingMouse || isResizingMouse) {
        return true;
    }
    float x, y;
    return isMouseVisible && OverlayGetCursorPositionInWindow(&x, &y) && IsInsideMousePanel(x, y);
}

void DrawMousePanel(ImVec2 anchorPosition, ImVec2 anchorSize, ImVec2 displaySize, float scale, float opacity) {
    if (!isMouseVisible || displaySize.x <= 0.f || displaySize.y <= 0.f) {
        mousePubWidth = 0.f;
        mousePubHeight = 0.f;
        return;
    }

    static thread_local std::vector<MouseDeltaSample> samplesCopy;
    {
        std::lock_guard<std::mutex> lock(mouseDataMutex);
        samplesCopy.assign(deltaSamples.begin(), deltaSamples.end());
    }

    float padding = 10.f * scale;
    float gap = 8.f * scale;
    float panelWidth = ClampToRange(mouseBaseSize * scale, 120.f * scale, displaySize.x);
    float panelHeight = ClampToRange((mouseBaseSize + 24.f) * scale, 140.f * scale, displaySize.y);

    float left = 0.f;
    float top = 0.f;
    if (hasMouseCustomPos) {
        left = ClampToRange(mouseCustomFracX * displaySize.x - panelWidth * 0.5f, 0.f, displaySize.x - panelWidth);
        top = ClampToRange(mouseCustomFracY * displaySize.y - panelHeight * 0.5f, 0.f, displaySize.y - panelHeight);
    } else {
        left = anchorPosition.x - panelWidth - gap;
        if (left < 0.f) {
            left = anchorPosition.x + anchorSize.x + gap;
        }
        left = ClampToRange(left, 0.f, displaySize.x - panelWidth);
        top = ClampToRange(anchorPosition.y + anchorSize.y - panelHeight, 0.f, displaySize.y - panelHeight);
    }

    mousePubLeft = left;
    mousePubTop = top;
    mousePubWidth = panelWidth;
    mousePubHeight = panelHeight;
    mousePubScale = scale;
    mousePubDispW = displaySize.x;
    mousePubDispH = displaySize.y;

    bool isHovered = MousePanelIsMouseBusy();
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    ImVec2 panelStart = ImVec2(left, top);
    ImVec2 panelEnd = ImVec2(left + panelWidth, top + panelHeight);

    drawList->AddRectFilled(panelStart, panelEnd,
                            ImGui::ColorConvertFloat4ToU32(ToBackgroundColor(overlayPanelBackgroundColor, opacity)),
                            8.f * scale);
    drawList->AddRect(panelStart, panelEnd,
                      isHovered ? overlayActiveBorderColor.ToU32() : overlayBorderColor.ToU32(), 8.f * scale, 0,
                      (isHovered ? 2.5f : 1.5f) * scale);

    float fontSize = ImGui::GetFontSize() * scale;
    ImU32 white = overlayTextColor.ToU32();
    ImU32 muted = overlayMutedTextColor.ToU32();
    ImU32 orange = overlayTerroristColor.ToU32();
    ImU32 gridColor = WithAlpha(overlayIdleBorderColor.ToU32(), 0.55f);

    AddMouseLabel(drawList, ImVec2(left + padding, top + padding * 0.7f), fontSize * 0.95f, white, "MOUSE / RECOIL");

    float latestYaw = samplesCopy.empty() ? 0.f : samplesCopy.back().deltaYaw;
    float latestPitch = samplesCopy.empty() ? 0.f : samplesCopy.back().deltaPitch;
    char readout[48];
    snprintf(readout, sizeof(readout), "X:%+.2f  Y:%+.2f", latestYaw, latestPitch);
    AddMouseLabel(drawList, ImVec2(left + padding, top + padding * 0.7f + fontSize * 1.15f), fontSize * 0.8f, muted,
                  readout);

    float plotTop = top + padding + fontSize * 2.4f;
    float plotBottom = panelEnd.y - padding - fontSize * 1.1f;
    float plotLeft = left + padding;
    float plotRight = panelEnd.x - padding;
    float plotSize = std::min(plotRight - plotLeft, plotBottom - plotTop);
    if (plotSize <= 10.f) {
        return;
    }

    ImVec2 center = ImVec2((plotLeft + plotRight) * 0.5f, (plotTop + plotBottom) * 0.5f);
    float radius = plotSize * 0.5f;

    drawList->AddCircle(center, radius, gridColor, 32, 1.f * scale);
    drawList->AddCircle(center, radius * 0.5f, gridColor, 24, 1.f * scale);
    drawList->AddLine(ImVec2(center.x - radius, center.y), ImVec2(center.x + radius, center.y), gridColor, 1.f * scale);
    drawList->AddLine(ImVec2(center.x, center.y - radius), ImVec2(center.x, center.y + radius), gridColor, 1.f * scale);

    float maxDeg = mouseRangeDegrees;
    auto toPoint = [&](const MouseDeltaSample& s) {
        float nx = ClampToRange(s.deltaYaw / maxDeg, -1.f, 1.f);
        float ny = ClampToRange(s.deltaPitch / maxDeg, -1.f, 1.f);
        return ImVec2(center.x + nx * radius, center.y + ny * radius);
    };

    if (samplesCopy.size() >= 2) {
        for (size_t i = 1; i < samplesCopy.size(); i++) {
            float ageRatio = (float)i / (float)samplesCopy.size();
            ImU32 segColor = samplesCopy[i].isFiring ? WithAlpha(orange, 0.25f + 0.75f * ageRatio)
                                                     : WithAlpha(white, 0.15f + 0.75f * ageRatio);
            drawList->AddLine(toPoint(samplesCopy[i - 1]), toPoint(samplesCopy[i]), segColor,
                              (samplesCopy[i].isFiring ? 2.4f : 1.6f) * scale);
        }
    }

    if (!samplesCopy.empty()) {
        const MouseDeltaSample& latest = samplesCopy.back();
        drawList->AddCircleFilled(toPoint(latest), 3.5f * scale, latest.isFiring ? orange : white);
    }

    AddMouseLabel(drawList, ImVec2(left + padding, plotBottom + 2.f * scale), fontSize * 0.75f, muted,
                  "White=Aim  Orange=Spray");

    float g = 8.f * scale;
    drawList->AddLine(ImVec2(panelEnd.x - g - 3.f * scale, panelEnd.y - 3.f * scale),
                      ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g - 3.f * scale), muted, 1.5f * scale);
}

#endif
