#include "buttons_panel.h"

#include <cstdio>

#include "maths.h"
#include "overlay_palette.h"

// InputBitMask_t values copied rather than included from in_buttons.h because this file is also built into the Vulkan
// layer, which doesn't depend on the SDK (in_buttons.h pulls tier0/platform.h).
constexpr uint64_t BUTTON_ATTACK = 0x1;
constexpr uint64_t BUTTON_ATTACK2 = 0x800;
constexpr uint64_t BUTTON_JUMP = 0x2;
constexpr uint64_t BUTTON_DUCK = 0x4;
constexpr uint64_t BUTTON_FORWARD = 0x8;
constexpr uint64_t BUTTON_BACK = 0x10;
constexpr uint64_t BUTTON_USE = 0x20;
constexpr uint64_t BUTTON_MOVE_LEFT = 0x200;
constexpr uint64_t BUTTON_MOVE_RIGHT = 0x400;
constexpr uint64_t BUTTON_RELOAD = 0x2000;
constexpr uint64_t BUTTON_SPEED = 0x10000;
constexpr uint64_t BUTTON_LOOK_AT_WEAPON = 0x800000000;

constexpr ImU32 keyIdleFill = IM_COL32(18, 21, 27, 175);
constexpr ImU32 keyIdleBorder = IM_COL32(64, 72, 86, 170);
constexpr ImU32 keyIdleText = IM_COL32(215, 222, 232, 235);

constexpr ImU32 keyPressedFill = IM_COL32(132, 235, 65, 230);
constexpr ImU32 keyPressedBorder = IM_COL32(170, 250, 110, 255);
constexpr ImU32 keyPressedText = IM_COL32(14, 17, 22, 255);

static void DrawKey(ImDrawList* drawList, ImVec2 position, ImVec2 size, const char* label, bool isPressed,
                    float scale) {
    ImVec2 end = ImVec2(position.x + size.x, position.y + size.y);
    float rounding = 7.f * scale;
    drawList->AddRectFilled(position, end, isPressed ? keyPressedFill : keyIdleFill, rounding);
    drawList->AddRect(position, end, isPressed ? keyPressedBorder : keyIdleBorder, rounding, 0,
                      (isPressed ? 1.5f : 1.1f) * scale);

    float fontSize = ImGui::GetFontSize() * scale * 0.92f;
    ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.f, label);
    ImVec2 textPosition = ImVec2(position.x + (size.x - textSize.x) * 0.5f, position.y + (size.y - textSize.y) * 0.5f);
    drawList->AddText(ImGui::GetFont(), fontSize, textPosition, isPressed ? keyPressedText : keyIdleText, label);
}

static void DrawMouse(ImDrawList* drawList, ImVec2 position, ImVec2 size, bool isLeftPressed, bool isRightPressed,
                      float scale) {
    ImVec2 end = ImVec2(position.x + size.x, position.y + size.y);
    float rounding = size.x * 0.45f;
    float gap = 3.f * scale;
    float middle = position.x + size.x * 0.5f;

    drawList->AddRectFilled(position, ImVec2(middle - gap * 0.5f, end.y),
                            isLeftPressed ? keyPressedFill : keyIdleFill, rounding, ImDrawFlags_RoundCornersTopLeft);
    drawList->AddRectFilled(ImVec2(middle + gap * 0.5f, position.y), end,
                            isRightPressed ? keyPressedFill : keyIdleFill, rounding, ImDrawFlags_RoundCornersTopRight);

    float wheelWidth = 4.f * scale;
    drawList->AddRectFilled(ImVec2(middle - wheelWidth * 0.5f, position.y + size.y * 0.22f),
                            ImVec2(middle + wheelWidth * 0.5f, position.y + size.y * 0.65f),
                            IM_COL32(130, 138, 150, 200), wheelWidth * 0.5f);

    drawList->AddRect(position, end, (isLeftPressed || isRightPressed) ? keyPressedBorder : keyIdleBorder, rounding,
                      ImDrawFlags_RoundCornersTop, 1.2f * scale);
}

