#include "ui/accuracy_panel.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "maths.h"

namespace {

constexpr float TICKS_PER_SECOND = 64.f;
// How much history is kept and drawn.
constexpr int HISTORY_TICKS = 3 * 64;
constexpr int ANGLE_HISTORY_TICKS = 2 * 64;
// Beyond this gap between two positions, the playback was seeked rather than played.
constexpr int MAX_GAP_TICKS = 32;
// Above sv_maxvelocity: a pawn covering more ground than this between two positions was teleported.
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

struct Angle {
    int tick;
    float pitch;
    float yaw;
};

std::mutex dataMutex;
std::deque<Position> positions;
std::deque<Sample> samples;
std::deque<Shot> shots;
std::deque<Angle> angles;
uint64_t lastButtons = 0;
// Ammo tracking, see AccuracyPanelAddAmmo.
int lastAmmoWeapon = -1;
int lastAmmo = -1;
int lastAmmoTick = 0;
bool isTrackingBullets = false;

std::atomic<bool> isVisible{false};
std::atomic<bool> isMouseTraceVisible{false};
std::atomic<float> accuracyLimit{73.f};
std::atomic<float> smoothingTicks{10.f};
std::atomic<float> mouseTraceScale{14.f};

float Distance(const Position& a, const Position& b) {
    float dx = b.x - a.x;
    float dy = b.y - a.y;

    return sqrtf(dx * dx + dy * dy);
}

void ClearLocked() {
    positions.clear();
    samples.clear();
    shots.clear();
    angles.clear();
    lastAmmoWeapon = -1;
}

// Speed at a tick, from the samples around it. False while the samples don't reach that tick yet (a shot is judged
// half a smoothing window after it was fired) or when they start after it.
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

// ---- The mouse graph: where the aim went, relative to where it is now -----------------------------------------

float WrapDegrees(float degrees) {
    while (degrees > 180.f) degrees -= 360.f;
    while (degrees < -180.f) degrees += 360.f;

    return degrees;
}

struct TracePoint {
    int tick;
    float x;  // degrees, to the right of the current aim
    float y;  // degrees, below the current aim
};

// The path of the aim, every point relative to the newest one. A point the player has since turned left from lies to the
// right of the center, a point the player has since looked down from lies above it, which is how the hand moved.
std::vector<TracePoint> BuildTracePath(const std::vector<Angle>& list) {
    std::vector<TracePoint> path;
    if (list.empty()) {
        return path;
    }

    const Angle& newest = list.back();
    path.reserve(list.size());
    for (const Angle& angle : list) {
        path.push_back({angle.tick, WrapDegrees(newest.yaw - angle.yaw), angle.pitch - newest.pitch});
    }

    return path;
}

bool FindTracePointAtTick(const std::vector<TracePoint>& path, int tick, TracePoint* point) {
    if (path.empty() || tick < path.front().tick || tick > path.back().tick) {
        return false;
    }

    size_t best = 0;
    int bestGap = INT32_MAX;
    for (size_t i = 0; i < path.size(); i++) {
        int gap = path[i].tick > tick ? path[i].tick - tick : tick - path[i].tick;
        if (gap < bestGap) {
            bestGap = gap;
            best = i;
        }
    }

    *point = path[best];

    return true;
}

// ---- Places and sizes of the panels, and how the mouse changes them ---------------------------------------------

enum PanelId { PANEL_GRAPH = 0, PANEL_MOUSE = 1, PANEL_COUNT = 2 };

struct PanelRect {
    float left = 0.f;
    float top = 0.f;
    float width = 0.f;
    float height = 0.f;
};

// x, y: the top left corner as fractions of the display, -1 until the panel is placed by the user (it then starts next
// to the keys panel). w, h: the size in pixels at 1080p, before the overlay scale.
struct PanelLayout {
    float x = -1.f;
    float y = -1.f;
    float w = 0.f;
    float h = 0.f;
};

const float DEFAULT_WIDTH[PANEL_COUNT] = {640.f, 240.f};
const float DEFAULT_HEIGHT[PANEL_COUNT] = {250.f, 240.f};
const float MIN_WIDTH[PANEL_COUNT] = {300.f, 140.f};
const float MIN_HEIGHT[PANEL_COUNT] = {150.f, 140.f};
const float MAX_WIDTH[PANEL_COUNT] = {1500.f, 520.f};
const float MAX_HEIGHT[PANEL_COUNT] = {700.f, 520.f};
const char* const PANEL_NAMES[PANEL_COUNT] = {"graph", "mouse"};

void SetDefaultLayouts(PanelLayout* layouts) {
    for (int i = 0; i < PANEL_COUNT; i++) {
        layouts[i] = PanelLayout{-1.f, -1.f, DEFAULT_WIDTH[i], DEFAULT_HEIGHT[i]};
    }
}

// "graph 0.12 0.40 640 250" per line. Anything unreadable leaves the default of that panel.
bool ParseLayoutText(const std::string& text, PanelLayout* layouts) {
    bool anyRead = false;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;

        char name[16];
        float x, y, w, h;
        if (sscanf(line.c_str(), "%15s %f %f %f %f", name, &x, &y, &w, &h) != 5) continue;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h)) continue;
        for (int i = 0; i < PANEL_COUNT; i++) {
            if (std::string(name) != PANEL_NAMES[i]) continue;
            layouts[i].x = (x >= 0.f && x <= 1.f && y >= 0.f && y <= 1.f) ? x : -1.f;
            layouts[i].y = (x >= 0.f && x <= 1.f && y >= 0.f && y <= 1.f) ? y : -1.f;
            layouts[i].w = ClampToRange(w, MIN_WIDTH[i], MAX_WIDTH[i]);
            layouts[i].h = ClampToRange(h, MIN_HEIGHT[i], MAX_HEIGHT[i]);
            anyRead = true;
        }
    }

    return anyRead;
}

