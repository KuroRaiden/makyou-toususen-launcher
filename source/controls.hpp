#pragma once

#include "core.hpp"
#include <imgui.h>
#include <algorithm>
#include <optional>

struct Action { const char* name; int retro, button; SDL_Scancode key; };
inline constexpr Action actions[] = {
    {"Move up", RETRO_DEVICE_ID_JOYPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_SCANCODE_UP},
    {"Move down", RETRO_DEVICE_ID_JOYPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_SCANCODE_DOWN},
    {"Move left", RETRO_DEVICE_ID_JOYPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_SCANCODE_LEFT},
    {"Move right", RETRO_DEVICE_ID_JOYPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_SCANCODE_RIGHT},
    {"A", RETRO_DEVICE_ID_JOYPAD_Y, SDL_GAMEPAD_BUTTON_WEST, SDL_SCANCODE_A},
    {"B", RETRO_DEVICE_ID_JOYPAD_B, SDL_GAMEPAD_BUTTON_SOUTH, SDL_SCANCODE_S},
    {"C", RETRO_DEVICE_ID_JOYPAD_A, SDL_GAMEPAD_BUTTON_EAST, SDL_SCANCODE_D},
    {"X", RETRO_DEVICE_ID_JOYPAD_L, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_SCANCODE_Q},
    {"Y", RETRO_DEVICE_ID_JOYPAD_X, SDL_GAMEPAD_BUTTON_NORTH, SDL_SCANCODE_W},
    {"Z", RETRO_DEVICE_ID_JOYPAD_R, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_SCANCODE_E},
    {"Start", RETRO_DEVICE_ID_JOYPAD_START, SDL_GAMEPAD_BUTTON_START, SDL_SCANCODE_RETURN},
    {"Mode", RETRO_DEVICE_ID_JOYPAD_SELECT, SDL_GAMEPAD_BUTTON_BACK, SDL_SCANCODE_R},
};
using Profile = std::array<int, std::size(actions)>;

inline Profile defaultProfile() {
    Profile profile;
    std::ranges::transform(actions, profile.begin(), &Action::button);
    return profile;
}

inline std::string bindingName(int value) {
    switch (value) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return "South / Cross";
    case SDL_GAMEPAD_BUTTON_EAST: return "East / Circle";
    case SDL_GAMEPAD_BUTTON_WEST: return "West / Square";
    case SDL_GAMEPAD_BUTTON_NORTH: return "North / Triangle";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-pad up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-pad down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-pad left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-pad right";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "Left shoulder";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "Right shoulder";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "Left stick click";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "Right stick click";
    case SDL_GAMEPAD_BUTTON_START: return "Start / Options";
    case SDL_GAMEPAD_BUTTON_BACK: return "Back / Share";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "Guide / Home";
    case SDL_GAMEPAD_BUTTON_INVALID: return "Unbound";
    default:
        if (const char* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(value))) return name;
        return "Unbound";
    }
}

class Pads {
public:
    ~Pads() { for (auto* pad : devices) if (pad) SDL_CloseGamepad(pad); }
    void update() {
        for (auto*& pad : devices) {
            if (pad && !SDL_GamepadConnected(pad)) {
                SDL_CloseGamepad(pad);
                pad = nullptr;
            }
        }
        int count = 0;
        SDL_JoystickID* found = SDL_GetGamepads(&count);
        for (int i = 0; i < count; ++i) {
            if (std::ranges::any_of(devices, [&](auto* pad) {
                return pad && SDL_GetGamepadID(pad) == found[i];
            })) continue;
            auto next = std::ranges::find(devices, nullptr);
            if (next == devices.end()) break;
            *next = SDL_OpenGamepad(found[i]);
        }
        SDL_free(found);
    }
    SDL_Gamepad* get(int slot) const { return devices[slot]; }
#ifdef MAKYOU_UI_TEST
    void testDevice(int slot, SDL_JoystickID id) {
        if (devices[slot]) SDL_CloseGamepad(devices[slot]);
        devices[slot] = SDL_OpenGamepad(id);
    }
#endif
    uint16_t input(int slot, const Profile& profile, bool keyboard) const {
        SDL_Gamepad* pad = devices[slot];
        const bool* keys = SDL_GetKeyboardState(nullptr);
        uint16_t output = 0;
        for (size_t i = 0; i < profile.size(); ++i) {
            const auto binding = profile[i];
            bool held = pad && binding >= 0 && SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(binding));
            if (pad && i < 4 && binding == actions[i].button) {
                const auto axis = SDL_GetGamepadAxis(pad, i < 2 ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_LEFTX);
                held |= (i % 2 == 0) ? axis < -16000 : axis > 16000;
            }
            if (held || (keyboard && keys[actions[i].key])) output |= static_cast<uint16_t>(1u << actions[i].retro);
        }
        constexpr uint16_t vertical = (1u << RETRO_DEVICE_ID_JOYPAD_UP) | (1u << RETRO_DEVICE_ID_JOYPAD_DOWN);
        constexpr uint16_t horizontal = (1u << RETRO_DEVICE_ID_JOYPAD_LEFT) | (1u << RETRO_DEVICE_ID_JOYPAD_RIGHT);
        if ((output & vertical) == vertical) output &= ~vertical;
        if ((output & horizontal) == horizontal) output &= ~horizontal;
        return output;
    }
