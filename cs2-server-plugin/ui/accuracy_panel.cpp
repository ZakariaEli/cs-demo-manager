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
    bool isHit;
};

struct DamageTakenEvent {
    int tick;
};

std::mutex dataMutex;
std::deque<Position> positions;
std::deque<Sample> samples;
std::deque<Shot> shots;
std::deque<DamageTakenEvent> damageTaken;

int lastAmmoWeapon = -1;
int lastAmmo = -1;
int lastAmmoTick = 0;

int lastHealth = -1;
int lastHealthTick = 0;
int lastShotsFired = -1;
int lastShotsFiredTick = 0;
float lastRoundDamage = -1.f;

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
    damageTaken.clear();
    lastAmmoWeapon = -1;
    lastHealth = -1;
    lastShotsFired = -1;
    lastRoundDamage = -1.f;
}

bool HasShotNearTick(int tick, int tolerance) {
    for (auto it = shots.rbegin(); it != shots.rend(); ++it) {
        if (abs(it->tick - tick) <= tolerance) {
            return true;
        }
        if (it->tick < tick - tolerance) {
            break;
        }
    }
    return false;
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
}

void AccuracyPanelAddPosition(int tick, float x, float y, uint64_t buttons) {
    (void)buttons;
    std::lock_guard<std::mutex> lock(dataMutex);

    bool isNewTick = positions.empty() || tick != positions.back().tick;
    if (!isNewTick) {
        return;
    }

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
    while (!damageTaken.empty() && tick - damageTaken.front().tick > HISTORY_TICKS) {
        damageTaken.pop_front();
    }
}

void AccuracyPanelAddAmmo(int tick, int weaponId, int clip) {
    std::lock_guard<std::mutex> lock(dataMutex);

    bool isSameWeapon = lastAmmoWeapon == weaponId;
    bool isContinuous = tick >= lastAmmoTick && tick - lastAmmoTick <= MAX_GAP_TICKS;
    if (isSameWeapon && isContinuous && clip >= 0 && lastAmmo > clip) {
        int bullets = std::min(lastAmmo - clip, 8);
        for (int i = 1; i <= bullets; i++) {
            int shotTick = lastAmmoTick + (tick - lastAmmoTick) * i / bullets;
            if (!HasShotNearTick(shotTick, 1)) {
                shots.push_back({shotTick, false});
            }
        }
    }

    lastAmmoWeapon = weaponId;
    lastAmmo = clip;
    lastAmmoTick = tick;
}

void AccuracyPanelAddCombat(int tick, int health, int shotsFired, float roundDamageDealt) {
    std::lock_guard<std::mutex> lock(dataMutex);

    if (shotsFired >= 0) {
        bool isContinuous = tick >= lastShotsFiredTick && tick - lastShotsFiredTick <= MAX_GAP_TICKS;
        if (isContinuous && lastShotsFired >= 0 && shotsFired > lastShotsFired) {
            int count = std::min(shotsFired - lastShotsFired, 4);
            for (int i = 0; i < count; i++) {
                if (!HasShotNearTick(tick, 1)) {
                    shots.push_back({tick, false});
                }
            }
        }
        lastShotsFired = shotsFired;
        lastShotsFiredTick = tick;
    }

    if (roundDamageDealt >= 0.f) {
        if (lastRoundDamage >= 0.f && roundDamageDealt > lastRoundDamage + 0.5f) {
            // Mark the most recent shot within 4 ticks as a hit.
            for (auto it = shots.rbegin(); it != shots.rend(); ++it) {
                if (tick - it->tick <= 4 && tick >= it->tick) {
                    it->isHit = true;
                    break;
                }
            }
        }
        lastRoundDamage = roundDamageDealt;
    }

    if (health >= 0) {
        bool isContinuous = tick >= lastHealthTick && tick - lastHealthTick <= MAX_GAP_TICKS;
        if (isContinuous && lastHealth > health && lastHealth <= 100) {
            damageTaken.push_back({tick});
        }
        lastHealth = health;
        lastHealthTick = tick;
    }
}

#ifdef _WIN32

#include "overlay.h"
#include "overlay_palette.h"

namespace {

constexpr float GRAPH_MAX_SPEED = 260.f;
constexpr float RESIZE_GRIP_SIZE = 18.f;

std::atomic<bool> hasCustomPosition{false};
std::atomic<float> customFractionX{0.5f};
std::atomic<float> customFractionY{0.82f};
std::atomic<float> customBaseWidth{560.f};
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
float resizeStartBaseW = 560.f;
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

ImU32 WithAlpha(ImU32 color, float alpha) {
    ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
    c.w = ClampToRange(alpha, 0.f, 1.f);
    return ImGui::ColorConvertFloat4ToU32(c);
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
        customBaseWidth = ClampToRange(resizeStartBaseW + dx, 320.f, 1400.f);
        customBaseHeight = ClampToRange(resizeStartBaseH + dy, 150.f, 520.f);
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
    std::vector<DamageTakenEvent> dmgCopy;
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        sampleCopy.assign(samples.begin(), samples.end());
        shotCopy.assign(shots.begin(), shots.end());
        dmgCopy.assign(damageTaken.begin(), damageTaken.end());
    }