std::string FormatLayoutText(const PanelLayout* layouts) {
    std::string text;
    for (int i = 0; i < PANEL_COUNT; i++) {
        char line[96];
        snprintf(line, sizeof(line), "%s %.4f %.4f %.1f %.1f\n", PANEL_NAMES[i], layouts[i].x, layouts[i].y, layouts[i].w,
                 layouts[i].h);
        text += line;
    }

    return text;
}

enum InteractionMode { MODE_NONE = 0, MODE_MOVE = 1, MODE_RESIZE = 2 };

struct Interaction {
    int panel = -1;
    int mode = MODE_NONE;
    float grabX = 0.f;
    float grabY = 0.f;
    float startMouseX = 0.f;
    float startMouseY = 0.f;
    float startWidth = 0.f;   // pixels
    float startHeight = 0.f;  // pixels
};

bool IsInsideRect(const PanelRect& rect, float x, float y) {
    return rect.width > 0.f && x >= rect.left && x <= rect.left + rect.width && y >= rect.top && y <= rect.top + rect.height;
}

// The last panel is drawn on top, so it gets the click first. The bottom right corner resizes, the rest moves. The place
// and size of the panel are written down at once so a panel that was at its default place doesn't jump.
bool BeginInteraction(const PanelRect* rects, PanelLayout* layouts, float scale, float displayWidth, float displayHeight,
                      float handleSize, float x, float y, Interaction* interaction) {
    if (displayWidth <= 0.f || displayHeight <= 0.f || scale <= 0.f) {
        return false;
    }

    for (int i = PANEL_COUNT - 1; i >= 0; i--) {
        const PanelRect& rect = rects[i];
        if (!IsInsideRect(rect, x, y)) {
            continue;
        }

        bool isInHandle = x >= rect.left + rect.width - handleSize && y >= rect.top + rect.height - handleSize;
        interaction->panel = i;
        interaction->mode = isInHandle ? MODE_RESIZE : MODE_MOVE;
        interaction->grabX = x - rect.left;
        interaction->grabY = y - rect.top;
        interaction->startMouseX = x;
        interaction->startMouseY = y;
        interaction->startWidth = rect.width;
        interaction->startHeight = rect.height;
        layouts[i].x = rect.left / displayWidth;
        layouts[i].y = rect.top / displayHeight;
        layouts[i].w = rect.width / scale;
        layouts[i].h = rect.height / scale;

        return true;
    }

    return false;
}

