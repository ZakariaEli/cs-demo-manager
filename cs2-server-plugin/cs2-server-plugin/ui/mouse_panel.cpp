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

constexpr int HISTORY_TICKS = 160;
constexpr int MAX_GAP_TICKS = 32;
constexpr uint64_t BUTTON_ATTACK = 0x1;

struct MouseSample {
    int tick;
    float pitch;
    float yaw;
    float deltaYaw;
    float deltaPitch;
    bool isFiring;
};

std::mutex mouseDataMutex;
std::deque<MouseSample> samples;
bool hasLast = false;
int lastTick = 0;
float lastPitch = 0.f;
float lastYaw = 0.f;

std::atomic<bool> isMouseVisible{false};
// Modulo span in degrees for both (-yaw) and (pitch) across the square Cartesian box.
std::atomic<float> mouseSpanDegrees{24.0f};

float NormalizeAngleDelta(float delta) {
    while (delta > 180.f) {
        delta -= 360.f;
    }
    while (delta < -180.f) {
        delta += 360.f;
    }
    return delta;
}

float WrapModulo(float value, float span) {
    if (span <= 0.f) {
        return 0.f;
    }
    float m = fmodf(value, span);
    if (m < 0.f) {
        m += span;
    }
    return m;
}

void ClearLocked() {
    samples.clear();
    hasLast = false;
    lastTick = 0;
}

}  // namespace

void SetMousePanelVisible(bool visible) {
    isMouseVisible = visible;
    MousePanelReset();
}

bool IsMousePanelVisible() { return isMouseVisible; }

void SetMousePanelRange(float maxDegreesPerTick) {
    mouseSpanDegrees = ClampToRange(maxDegreesPerTick * 6.0f, 6.0f, 90.0f);
}

void MousePanelReset() {
    std::lock_guard<std::mutex> lock(mouseDataMutex);
    ClearLocked();
}

void MousePanelAddSample(int tick, float pitch, float yaw, uint64_t buttons) {
    std::lock_guard<std::mutex> lock(mouseDataMutex);

    if (hasLast && tick == lastTick) {
        return;
    }

    float dYaw = 0.f;
    float dPitch = 0.f;
    if (hasLast) {
        int elapsed = tick - lastTick;
        if (elapsed < 0 || elapsed > MAX_GAP_TICKS) {
            ClearLocked();
        } else {
            dYaw = -NormalizeAngleDelta(yaw - lastYaw);
            dPitch = pitch - lastPitch;
        }
    }

    bool isFiring = (buttons & BUTTON_ATTACK) != 0;
    samples.push_back({tick, pitch, yaw, dYaw, dPitch, isFiring});
    while (!samples.empty() && tick - samples.front().tick > HISTORY_TICKS) {
        samples.pop_front();
    }

    hasLast = true;
    lastTick = tick;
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
        float delta = (std::max)((x - mouseResizeStartX) / s, (y - mouseResizeStartY) / s);
        mouseBaseSize = ClampToRange(mouseResizeStartSize + delta, 130.f, 420.f);
        return true;
    }

    float w = mousePubWidth;
    float h = mousePubHeight;
    float nx = ClampToRange(x - mouseDragOffsetX, 0.f, (std::max)(0.f, dw - w));
    float ny = ClampToRange(y - mouseDragOffsetY, 0.f, (std::max)(0.f, dh - h));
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

    static thread_local std::vector<MouseSample> samplesCopy;
    {
        std::lock_guard<std::mutex> lock(mouseDataMutex);
        samplesCopy.assign(samples.begin(), samples.end());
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
    ImU32 gridColor = WithAlpha(overlayIdleBorderColor.ToU32(), 0.40f);

    AddMouseLabel(drawList, ImVec2(left + padding, top + padding * 0.7f), fontSize * 0.95f, white, "MOUSEPAD (YAW/PITCH)");

    float latestYaw = samplesCopy.empty() ? 0.f : samplesCopy.back().deltaYaw;
    float latestPitch = samplesCopy.empty() ? 0.f : samplesCopy.back().deltaPitch;
    char readout[48];
    snprintf(readout, sizeof(readout), "dX:%+.2f  dY:%+.2f", latestYaw, latestPitch);
    AddMouseLabel(drawList, ImVec2(left + padding, top + padding * 0.7f + fontSize * 1.15f), fontSize * 0.8f, muted,
                  readout);

    float plotTop = top + padding + fontSize * 2.4f;
    float plotBottom = panelEnd.y - padding - fontSize * 1.1f;
    float plotLeft = left + padding;
    float plotRight = panelEnd.x - padding;
    float plotW = plotRight - plotLeft;
    float plotH = plotBottom - plotTop;
    if (plotW <= 10.f || plotH <= 10.f) {
        return;
    }

    // Pure Cartesian 4x4 mousepad grid
    drawList->AddRect(ImVec2(plotLeft, plotTop), ImVec2(plotRight, plotBottom), gridColor, 4.f * scale, 0, 1.f * scale);
    for (int gIdx = 1; gIdx <= 3; gIdx++) {
        float frac = (float)gIdx * 0.25f;
        drawList->AddLine(ImVec2(plotLeft + plotW * frac, plotTop), ImVec2(plotLeft + plotW * frac, plotBottom),
                          gridColor, 1.f * scale);
        drawList->AddLine(ImVec2(plotLeft, plotTop + plotH * frac), ImVec2(plotRight, plotTop + plotH * frac),
                          gridColor, 1.f * scale);
    }

    float span = mouseSpanDegrees;
    auto toPoint = [&](const MouseSample& s) {
        float wx = WrapModulo(-s.yaw, span) / span;
        float wy = WrapModulo(s.pitch, span) / span;
        return ImVec2(plotLeft + wx * plotW, plotTop + wy * plotH);
    };

    if (samplesCopy.size() >= 2) {
        for (size_t i = 1; i < samplesCopy.size(); i++) {
            ImVec2 p0 = toPoint(samplesCopy[i - 1]);
            ImVec2 p1 = toPoint(samplesCopy[i]);
            if (fabsf(p1.x - p0.x) > plotW * 0.5f || fabsf(p1.y - p0.y) > plotH * 0.5f) {
                continue;
            }
            float ageRatio = (float)i / (float)samplesCopy.size();
            ImU32 segColor = samplesCopy[i].isFiring ? WithAlpha(orange, 0.30f + 0.70f * ageRatio)
                                                     : WithAlpha(white, 0.18f + 0.72f * ageRatio);
            drawList->AddLine(p0, p1, segColor, (samplesCopy[i].isFiring ? 2.4f : 1.6f) * scale);
        }
    }

    if (!samplesCopy.empty()) {
        const MouseSample& latest = samplesCopy.back();
        drawList->AddCircleFilled(toPoint(latest), 4.0f * scale, latest.isFiring ? orange : white);
    }

    AddMouseLabel(drawList, ImVec2(left + padding, plotBottom + 2.f * scale), fontSize * 0.75f, muted,
                  "White=Aim  Orange=Spray");

    float g = 8.f * scale;
    drawList->AddLine(ImVec2(panelEnd.x - g - 3.f * scale, panelEnd.y - 3.f * scale),
                      ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g - 3.f * scale), muted, 1.5f * scale);
}

#endif