    float limit = accuracyLimit;
    bool hasData = !sampleCopy.empty();
    int latestTick = hasData ? sampleCopy.back().tick : 0;
    float currentSpeed = hasData ? sampleCopy.back().speed : 0.f;

    float padding = 14.f * scale;
    float gap = 8.f * scale;
    float panelWidth = ClampToRange(customBaseWidth * scale, 300.f * scale, displaySize.x);
    float panelHeight = ClampToRange(customBaseHeight * scale, 140.f * scale, displaySize.y);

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
                            10.f * scale);
    drawList->AddRect(panelStart, panelEnd,
                      isHovered ? overlayActiveBorderColor.ToU32() : overlayBorderColor.ToU32(), 10.f * scale, 0,
                      (isHovered ? 2.5f : 1.5f) * scale);

    ImU32 orange = overlayTerroristColor.ToU32();
    ImU32 white = overlayTextColor.ToU32();
    ImU32 muted = overlayMutedTextColor.ToU32();
    ImU32 green = IM_COL32(74, 222, 128, 255);
    ImU32 red = IM_COL32(244, 63, 94, 255);

    float fontSize = ImGui::GetFontSize() * scale;
    float bigFontSize = fontSize * 2.1f;
    char text[96];

    // Header: pill badge + distance from limit on the left, large u/s on the right.
    if (hasData) {
        bool isAccurate = currentSpeed <= limit;
        const char* badgeText = isAccurate ? "Accurate" : "Moving";
        ImVec2 badgeTextSize = TextSize(fontSize * 0.95f, badgeText);
        float pillW = badgeTextSize.x + 26.f * scale;
        float pillH = fontSize * 1.45f;
        ImVec2 pillMin = ImVec2(left + padding, top + padding * 0.85f);
        ImVec2 pillMax = ImVec2(pillMin.x + pillW, pillMin.y + pillH);
        drawList->AddRectFilled(pillMin, pillMax, IM_COL32(28, 32, 38, 230), pillH * 0.5f);
        drawList->AddCircleFilled(ImVec2(pillMin.x + 11.f * scale, pillMin.y + pillH * 0.5f), 4.f * scale,
                                  isAccurate ? green : orange);
        AddLabel(drawList, ImVec2(pillMin.x + 19.f * scale, pillMin.y + (pillH - badgeTextSize.y) * 0.5f),
                 fontSize * 0.95f, white, badgeText);

        snprintf(text, sizeof(text), "%d %s limit", (int)(fabsf(currentSpeed - limit) + 0.5f),
                 isAccurate ? "under" : "over");
        AddLabel(drawList, ImVec2(pillMax.x + 10.f * scale, pillMin.y + (pillH - fontSize * 0.9f) * 0.5f),
                 fontSize * 0.9f, muted, text);

        snprintf(text, sizeof(text), "%d", (int)(currentSpeed + 0.5f));
        ImVec2 speedSize = TextSize(bigFontSize, text);
        AddLabel(drawList, ImVec2(panelEnd.x - padding - speedSize.x - fontSize * 2.1f, top + padding * 0.45f),
                 bigFontSize, white, text);
        AddLabel(drawList, ImVec2(panelEnd.x - padding - fontSize * 1.9f, top + padding * 0.45f + fontSize * 1.15f),
                 fontSize * 0.9f, muted, "u/s");
    } else {
        AddLabel(drawList, ImVec2(left + padding, top + padding), fontSize, muted, "Waiting for the player to move...");
    }

    float graphLeft = left + padding;
    float graphRight = panelEnd.x - padding;
    float graphTop = top + padding + fontSize * 2.5f;
    float graphBottom = panelEnd.y - padding - fontSize * 2.3f;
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

    // Baseline & dashed limit line with label.
    drawList->AddLine(ImVec2(graphLeft, graphBottom), ImVec2(graphRight, graphBottom),
                      WithAlpha(overlayIdleBorderColor.ToU32(), 0.7f), 1.f * scale);
    float limitY = toY(limit);
    DrawDashedHorizontalLine(drawList, graphLeft, graphRight, limitY, WithAlpha(muted, 0.75f), 5.f * scale,
                             1.5f * scale);
    snprintf(text, sizeof(text), "limit %d", (int)(limit + 0.5f));
    AddLabel(drawList, ImVec2(graphLeft + 2.f * scale, limitY - fontSize * 1.05f), fontSize * 0.82f, muted, text);

    // Shaded area fill + velocity curve.
    for (size_t i = 1; i < sampleCopy.size(); i++) {
        const Sample& prev = sampleCopy[i - 1];
        const Sample& curr = sampleCopy[i];
        float x0 = toX(prev.tick);
        float x1 = toX(curr.tick);
        float y0 = toY(prev.speed);
        float y1 = toY(curr.speed);
        bool fast = curr.speed > limit;
        ImU32 lineCol = fast ? orange : white;
        ImU32 fillTop = WithAlpha(fast ? orange : white, fast ? 0.24f : 0.10f);
        ImU32 fillBot = WithAlpha(fast ? orange : white, 0.02f);

        drawList->AddQuadFilledMultiColor(ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(x1, graphBottom),
                                          ImVec2(x0, graphBottom), fillTop, fillTop, fillBot, fillBot);
        drawList->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), lineCol, 2.5f * scale);
    }

    // Current-tick vertical playhead line + glowing dot.
    if (hasData) {
        float px = toX(latestTick);
        float py = toY(currentSpeed);
        drawList->AddLine(ImVec2(px, graphTop), ImVec2(px, graphBottom), WithAlpha(white, 0.85f), 1.5f * scale);
        drawList->AddCircleFilled(ImVec2(px, py), 4.f * scale, white);
    }

    // X-axis tick numbers every 32 ticks.
    if (hasData) {
        int startTick = ((latestTick - HISTORY_TICKS + 31) / 32) * 32;
        for (int t = startTick; t <= latestTick; t += 32) {
            float tx = toX(t);
            if (tx >= graphLeft + 10.f * scale && tx <= graphRight - 14.f * scale) {
                snprintf(text, sizeof(text), "%d", t);
                AddLabel(drawList, ImVec2(tx - 10.f * scale, graphBottom + 3.f * scale), fontSize * 0.78f, muted, text);
            }
        }
    }

    // Separate icons for shots: X = fired too fast, O = fired accurately, green ring = hit.
    float markerRadius = 5.5f * scale;
    float markerThickness = 2.2f * scale;
    for (const Shot& shot : shotCopy) {
        float shotSpeed = 0.f;
        if (!FindSpeedAtTick(sampleCopy, shot.tick, &shotSpeed)) {
            continue;
        }
        ImVec2 center = ImVec2(toX(shot.tick), toY(shotSpeed));
        if (center.x < graphLeft - markerRadius || center.x > graphRight + markerRadius) {
            continue;
        }

        if (shot.isHit) {
            drawList->AddCircle(center, markerRadius + 3.f * scale, green, 20, 2.f * scale);
        }

        if (shotSpeed <= limit) {
            drawList->AddCircleFilled(center, markerRadius * 0.85f, white);
        } else {
            drawList->AddLine(ImVec2(center.x - markerRadius, center.y - markerRadius),
                              ImVec2(center.x + markerRadius, center.y + markerRadius), orange, markerThickness);
            drawList->AddLine(ImVec2(center.x + markerRadius, center.y - markerRadius),
                              ImVec2(center.x - markerRadius, center.y + markerRadius), orange, markerThickness);
        }
    }

    // Separate red icons for damage taken.
    for (const DamageTakenEvent& dmg : dmgCopy) {
        float dmgSpeed = 0.f;
        if (!FindSpeedAtTick(sampleCopy, dmg.tick, &dmgSpeed)) {
            continue;
        }
        ImVec2 center = ImVec2(toX(dmg.tick), toY(dmgSpeed));
        if (center.x < graphLeft - markerRadius || center.x > graphRight + markerRadius) {
            continue;
        }
        drawList->AddCircleFilled(center, 4.5f * scale, red);
    }

    // Color-coded legend matching the screenshot.
    float legY = graphBottom + fontSize * 1.15f;
    float legX = left + padding;
    AddLabel(drawList, ImVec2(legX, legY), fontSize * 0.8f, muted, "X fired too fast");
    legX += TextSize(fontSize * 0.8f, "X fired too fast").x + 14.f * scale;
    AddLabel(drawList, ImVec2(legX, legY), fontSize * 0.8f, muted, "O fired accurately");
    legX += TextSize(fontSize * 0.8f, "O fired accurately").x + 14.f * scale;
    AddLabel(drawList, ImVec2(legX, legY), fontSize * 0.8f, green, "green ring = hit");
    legX += TextSize(fontSize * 0.8f, "green ring = hit").x + 14.f * scale;
    AddLabel(drawList, ImVec2(legX, legY), fontSize * 0.8f, red, "red = damage taken");

    // Bottom-right resize grip.
    float g = 10.f * scale;
    drawList->AddLine(ImVec2(panelEnd.x - g - 3.f * scale, panelEnd.y - 3.f * scale),
                      ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g - 3.f * scale), muted, 1.5f * scale);
    drawList->AddLine(ImVec2(panelEnd.x - g * 0.55f - 3.f * scale, panelEnd.y - 3.f * scale),
                      ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g * 0.55f - 3.f * scale), muted, 1.5f * scale);
}

#endif