void ApplyInteraction(const Interaction& interaction, float x, float y, float scale, float displayWidth, float displayHeight,
                      PanelLayout* layouts) {
    if (interaction.panel < 0 || displayWidth <= 0.f || displayHeight <= 0.f || scale <= 0.f) {
        return;
    }

    PanelLayout& layout = layouts[interaction.panel];
    if (interaction.mode == MODE_MOVE) {
        float left = ClampToRange(x - interaction.grabX, 0.f, std::max(0.f, displayWidth - interaction.startWidth));
        float top = ClampToRange(y - interaction.grabY, 0.f, std::max(0.f, displayHeight - interaction.startHeight));
        layout.x = left / displayWidth;
        layout.y = top / displayHeight;
    } else if (interaction.mode == MODE_RESIZE) {
        float left = layout.x * displayWidth;
        float top = layout.y * displayHeight;
        float minWidth = MIN_WIDTH[interaction.panel];
        float minHeight = MIN_HEIGHT[interaction.panel];
        // Up to the edge of the screen, but never under the smallest size.
        float maxWidth = std::max(minWidth, std::min(MAX_WIDTH[interaction.panel], (displayWidth - left) / scale));
        float maxHeight = std::max(minHeight, std::min(MAX_HEIGHT[interaction.panel], (displayHeight - top) / scale));
        layout.w = ClampToRange((interaction.startWidth + (x - interaction.startMouseX)) / scale, minWidth, maxWidth);
        layout.h = ClampToRange((interaction.startHeight + (y - interaction.startMouseY)) / scale, minHeight, maxHeight);
    }
}

}  // namespace

void SetAccuracyPanelVisible(bool visible) {
    isVisible = visible;
    AccuracyPanelReset();
}

bool IsAccuracyPanelVisible() { return isVisible; }

void SetAccuracyLimit(float limit) { accuracyLimit = limit; }

void SetAccuracySmoothingTicks(float ticks) { smoothingTicks = ticks; }

void SetMouseTraceVisible(bool visible) {
    isMouseTraceVisible = visible;
    AccuracyPanelReset();
}

bool IsMouseTraceVisible() { return isMouseTraceVisible; }

void SetMouseTraceScale(float pixelsPerDegree) { mouseTraceScale = pixelsPerDegree; }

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
                // Seek or teleport: what was recorded doesn't lead to this position.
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
                // Stamped with the middle of the averaging window: the average describes the speed at that tick.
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

    // Clicks only stand in for the bullets while the ammo can't be read.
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
        // A reload or a new magazine raises the count, so a drop is always bullets fired. Several of them in one
        // step (fast playback) are spread over the ticks since the last read.
        int bullets = std::min(lastAmmo - clip, 8);
        for (int i = 1; i <= bullets; i++) {
            shots.push_back({lastAmmoTick + (tick - lastAmmoTick) * i / bullets});
        }
    }

    lastAmmoWeapon = weaponId;
    lastAmmo = clip;
    lastAmmoTick = tick;
}

void AccuracyPanelAddAngles(int tick, float pitch, float yaw) {
    if (!std::isfinite(pitch) || !std::isfinite(yaw)) {
        return;
    }

    std::lock_guard<std::mutex> lock(dataMutex);

    if (!angles.empty()) {
        int elapsedTicks = tick - angles.back().tick;
        if (elapsedTicks == 0) {
            return;
        }
        if (elapsedTicks < 0 || elapsedTicks > MAX_GAP_TICKS) {
            angles.clear();
        }
    }

    angles.push_back({tick, pitch, yaw});
    while (!angles.empty() && tick - angles.front().tick > ANGLE_HISTORY_TICKS) {
        angles.pop_front();
    }
}

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "overlay.h"
#include "overlay_palette.h"

