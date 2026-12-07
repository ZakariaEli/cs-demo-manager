#include "ui/accuracy_panel.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <vector>

#include "maths.h"

namespace {

constexpr float TICKS_PER_SECOND = 64.f;
constexpr int HISTORY_TICKS = 3 * 64;
constexpr int MAX_GAP_TICKS = 32;
constexpr float MAX_PLAYER_SPEED = 5000.f;
constexpr int MAX_SMOOTHING_TICKS = 32;
constexpr uint64_t BUTTON_ATTACK = 0x1;

struct Position {
    int tick;
    float x;
    float y;
};

struct Sample {
    int tick;
    float speed;
};

struct Shot {
    int tick;
};

std::mutex dataMutex;
std::deque<Position> positions;
std::deque<Sample> samples;
std::deque<Shot> shots;
uint64_t lastButtons = 0;
int lastAmmoWeapon = -1;
int lastAmmo = -1;
int lastAmmoTick = 0;
bool isTrackingBullets = false;

std::atomic<bool> isVisible{false};
std::atomic<float> accuracyLimit{73.f};
std::atomic<float> smoothingTicks{10.f};

float Distance(const Position& a, const Position& b) {
    float dx = b.x - a.x;
    float dy = b.y - a.y;

    return sqrtf(dx * dx + dy * dy);
}

void ClearLocked() {
    positions.clear();
    samples.clear();
    shots.clear();
    lastAmmoWeapon = -1;
}

bool FindSpeedAtTick(const std::vector<Sample>& list, int tick, float* speed) {
    if (list.empty() || tick < list.front().tick || tick > list.back().tick) {
        return false;
    }

    size_t best = 0;
    int bestGap = INT32_MAX;
    for (size_t i = 0; i < list.size(); i++) {
        int gap = list[i].tick > tick ? list[i].tick - tick : tick - list[i].tick;
        if (gap < bestGap) {
            bestGap = gap;
            best = i;
        }
    }

    *speed = list[best].speed;

    return true;
}

}  // namespace

void SetAccuracyPanelVisible(bool visible) {
    isVisible = visible;
    AccuracyPanelReset();
}

bool IsAccuracyPanelVisible() { return isVisible; }

void SetAccuracyLimit(float limit) { accuracyLimit = limit; }

void SetAccuracySmoothingTicks(float ticks) { smoothingTicks = ticks; }

void AccuracyPanelReset() {
    std::lock_guard<std::mutex> lock(dataMutex);
    ClearLocked();
    lastButtons = 0;
}

void AccuracyPanelAddPosition(int tick, float x, float y, uint64_t buttons) {
    std::lock_guard<std::mutex> lock(dataMutex);

    bool isAttackPressed = (buttons & BUTTON_ATTACK) != 0 && (lastButtons & BUTTON_ATTACK) == 0;
    lastButtons = buttons;

    bool isNewTick = positions.empty() || tick != positions.back().tick;
    if (isNewTick) {
        Position position = {tick, x, y};
        if (!positions.empty()) {
            const Position& newest = positions.back();
            int elapsedTicks = tick - newest.tick;
            if (elapsedTicks < 0 || elapsedTicks > MAX_GAP_TICKS ||
                Distance(newest, position) > MAX_PLAYER_SPEED * elapsedTicks / TICKS_PER_SECOND) {
                ClearLocked();
            }
        }

        positions.push_back(position);
        while (positions.size() > (size_t)MAX_SMOOTHING_TICKS + 1) {
            positions.pop_front();
        }

        int window = (int)(ClampToRange(smoothingTicks, 2.f, (float)MAX_SMOOTHING_TICKS) + 0.5f);
        if (positions.size() > (size_t)window) {
            const Position& oldest = positions[positions.size() - 1 - window];
            float elapsedSeconds = (tick - oldest.tick) / TICKS_PER_SECOND;
            if (elapsedSeconds > 0.f) {
                samples.push_back({(oldest.tick + tick) / 2, Distance(oldest, position) / elapsedSeconds});
            }
        }

        while (!samples.empty() && tick - samples.front().tick > HISTORY_TICKS) {
            samples.pop_front();
        }
        while (!shots.empty() && tick - shots.front().tick > HISTORY_TICKS) {
            shots.pop_front();
        }
    }

    if (isAttackPressed && !isTrackingBullets) {
        shots.push_back({tick});
    }
}

void AccuracyPanelAddAmmo(int tick, int weaponId, int clip) {
    std::lock_guard<std::mutex> lock(dataMutex);

    isTrackingBullets = true;

    bool isSameWeapon = lastAmmoWeapon == weaponId;
    bool isContinuous = tick >= lastAmmoTick && tick - lastAmmoTick <= MAX_GAP_TICKS;
    if (isSameWeapon && isContinuous && clip >= 0 && lastAmmo > clip) {
        int bullets = std::min(lastAmmo - clip, 8);
        for (int i = 1; i <= bullets; i++) {
            shots.push_back({lastAmmoTick + (tick - lastAmmoTick) * i / bullets});
        }
    }

    lastAmmoWeapon = weaponId;
    lastAmmo = clip;
    lastAmmoTick = tick;
}