private:
    std::array<SDL_Gamepad*, 4> devices{};
};

class BindingCapture {
public:
    bool active() const { return target.has_value(); }
    bool isAction(size_t action) const { return target && target->action == action; }
    void begin(int player, size_t action, SDL_Gamepad* pad) {
        if (pad) target = Target{player, action, SDL_GetGamepadID(pad)};
    }
    void cancel() { target.reset(); }
    void disconnected(SDL_JoystickID device) {
        if (target && target->device == device) cancel();
    }
    bool applyButton(const SDL_GamepadButtonEvent& button, std::array<Profile, 4>& profiles) {
        if (!target || target->device != button.which || button.button >= SDL_GAMEPAD_BUTTON_COUNT)
            return false;
        profiles[target->player][target->action] = button.button;
        release = button;
        cancel();
        return true;
    }
    void clearBinding(std::array<Profile, 4>& profiles) {
        if (!target) return;
        profiles[target->player][target->action] = SDL_GAMEPAD_BUTTON_INVALID;
        cancel();
    }
    bool blocksMenuInput() {
        if (active()) return true;
        if (!release.which) return false;
        auto* pad = SDL_GetGamepadFromID(release.which);
        if (pad && SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(release.button))) return true;
        release = {};
        // A quick tap can press and release between two UI frames. Drain one
        // frame before returning that button to menu navigation.
        return true;
    }

private:
    struct Target { int player; size_t action; SDL_JoystickID device; };
    std::optional<Target> target;
    SDL_GamepadButtonEvent release{};
};

inline bool controls(std::array<Profile, 4>& profiles, const Pads& pads, int& player, BindingCapture& mapping) {
    bool dirty = false;
    ImGui::TextUnformatted("Gameplay bindings");
    ImGui::TextDisabled("Menus: South / Cross accepts. East / Circle goes back.");
    ImGui::Spacing();
    for (int slot = 0; slot < 4; ++slot) {
        if (slot) ImGui::SameLine();
        char label[24];
        SDL_snprintf(label, sizeof label, "Controller %d", slot + 1);
        if (ImGui::Selectable(label, slot == player, 0, ImVec2(111, 25)) && slot != player) {
            player = slot;
            mapping.cancel();
        }
    }
    auto* pad = pads.get(player);
    ImGui::TextDisabled("%s", pad ? SDL_GetGamepadName(pad) : "Connect a controller to map this slot.");
    ImGui::AlignTextToFramePadding();
    if (mapping.active()) {
        ImGui::TextUnformatted("Press a button on this controller.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Cancel (Esc)")) mapping.cancel();
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear binding")) {
            mapping.clearBinding(profiles);
            dirty = true;
        }
    } else {
        ImGui::TextDisabled("Select a binding, then press a button.");
    }
    ImGui::Spacing();
    auto& profile = profiles[player];
    if (ImGui::BeginTable("Bindings", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Game action", ImGuiTableColumnFlags_WidthStretch, 1);
        ImGui::TableSetupColumn("Controller button", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Keyboard P1", ImGuiTableColumnFlags_WidthStretch, 0.75f);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < profile.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(actions[i].name);
            ImGui::TableNextColumn();
            const bool listening = mapping.isAction(i);
            const auto label = (listening ? "Press a button..." : bindingName(profile[i])) + "###Button";
            if (listening) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
            }
            ImGui::BeginDisabled(!pad);
            if (ImGui::Button(label.c_str(), ImVec2(-1, 0))) mapping.begin(player, i, pad);
            ImGui::EndDisabled();
            if (listening) ImGui::PopStyleColor(2);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", SDL_GetScancodeName(actions[i].key));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::Button("Reset this controller")) {
        mapping.cancel();
        profile = defaultProfile();
        dirty = true;
    }
    return dirty;
}