namespace {

// Highest speed of the vertical axis, above every weapon's maximum speed.
constexpr float GRAPH_MAX_SPEED = 260.f;

std::mutex layoutMutex;
PanelLayout layouts[PANEL_COUNT];
PanelRect published[PANEL_COUNT];
float publishedScale = 1.f;
float publishedDisplayWidth = 0.f;
float publishedDisplayHeight = 0.f;
Interaction interaction;
std::atomic<int> activePanel{-1};
bool layoutLoaded = false;

// The places are kept in the game's cfg folder (game/csgo/cfg/overlay_layout.txt), next to the plugin's own folder: that
// folder is emptied when the plugin is removed, the cfg one is not.
std::string LayoutFilePath() {
    HMODULE module = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)&LayoutFilePath, &module)) {
        return "";
    }

    char buffer[MAX_PATH];
    DWORD length = GetModuleFileNameA(module, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return "";
    }

    // .../game/csgo/csdm/bin/server.dll -> .../game/csgo
    std::string path(buffer, length);
    for (int i = 0; i < 3; i++) {
        size_t slash = path.find_last_of("\\/");
        if (slash == std::string::npos) {
            return "";
        }
        path.resize(slash);
    }

    return path + "\\cfg\\overlay_layout.txt";
}

// Under layoutMutex. Defaults first, then what the user saved.
void EnsureLayoutLoaded() {
    if (layoutLoaded) {
        return;
    }
    layoutLoaded = true;
    SetDefaultLayouts(layouts);

    std::string path = LayoutFilePath();
    if (path.empty()) {
        return;
    }
    FILE* file = fopen(path.c_str(), "rb");
    if (file == NULL) {
        return;
    }
    std::string text;
    char chunk[256];
    size_t read;
    while ((read = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        text.append(chunk, read);
    }
    fclose(file);
    ParseLayoutText(text, layouts);
}

void SaveLayoutFile() {
    std::string text;
    {
        std::lock_guard<std::mutex> lock(layoutMutex);
        text = FormatLayoutText(layouts);
    }

    std::string path = LayoutFilePath();
    if (path.empty()) {
        return;
    }
    FILE* file = fopen(path.c_str(), "wb");
    if (file == NULL) {
        return;
    }
    fwrite(text.data(), 1, text.size(), file);
    fclose(file);
}

ImU32 WithAlpha(ImU32 color, int alpha) { return (color & 0x00FFFFFFu) | ((ImU32)alpha << 24); }

void AddLabel(ImDrawList* drawList, ImVec2 position, float fontSize, ImU32 color, const char* text) {
    drawList->AddText(ImGui::GetFont(), fontSize, position, color, text);
}

ImVec2 TextSize(float fontSize, const char* text) {
    return ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.f, text);
}

void AddDashedHorizontalLine(ImDrawList* drawList, float left, float right, float y, ImU32 color, float dash,
                             float thickness) {
    for (float x = left; x < right; x += dash * 2.f) {
        drawList->AddLine(ImVec2(x, y), ImVec2(x + dash < right ? x + dash : right, y), color, thickness);
    }
}

// The rounded glass background, and a grip in the bottom right corner that says the panel can be resized.
void DrawFrame(ImDrawList* drawList, const PanelRect& r, float scale, float opacity, bool highlighted) {
    ImVec2 start = ImVec2(r.left, r.top);
    ImVec2 end = ImVec2(r.left + r.width, r.top + r.height);
    float rounding = 12.f * scale;
    drawList->AddRectFilled(start, end,
                            ImGui::ColorConvertFloat4ToU32(ToBackgroundColor(overlayPanelBackgroundColor, opacity)), rounding);
    drawList->AddRect(start, end, highlighted ? overlayActiveBorderColor.ToU32() : WithAlpha(overlayBorderColor.ToU32(), 150),
                      rounding, 0, (highlighted ? 2.f : 1.f) * scale);

    float grip = 12.f * scale;
    float inset = 5.f * scale;
    ImU32 gripColor = highlighted ? overlayActiveBorderColor.ToU32() : WithAlpha(overlayMutedTextColor.ToU32(), 110);
    drawList->AddTriangleFilled(ImVec2(end.x - inset - grip, end.y - inset), ImVec2(end.x - inset, end.y - inset - grip),
                                ImVec2(end.x - inset, end.y - inset), gripColor);
}