#ifdef _WIN32

#include "overlay.h"
#include "overlay_palette.h"

namespace {

constexpr float GRAPH_MAX_SPEED = 260.f;
constexpr float RESIZE_GRIP_SIZE = 18.f;

// User-adjustable position and size (in base 1080p-scaled pixels for size, display fractions for position).
std::atomic<bool> hasCustomPosition{false};
std::atomic<float> customFractionX{0.5f};
std::atomic<float> customFractionY{0.85f};
std::atomic<float> customBaseWidth{520.f};
std::atomic<float> customBaseHeight{235.f};

std::atomic<bool> isDraggingAccuracy{false};
std::atomic<bool> isResizingAccuracy{false};

std::atomic<float> pubLeft{0.f};
std::atomic<float> pubTop{0.f};
std::atomic<float> pubWidth{0.f};
std::atomic<float> pubHeight{0.f};
std::atomic<float> pubScale{1.f};
std::atomic<float> pubDisplayW{0.f};
std::atomic<float> pubDisplayH{0.f};

float dragOffsetX = 0.f;
float dragOffsetY = 0.f;
float resizeStartMouseX = 0.f;
float resizeStartMouseY = 0.f;
float resizeStartBaseW = 520.f;
float resizeStartBaseH = 235.f;

bool IsInsideAccuracy(float x, float y) {
    float l = pubLeft;
    float t = pubTop;
    float w = pubWidth;
    float h = pubHeight;
    return w > 0.f && x >= l && x <= l + w && y >= t && y <= t + h;
}

bool IsInsideResizeGrip(float x, float y) {
    float l = pubLeft;
    float t = pubTop;
    float w = pubWidth;
    float h = pubHeight;
    float grip = RESIZE_GRIP_SIZE * pubScale;
    return w > 0.f && x >= l + w - grip && x <= l + w && y >= t + h - grip && y <= t + h;
}

void AddLabel(ImDrawList* drawList, ImVec2 position, float fontSize, ImU32 color, const char* text) {
    drawList->AddText(ImGui::GetFont(), fontSize, position, color, text);
}

ImVec2 TextSize(float fontSize, const char* text) {
    return ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.f, text);
}

void DrawDashedHorizontalLine(ImDrawList* drawList, float left, float right, float y, ImU32 color, float dash,
                              float thickness) {
    for (float x = left; x < right; x += dash * 2.f) {
        drawList->AddLine(ImVec2(x, y), ImVec2(x + dash < right ? x + dash : right, y), color, thickness);
    }
}

}  // namespace

bool AccuracyPanelHandleMouseDown(float x, float y) {
    if (!isVisible || !IsInsideAccuracy(x, y)) {
        return false;
    }

    if (IsInsideResizeGrip(x, y)) {
        isResizingAccuracy = true;
        resizeStartMouseX = x;
        resizeStartMouseY = y;
        resizeStartBaseW = customBaseWidth;
        resizeStartBaseH = customBaseHeight;
        return true;
    }

    isDraggingAccuracy = true;
    dragOffsetX = x - pubLeft;
    dragOffsetY = y - pubTop;
    return true;
}

bool AccuracyPanelHandleMouseMove(float x, float y, bool isLeftButtonHeld) {
    if (!isDraggingAccuracy && !isResizingAccuracy) {
        return false;
    }

    if (!isLeftButtonHeld) {
        isDraggingAccuracy = false;
        isResizingAccuracy = false;
        return false;
    }

    float dw = pubDisplayW;
    float dh = pubDisplayH;
    float s = pubScale > 0.01f ? pubScale.load() : 1.f;
    if (dw <= 0.f || dh <= 0.f) {
        return true;
    }

    if (isResizingAccuracy) {
        float dx = (x - resizeStartMouseX) / s;
        float dy = (y - resizeStartMouseY) / s;
        customBaseWidth = ClampToRange(resizeStartBaseW + dx, 280.f, 1400.f);
        customBaseHeight = ClampToRange(resizeStartBaseH + dy, 140.f, 520.f);
        return true;
    }

    float w = pubWidth;
    float h = pubHeight;
    float nx = ClampToRange(x - dragOffsetX, 0.f, std::max(0.f, dw - w));
    float ny = ClampToRange(y - dragOffsetY, 0.f, std::max(0.f, dh - h));
    hasCustomPosition = true;
    customFractionX = (nx + w * 0.5f) / dw;
    customFractionY = (ny + h * 0.5f) / dh;
    return true;
}

