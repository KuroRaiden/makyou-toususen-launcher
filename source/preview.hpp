#pragma once

#include "core.hpp"
#include <utility>

inline constexpr std::array<const char*, 3> previewTabs{{"Preview 1", "Preview 2", "Preview 3"}};

class SpritePreview {
public:
    const FighterSprite& sprite(size_t fighter, size_t pose) const { return roster[fighter][pose]; }
    bool ready(size_t fighter) const { return !roster[fighter][2].pixels.empty(); }
    bool unavailable(size_t fighter) const { return failed || missing[fighter]; }

    void start(Core& core) { failed = !save(core, seed); }
    void resetSession() {
        if (target >= 0) roster[target] = {};
        seed.clear();
        branch.clear();
        background.clear();
        select.clear();
        idle.clear();
        target = -1;
        failed = false;
    }

    // Both scenes run on the same loaded cartridge. Preserve a separate
    // snapshot for each scene and never let preview frames update the backdrop.
    void update(Core& core, int fighter) {
        if (seed.empty() || failed || (target < 0 && (ready(fighter) || missing[fighter]))) return;
        if (!save(core, background)) { failed = true; return; }
        core.isolateBackdrop(false);
        if (load(core, target >= 0 ? branch : select.empty() ? seed : select)) {
            if (target < 0) {
                target = fighter;
                elapsed = 0;
                previous = {};
                stage = select.empty() ? Stage::Menu : Stage::Fight;
                if (stage == Stage::Fight && !core.choosePreviewFighter(fighters[target])) failFighter();
            }
            for (unsigned i = 0; i < 48 && target >= 0 && !failed; ++i) step(core);
            if (target >= 0 && !failed && !save(core, branch)) failed = true;
        } else failed = true;
        const bool restored = load(core, background);
        core.isolateBackdrop(true);
        if (!restored) failed = true;
    }

private:
    enum class Stage { Menu, Fight, Attack, Run };
    struct Press { unsigned time, player, button, hold; };
    using PoseSet = std::array<FighterSprite, previewTabs.size()>;
    std::array<PoseSet, fighters.size()> roster{};
    std::array<bool, fighters.size()> missing{};
    Bytes seed, branch, background, select, idle;
    FighterSprite previous;
    int target = -1;
    unsigned elapsed = 0;
    Stage stage = Stage::Menu;
    bool failed = false;

    static bool save(Core& core, Bytes& state) {
        state.resize(core.stateSize());
        return core.save(state.data(), state.size());
    }
    static bool load(Core& core, const Bytes& state) { return core.load(state.data(), state.size()); }
    template<size_t N> Buttons inputs(const Press (&presses)[N]) const {
        Buttons result{};
        for (const auto& press : presses)
            if (elapsed >= press.time && elapsed < press.time + press.hold)
                result[press.player] = static_cast<uint16_t>(1u << press.button);
        return result;
    }
    static bool usable(const FighterSprite& sprite) {
        return std::ranges::count_if(sprite.pixels, [](auto pixel) { return pixel >= 6; }) >= 32;
    }
    bool stable(const FighterSprite& candidate) const {
        return usable(candidate) && candidate.width == previous.width && candidate.pixels == previous.pixels;
    }
    void failFighter() {
        missing[target] = true;
        roster[target] = {};
        target = -1;
    }

    void step(Core& core) {
        constexpr unsigned down = RETRO_DEVICE_ID_JOYPAD_DOWN, start = RETRO_DEVICE_ID_JOYPAD_START;
        constexpr unsigned confirm = RETRO_DEVICE_ID_JOYPAD_B;
        // From the title menu, open a four-controller battle and join each
        // seat. Branch from the resulting character select screen per fighter.
        constexpr Press menu[]{{135, 0, down, 5}, {148, 0, start, 1}, {229, 0, start, 1},
                               {310, 0, down, 1}, {323, 0, down, 1}, {336, 0, start, 1},
                               {428, 0, confirm, 8}, {452, 1, confirm, 8},
                               {476, 2, confirm, 8}, {500, 3, confirm, 8}};
        constexpr Press battle[]{{0, 0, confirm, 8}, {26, 1, confirm, 8}, {52, 2, confirm, 8},
                                 {78, 3, confirm, 8}, {255, 0, start, 1}, {396, 0, start, 1}};
        Buttons buttons{};
        switch (stage) {
        case Stage::Menu: buttons = inputs(menu); break;
        case Stage::Fight: buttons = inputs(battle); break;
        case Stage::Attack: if (elapsed < 3) buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_Y; break;
        case Stage::Run: if (elapsed < 3) buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_R; break;
        }
        core.frame(buttons, false, false);
        ++elapsed;
        auto& poses = roster[target];
        const auto& fighter = fighters[target];
        switch (stage) {
        case Stage::Menu:
            if (elapsed == 645) {
                if (!save(core, select)) failed = true;
                else if (!core.choosePreviewFighter(fighter)) failFighter();
                stage = Stage::Fight;
                elapsed = 0;
            }
            break;
        case Stage::Fight: {
            if (elapsed < 778) break;
            auto candidate = core.captureFighter(fighter);
            if (stable(candidate)) {
                poses[0] = std::move(candidate);
                if (!save(core, idle)) failed = true;
                stage = Stage::Attack;
                elapsed = 0;
                previous = {};
            } else if (elapsed == 810) failFighter();
            else previous = std::move(candidate);
            break;
        }
        case Stage::Attack:
        case Stage::Run: {
            // Use a native strong attack and forward dash. Wait for the two
            // consecutive sprite reads to agree so VRAM upload frames are skipped.
            const size_t pose = stage == Stage::Attack ? 1 : 2;
            if (elapsed < (pose == 1 ? 10u : 6u)) break;
            auto candidate = core.captureFighter(fighter);
            if (stable(candidate) && candidate.pixels != poses[0].pixels &&
                (pose == 1 || candidate.pixels != poses[1].pixels)) {
                poses[pose] = std::move(candidate);
                if (pose == 1) {
                    if (!load(core, idle)) failed = true;
                    stage = Stage::Run;
                    elapsed = 0;
                    previous = {};
                } else target = -1;
            } else if (elapsed == 48) failFighter();
            else previous = std::move(candidate);
            break;
        }
        }
    }
};