void DrawGraphPanel(ImDrawList* drawList, const PanelRect& r, float scale, float opacity, bool highlighted,
                    const std::vector<Sample>& sampleCopy, const std::vector<Shot>& shotCopy) {
    DrawFrame(drawList, r, scale, opacity, highlighted);

    float right = r.left + r.width;
    float bottom = r.top + r.height;
    float limit = accuracyLimit;
    bool hasData = !sampleCopy.empty();
    int latestTick = hasData ? sampleCopy.back().tick : 0;
    float currentSpeed = hasData ? sampleCopy.back().speed : 0.f;

    ImU32 orange = overlayTerroristColor.ToU32();
    ImU32 white = overlayTextColor.ToU32();
    ImU32 muted = overlayMutedTextColor.ToU32();
    ImU32 green = overlayActiveBorderColor.ToU32();

    float padding = 12.f * scale;
    float fontSize = ImGui::GetFontSize() * scale;
    float bigFontSize = fontSize * 2.1f;
    char text[64];

    // Header: state and distance to the limit on the left, speed on the right.
    if (hasData) {
        bool isAccurate = currentSpeed <= limit;
        ImU32 stateColor = isAccurate ? green : orange;
        float dotRadius = 4.5f * scale;
        drawList->AddCircleFilled(ImVec2(r.left + padding + dotRadius, r.top + padding + fontSize * 0.7f), dotRadius, stateColor);
        AddLabel(drawList, ImVec2(r.left + padding + dotRadius * 2.f + 7.f * scale, r.top + padding), fontSize * 1.2f,
                 stateColor, isAccurate ? "ACCURATE" : "MOVING");
        snprintf(text, sizeof(text), "%d %s limit", (int)(fabsf(currentSpeed - limit) + 0.5f), isAccurate ? "under" : "over");
        AddLabel(drawList, ImVec2(r.left + padding, r.top + padding + fontSize * 1.6f), fontSize * 0.9f, muted, text);

        snprintf(text, sizeof(text), "%d", (int)(currentSpeed + 0.5f));
        ImVec2 speedSize = TextSize(bigFontSize, text);
        AddLabel(drawList, ImVec2(right - padding - speedSize.x - fontSize * 2.4f, r.top + padding * 0.5f), bigFontSize, white, text);
        AddLabel(drawList, ImVec2(right - padding - fontSize * 2.2f, r.top + padding + fontSize * 1.3f), fontSize * 0.9f, muted, "u/s");
    } else {
        AddLabel(drawList, ImVec2(r.left + padding, r.top + padding), fontSize, muted, "Waiting for the player to move...");
    }

    float graphLeft = r.left + padding;
    float graphRight = right - padding;
    float graphTop = r.top + padding + fontSize * 3.5f;
    float graphBottom = bottom - padding - fontSize * 1.5f;
    float graphWidth = graphRight - graphLeft;
    float graphHeight = graphBottom - graphTop;
    if (graphWidth <= 0.f || graphHeight <= 0.f) {
        return;
    }

    auto toX = [&](int tick) { return graphRight - (float)(latestTick - tick) / (float)HISTORY_TICKS * graphWidth; };
    auto toY = [&](float speed) { return graphBottom - ClampToRange(speed / GRAPH_MAX_SPEED, 0.f, 1.f) * graphHeight; };

    drawList->AddLine(ImVec2(graphLeft, graphBottom), ImVec2(graphRight, graphBottom), WithAlpha(muted, 90), 1.f * scale);
    AddDashedHorizontalLine(drawList, graphLeft, graphRight, toY(limit), WithAlpha(white, 110), 5.f * scale, 1.3f * scale);

    // Soft area under the line, then the line itself: orange above the limit, white under it.
    for (size_t i = 1; i < sampleCopy.size(); i++) {
        const Sample& previous = sampleCopy[i - 1];
        const Sample& current = sampleCopy[i];
        ImVec2 area[4] = {ImVec2(toX(previous.tick), toY(previous.speed)), ImVec2(toX(current.tick), toY(current.speed)),
                          ImVec2(toX(current.tick), graphBottom), ImVec2(toX(previous.tick), graphBottom)};
        drawList->AddConvexPolyFilled(area, 4, WithAlpha(orange, 34));
    }
    for (size_t i = 1; i < sampleCopy.size(); i++) {
        const Sample& previous = sampleCopy[i - 1];
        const Sample& current = sampleCopy[i];
        drawList->AddLine(ImVec2(toX(previous.tick), toY(previous.speed)), ImVec2(toX(current.tick), toY(current.speed)),
                          current.speed > limit ? orange : white, 2.6f * scale);
    }

    float markerRadius = 5.5f * scale;
    float markerThickness = 2.2f * scale;
    for (const Shot& shot : shotCopy) {
        float shotSpeed = 0.f;
        if (!FindSpeedAtTick(sampleCopy, shot.tick, &shotSpeed)) {
            continue;
        }

        ImVec2 center = ImVec2(toX(shot.tick), toY(shotSpeed));
        if (center.x < graphLeft - markerRadius) {
            continue;
        }

        bool isAccurate = shotSpeed <= limit;
        ImU32 color = isAccurate ? white : orange;
        drawList->AddCircleFilled(center, markerRadius * 1.9f, WithAlpha(color, 38));
        if (isAccurate) {
            drawList->AddCircleFilled(center, markerRadius, color);
        } else {
            drawList->AddLine(ImVec2(center.x - markerRadius, center.y - markerRadius),
                              ImVec2(center.x + markerRadius, center.y + markerRadius), color, markerThickness);
            drawList->AddLine(ImVec2(center.x + markerRadius, center.y - markerRadius),
                              ImVec2(center.x - markerRadius, center.y + markerRadius), color, markerThickness);
        }
    }

    snprintf(text, sizeof(text), "limit %d    X = fired too fast    O = fired accurately", (int)(limit + 0.5f));
    AddLabel(drawList, ImVec2(r.left + padding, graphBottom + 4.f * scale), fontSize * 0.8f, muted, text);
}