ButtonsPanelLayout DrawButtonsPanel(const ButtonsPanelState& state, ImVec2 displaySize) {
    ButtonsPanelLayout layout = {};
    if (displaySize.x <= 0.f || displaySize.y <= 0.f) {
        return layout;
    }

    ImDrawList* drawList = ImGui::GetForegroundDrawList();

    float scale = displaySize.y / 1080.f * state.scale;
    float keySize = 42.f * scale;
    float spacing = 5.f * scale;
    float padding = 8.f * scale;
    float wideKeyWidth = keySize * 2.15f;

    float keyboardWidth = wideKeyWidth + spacing + keySize * 3 + spacing * 2;
    float mouseWidth = keySize * 1.45f;
    float contentWidth = keyboardWidth + spacing * 2.5f + mouseWidth;
    float contentHeight = keySize * 3 + spacing * 2;
    ImVec2 panelSize = ImVec2(contentWidth + padding * 2, contentHeight + padding * 2);

    ImVec2 panelPosition =
        ImVec2(state.fractionX * displaySize.x - panelSize.x, state.fractionY * displaySize.y - panelSize.y * 0.5f);
    panelPosition.x = ClampToRange(panelPosition.x, 0.f, displaySize.x - panelSize.x);
    panelPosition.y = ClampToRange(panelPosition.y, 0.f, displaySize.y - panelSize.y);

    ImVec2 panelEnd = ImVec2(panelPosition.x + panelSize.x, panelPosition.y + panelSize.y);

    // No background box by default; only show a subtle outline + resize grip when hovered or dragged.
    if (state.isHighlighted) {
        drawList->AddRect(panelPosition, panelEnd, overlayHighlightedBorderColor.ToU32(), 8.f * scale, 0, 1.5f * scale);
        float g = 10.f * scale;
        ImU32 gripCol = overlayMutedTextColor.ToU32();
        drawList->AddLine(ImVec2(panelEnd.x - g - 3.f * scale, panelEnd.y - 3.f * scale),
                          ImVec2(panelEnd.x - 3.f * scale, panelEnd.y - g - 3.f * scale), gripCol, 1.5f * scale);
    }

    float left = panelPosition.x + padding;
    float top = panelPosition.y + padding;
    float movementLeft = left + wideKeyWidth + spacing;
    float bottomTop = top + (keySize + spacing) * 2;

    DrawKey(drawList, ImVec2(left, top), ImVec2(wideKeyWidth, keySize), "INSPECT",
            (state.buttons & BUTTON_LOOK_AT_WEAPON) != 0, scale);
    DrawKey(drawList, ImVec2(left, top + keySize + spacing), ImVec2(wideKeyWidth, keySize), "WALK",
            (state.buttons & BUTTON_SPEED) != 0, scale);
    DrawKey(drawList, ImVec2(left, bottomTop), ImVec2(wideKeyWidth, keySize), "DUCK",
            (state.buttons & BUTTON_DUCK) != 0, scale);

    float movementWidth = keySize * 3 + spacing * 2;
    float bottomKeyWidth = (movementWidth - spacing) * 0.5f;
    DrawKey(drawList, ImVec2(movementLeft, bottomTop), ImVec2(bottomKeyWidth, keySize), "RELOAD",
            (state.buttons & BUTTON_RELOAD) != 0, scale);
    DrawKey(drawList, ImVec2(movementLeft + bottomKeyWidth + spacing, bottomTop), ImVec2(bottomKeyWidth, keySize),
            "USE", (state.buttons & BUTTON_USE) != 0, scale);

    DrawKey(drawList, ImVec2(movementLeft + keySize + spacing, top), ImVec2(keySize, keySize), "W",
            (state.buttons & BUTTON_FORWARD) != 0, scale);
    DrawKey(drawList, ImVec2(movementLeft, top + keySize + spacing), ImVec2(keySize, keySize), "A",
            (state.buttons & BUTTON_MOVE_LEFT) != 0, scale);
    DrawKey(drawList, ImVec2(movementLeft + keySize + spacing, top + keySize + spacing), ImVec2(keySize, keySize), "S",
            (state.buttons & BUTTON_BACK) != 0, scale);
    DrawKey(drawList, ImVec2(movementLeft + (keySize + spacing) * 2, top + keySize + spacing), ImVec2(keySize, keySize),
            "D", (state.buttons & BUTTON_MOVE_RIGHT) != 0, scale);

    float mouseLeft = left + keyboardWidth + spacing * 2.5f;
    DrawMouse(drawList, ImVec2(mouseLeft, top), ImVec2(mouseWidth, keySize * 2 + spacing),
              (state.buttons & BUTTON_ATTACK) != 0, (state.buttons & BUTTON_ATTACK2) != 0, scale);
    DrawKey(drawList, ImVec2(mouseLeft, bottomTop), ImVec2(mouseWidth, keySize), "JUMP",
            (state.buttons & BUTTON_JUMP) != 0, scale);

    layout.position = panelPosition;
    layout.size = panelSize;

    return layout;
}