bool AccuracyPanelHandleMouseUp(float x, float y) {
    (void)x;
    (void)y;
    if (!isDraggingAccuracy && !isResizingAccuracy) {
        return false;
    }
    isDraggingAccuracy = false;
    isResizingAccuracy = false;
    return true;
}

void AccuracyPanelCancelDrag() {
    isDraggingAccuracy = false;
    isResizingAccuracy = false;
}

bool AccuracyPanelIsMouseBusy() {
    if (isDraggingAccuracy || isResizingAccuracy) {
        return true;
    }
    float x, y;
    return isVisible && OverlayGetCursorPositionInWindow(&x, &y) && IsInsideAccuracy(x, y);
}

void DrawAccuracyPanel(ImVec2 anchorPosition, ImVec2 anchorSize, ImVec2 displaySize, float scale, float opacity) {
    if (!isVisible || displaySize.x <= 0.f || displaySize.y <= 0.f) {
        pubWidth = 0.f;
        pubHeight = 0.f;
        return;
    }

    std::vector<Sample> sampleCopy;
    std::vector<Shot> shotCopy;
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        sampleCopy.assign(samples.begin(), samples.end());
        shotCopy.assign(shots.begin(), shots.end());
    }

    float limit = accuracyLimit;
    bool hasData = !sampleCopy.empty();
    int latestTick = hasData ? sampleCopy.back().tick : 0;
    float currentSpeed = hasData ? sampleCopy.back().speed : 0.f;

    float padding = 12.f * scale;
    float gap = 8.f * scale;
    float panelWidth = ClampToRange(customBaseWidth * scale, 260.f * scale, displaySize.x);
    float panelHeight = ClampToRange(customBaseHeight * scale, 130.f * scale, displaySize.y);

    float left = 0.f;
    float top = 0.f;
    if (hasCustomPosition) {
        left = ClampToRange(customFractionX * displaySize.x - panelWidth * 0.5f, 0.f, displaySize.x - panelWidth);
        top = ClampToRange(customFractionY * displaySize.y - panelHeight * 0.5f, 0.f, displaySize.y - panelHeight);
    } else {
        left = ClampToRange(anchorPosition.x + anchorSize.x * 0.5f - panelWidth * 0.5f, 0.f, displaySize.x - panelWidth);
        top = anchorPosition.y + anchorSize.y + gap;
        if (top + panelHeight > displaySize.y) {
            top = anchorPosition.y - panelHeight - gap;
        }
        top = ClampToRange(top, 0.f, displaySize.y - panelHeight);
    }

    pubLeft = left;
    pubTop = top;
    pubWidth = panelWidth;
    pubHeight = panelHeight;
    pubScale = scale;
    pubDisplayW = displaySize.x;
    pubDisplayH = displaySize.y;

    bool isHovered = AccuracyPanelIsMouseBusy();
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    ImVec2 panelStart = ImVec2(left, top);
    ImVec2 panelEnd = ImVec2(left + panelWidth, top + panelHeight);
    drawList->AddRectFilled(panelStart, panelEnd,
                            ImGui::ColorConvertFloat4ToU32(ToBackgroundColor(overlayPanelBackgroundColor, opacity)),
                            8.f * scale);
    drawList->AddRect(panelStart, panelEnd,
                      isHovered ? overlayActiveBorderColor.ToU32() : overlayBorderColor.ToU32(), 8.f * scale, 0,
                      (isHovered ? 2.5f : 1.5f) * scale);

    ImU32 orange = overlayTerroristColor.ToU32();
    ImU32 white = overlayTextColor.ToU32();
    ImU32 muted = overlayMutedTextColor.ToU32();
    ImU32 green = overlayActiveBorderColor.ToU32();

    float fontSize = ImGui::GetFontSize() * scale;
    float bigFontSize = fontSize * 1.9f;
    char text[64];
    if (hasData) {
        bool isAccurate = currentSpeed <= limit;
        AddLabel(drawList, ImVec2(left + padding, top + padding * 0.8f), fontSize * 1.15f,
                 isAccurate ? green : orange, isAccurate ? "ACCURATE" : "MOVING");
        snprintf(text, sizeof(text), "%d u/s %s limit (%d)", (int)(fabsf(currentSpeed - limit) + 0.5f),
                 isAccurate ? "under" : "over", (int)(limit + 0.5f));
        AddLabel(drawList, ImVec2(left + padding, top + padding * 0.8f + fontSize * 1.35f), fontSize * 0.9f, muted, text);

        snprintf(text, sizeof(text), "%d", (int)(currentSpeed + 0.5f));
        ImVec2 speedSize = TextSize(bigFontSize, text);
        AddLabel(drawList, ImVec2(panelEnd.x - padding - speedSize.x - fontSize * 2.5f, top + padding * 0.5f),
                 bigFontSize, isAccurate ? white : orange, text);
        AddLabel(drawList, ImVec2(panelEnd.x - padding - fontSize * 2.3f, top + padding * 0.8f + fontSize * 1.1f),
                 fontSize * 0.85f, muted, "U/S");

        // Horizontal live speed bar with limit tick mark (like Refrag HUD).
        float barLeft = left + padding;
        float barRight = panelEnd.x - padding;
        float barY = top + padding * 0.8f + fontSize * 2.65f;
        float barH = 4.f * scale;
        drawList->AddRectFilled(ImVec2(barLeft, barY), ImVec2(barRight, barY + barH), overlayIdleBorderColor.ToU32(),
                                2.f * scale);
        float fillFrac = ClampToRange(currentSpeed / GRAPH_MAX_SPEED, 0.f, 1.f);
        drawList->AddRectFilled(ImVec2(barLeft, barY), ImVec2(barLeft + (barRight - barLeft) * fillFrac, barY + barH),
                                isAccurate ? green : orange, 2.f * scale);
        float limitBarX = barLeft + (barRight - barLeft) * ClampToRange(limit / GRAPH_MAX_SPEED, 0.f, 1.f);
        drawList->AddLine(ImVec2(limitBarX, barY - 3.f * scale), ImVec2(limitBarX, barY + barH + 3.f * scale), white,
                          2.f * scale);
    } else {
        AddLabel(drawList, ImVec2(left + padding, top + padding), fontSize, muted, "Waiting for the player to move...");
    }

    float graphLeft = left + padding;
    float graphRight = panelEnd.x - padding;
    float graphTop = top + padding + fontSize * 3.5f;
    float graphBottom = panelEnd.y - padding - fontSize * 1.2f;
    float graphWidth = graphRight - graphLeft;
    float graphHeight = graphBottom - graphTop;
    if (graphWidth <= 0.f || graphHeight <= 0.f) {
        return;
    }

    auto toX = [&](int tick) {
        return graphRight - (float)(latestTick - tick) / (float)HISTORY_TICKS * graphWidth;
    };
    auto toY = [&](float speed) {
        return graphBottom - ClampToRange(speed / GRAPH_MAX_SPEED, 0.f, 1.f) * graphHeight;
    };

    drawList->AddLine(ImVec2(graphLeft, graphBottom), ImVec2(graphRight, graphBottom), overlayIdleBorderColor.ToU32(),
                      1.f * scale);

    float limitY = toY(limit);
    DrawDashedHorizontalLine(drawList, graphLeft, graphRight, limitY, muted, 4.f * scale, 1.5f * scale);

    for (size_t i = 1; i < sampleCopy.size(); i++) {
        const Sample& previous = sampleCopy[i - 1];
        const Sample& current = sampleCopy[i];
        drawList->AddLine(ImVec2(toX(previous.tick), toY(previous.speed)), ImVec2(toX(current.tick), toY(current.speed)),
                          current.speed > limit ? orange : white, 2.5f * scale);
    }

    float markerRadius = 5.5f * scale;
    float markerThickness = 2.f * scale;
    for (const Shot& shot : shotCopy) {
        float shotSpeed = 0.f;
        if (!FindSpeedAtTick(sampleCopy, shot.tick, &shotSpeed)) {
            continue;
        }

        ImVec2 center = ImVec2(toX(shot.tick), toY(shotSpeed));
        if (center.x < graphLeft - markerRadius) {
            continue;
        }

        if (shotSpeed <= limit) {
            drawList->AddCircleFilled(center, markerRadius, green);
        } else {
            drawList->AddLine(ImVec2(center.x - markerRadius, center.y - markerRadius),
                              ImVec2(center.x + markerRadius, center.y + markerRadius), orange, markerThickness);
            drawList->AddLine(ImVec2(center.x + markerRadius, center.y - markerRadius),
                              ImVec2(center.x - markerRadius, center.y + markerRadius), orange, markerThickness);
        }
    }

    snprintf(text, sizeof(text), "O = accurate   X = moving   (drag to move, corner to resize)");
    AddLabel(drawList, ImVec2(left + padding, graphBottom + 3.f * scale), fontSize * 0.78f, muted, text);

    // Subtle bottom-right resize grip.
    float g = 10.f * scale;
    drawList->AddLine(ImVec2(panelEnd.x - g - 3.f * scale, panelEnd.y - 3.f * scale),
                      ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g - 3.f * scale), muted, 1.5f * scale);
    drawList->AddLine(ImVec2(panelEnd.x - g * 0.55f - 3.f * scale, panelEnd.y - 3.f * scale),
                      ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g * 0.55f - 3.f * scale), muted, 1.5f * scale);
}

#endif