void DrawMousePanel(ImDrawList* drawList, const PanelRect& r, float scale, float opacity, bool highlighted,
                    const std::vector<Angle>& angleCopy, const std::vector<Shot>& shotCopy) {
    DrawFrame(drawList, r, scale, opacity, highlighted);

    float right = r.left + r.width;
    float bottom = r.top + r.height;
    float padding = 12.f * scale;
    float fontSize = ImGui::GetFontSize() * scale;
    ImU32 white = overlayTextColor.ToU32();
    ImU32 muted = overlayMutedTextColor.ToU32();
    ImU32 orange = overlayTerroristColor.ToU32();

    AddLabel(drawList, ImVec2(r.left + padding, r.top + padding * 0.7f), fontSize * 1.05f, muted, "MOUSE");

    ImVec2 bodyMin = ImVec2(r.left + padding, r.top + padding + fontSize * 1.3f);
    ImVec2 bodyMax = ImVec2(right - padding, bottom - padding);
    if (bodyMax.x <= bodyMin.x || bodyMax.y <= bodyMin.y) {
        return;
    }
    ImVec2 center = ImVec2((bodyMin.x + bodyMax.x) * 0.5f, (bodyMin.y + bodyMax.y) * 0.5f);
    float pixelsPerDegree = mouseTraceScale * scale;

    drawList->PushClipRect(bodyMin, bodyMax, true);

    // Guides: the center is where the aim is now, the rings are 2 and 5 degrees away.
    drawList->AddLine(ImVec2(bodyMin.x, center.y), ImVec2(bodyMax.x, center.y), WithAlpha(white, 22), 1.f * scale);
    drawList->AddLine(ImVec2(center.x, bodyMin.y), ImVec2(center.x, bodyMax.y), WithAlpha(white, 22), 1.f * scale);
    const float ringDegrees[2] = {2.f, 5.f};
    for (float degrees : ringDegrees) {
        float radius = degrees * pixelsPerDegree;
        drawList->AddCircle(center, radius, WithAlpha(white, 30), 48, 1.f * scale);
        char label[16];
        snprintf(label, sizeof(label), "%d deg", (int)degrees);
        AddLabel(drawList, ImVec2(center.x + 3.f * scale, center.y - radius - fontSize * 0.85f), fontSize * 0.75f, WithAlpha(muted, 170), label);
    }

    std::vector<TracePoint> path = BuildTracePath(angleCopy);
    if (path.size() < 2) {
        AddLabel(drawList, ImVec2(bodyMin.x, bodyMin.y), fontSize * 0.9f, muted, "Waiting for mouse movement...");
    } else {
        // Older parts fade out: the hand moves from the faint end to the bright end, which is the current aim.
        size_t last = path.size() - 1;
        for (size_t i = 1; i < path.size(); i++) {
            float age = (float)i / (float)last;
            int alpha = 30 + (int)(225.f * age * sqrtf(age));
            drawList->AddLine(ImVec2(center.x + path[i - 1].x * pixelsPerDegree, center.y + path[i - 1].y * pixelsPerDegree),
                              ImVec2(center.x + path[i].x * pixelsPerDegree, center.y + path[i].y * pixelsPerDegree),
                              WithAlpha(white, alpha), 2.f * scale);
        }
        for (const Shot& shot : shotCopy) {
            TracePoint point;
            if (!FindTracePointAtTick(path, shot.tick, &point)) {
                continue;
            }
            ImVec2 at = ImVec2(center.x + point.x * pixelsPerDegree, center.y + point.y * pixelsPerDegree);
            drawList->AddCircleFilled(at, 7.f * scale, WithAlpha(orange, 50));
            drawList->AddCircleFilled(at, 3.8f * scale, orange);
        }
    }

    float arm = 6.f * scale;
    drawList->AddLine(ImVec2(center.x - arm, center.y), ImVec2(center.x + arm, center.y), white, 1.6f * scale);
    drawList->AddLine(ImVec2(center.x, center.y - arm), ImVec2(center.x, center.y + arm), white, 1.6f * scale);

    drawList->PopClipRect();
}

}  // namespace

void DrawAccuracyPanels(ImVec2 keysPosition, ImVec2 keysSize, ImVec2 displaySize, float scale, float opacity) {
    bool shown[PANEL_COUNT] = {isVisible, isMouseTraceVisible};
    if (displaySize.x <= 0.f || displaySize.y <= 0.f || scale <= 0.f) {
        return;
    }

    PanelLayout layoutCopy[PANEL_COUNT];
    {
        std::lock_guard<std::mutex> lock(layoutMutex);
        EnsureLayoutLoaded();
        for (int i = 0; i < PANEL_COUNT; i++) layoutCopy[i] = layouts[i];
    }

    // Where each panel is: the user's place, or next to the keys panel until the user moves it.
    float gap = 8.f * scale;
    PanelRect rects[PANEL_COUNT];
    for (int i = 0; i < PANEL_COUNT; i++) {
        if (!shown[i]) {
            continue;
        }

        float width = std::min(ClampToRange(layoutCopy[i].w, MIN_WIDTH[i], MAX_WIDTH[i]) * scale, displaySize.x);
        float height = std::min(ClampToRange(layoutCopy[i].h, MIN_HEIGHT[i], MAX_HEIGHT[i]) * scale, displaySize.y);
        float left;
        float top;
        if (layoutCopy[i].x >= 0.f && layoutCopy[i].y >= 0.f) {
            left = layoutCopy[i].x * displaySize.x;
            top = layoutCopy[i].y * displaySize.y;
        } else if (i == PANEL_GRAPH) {
            left = keysPosition.x + keysSize.x - width;
            top = keysPosition.y - height - gap;
            if (top < 0.f) {
                top = keysPosition.y + keysSize.y + gap;
            }
        } else if (rects[PANEL_GRAPH].width > 0.f) {
            left = rects[PANEL_GRAPH].left - gap - width;
            top = rects[PANEL_GRAPH].top;
            if (left < 0.f) {
                left = rects[PANEL_GRAPH].left + rects[PANEL_GRAPH].width + gap;
            }
        } else {
            left = keysPosition.x - gap - width;
            top = keysPosition.y;
        }

        rects[i] = PanelRect{ClampToRange(left, 0.f, displaySize.x - width), ClampToRange(top, 0.f, displaySize.y - height), width, height};
    }

    {
        std::lock_guard<std::mutex> lock(layoutMutex);
        for (int i = 0; i < PANEL_COUNT; i++) published[i] = rects[i];
        publishedScale = scale;
        publishedDisplayWidth = displaySize.x;
        publishedDisplayHeight = displaySize.y;
    }

    std::vector<Sample> sampleCopy;
    std::vector<Shot> shotCopy;
    std::vector<Angle> angleCopy;
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        sampleCopy.assign(samples.begin(), samples.end());
        shotCopy.assign(shots.begin(), shots.end());
        angleCopy.assign(angles.begin(), angles.end());
    }

    float cursorX = 0.f;
    float cursorY = 0.f;
    bool hasCursor = OverlayGetCursorPositionInWindow(&cursorX, &cursorY);
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    for (int i = 0; i < PANEL_COUNT; i++) {
        if (!shown[i]) {
            continue;
        }
        bool highlighted = activePanel == i || (activePanel < 0 && hasCursor && IsInsideRect(rects[i], cursorX, cursorY));
        if (i == PANEL_GRAPH) {
            DrawGraphPanel(drawList, rects[i], scale, opacity, highlighted, sampleCopy, shotCopy);
        } else {
            DrawMousePanel(drawList, rects[i], scale, opacity, highlighted, angleCopy, shotCopy);
        }
    }
}

void AccuracyPanelsHide() {
    std::lock_guard<std::mutex> lock(layoutMutex);
    for (int i = 0; i < PANEL_COUNT; i++) published[i] = PanelRect{};
}

bool AccuracyPanelsHandleMouseDown(float x, float y) {
    std::lock_guard<std::mutex> lock(layoutMutex);
    EnsureLayoutLoaded();

    Interaction started;
    if (!BeginInteraction(published, layouts, publishedScale, publishedDisplayWidth, publishedDisplayHeight,
                          18.f * publishedScale, x, y, &started)) {
        return false;
    }

    interaction = started;
    activePanel = started.panel;

    return true;
}

bool AccuracyPanelsHandleMouseMove(float x, float y, bool isLeftButtonHeld) {
    bool released = false;
    {
        std::lock_guard<std::mutex> lock(layoutMutex);
        if (interaction.panel < 0) {
            return false;
        }

        if (isLeftButtonHeld) {
            ApplyInteraction(interaction, x, y, publishedScale, publishedDisplayWidth, publishedDisplayHeight, layouts);

            return true;
        }

        // The game owns the mouse capture, so a release outside of the window can be missed.
        interaction = Interaction{};
        activePanel = -1;
        released = true;
    }

    if (released) {
        SaveLayoutFile();
    }

    return false;
}

bool AccuracyPanelsHandleMouseUp(float x, float y) {
    (void)x;
    (void)y;
    {
        std::lock_guard<std::mutex> lock(layoutMutex);
        if (interaction.panel < 0) {
            return false;
        }
        interaction = Interaction{};
        activePanel = -1;
    }
    SaveLayoutFile();

    return true;
}

void AccuracyPanelsCancelDrag() {
    bool wasActive = false;
    {
        std::lock_guard<std::mutex> lock(layoutMutex);
        wasActive = interaction.panel >= 0;
        interaction = Interaction{};
        activePanel = -1;
    }
    if (wasActive) {
        SaveLayoutFile();
    }
}

bool AccuracyPanelsIsMouseBusy() {
    if (activePanel >= 0) {
        return true;
    }

    float x = 0.f;
    float y = 0.f;
    if (!OverlayGetCursorPositionInWindow(&x, &y)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(layoutMutex);
    for (int i = 0; i < PANEL_COUNT; i++) {
        if (IsInsideRect(published[i], x, y)) {
            return true;
        }
    }

    return false;
}

#endif
