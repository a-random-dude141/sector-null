#include "core/InputBindings.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace horror;

TEST(InputBindings, DefaultsMatchOriginalControls) {
    const InputBindings b;
    EXPECT_EQ(b.actionForKey(26), InputAction::Forward);  // W
    EXPECT_EQ(b.actionForKey(22), InputAction::Back);     // S
    EXPECT_EQ(b.actionForKey(4), InputAction::Left);      // A
    EXPECT_EQ(b.actionForKey(7), InputAction::Right);     // D
    for (const int k : {225, 229}) EXPECT_EQ(b.actionForKey(k), InputAction::Sprint);
    for (const int k : {224, 228, 6}) EXPECT_EQ(b.actionForKey(k), InputAction::Crouch);
    EXPECT_EQ(b.actionForKey(8), InputAction::Interact);
    EXPECT_EQ(b.actionForKey(27), InputAction::Decoy);     // X
    EXPECT_EQ(b.actionForKey(23), InputAction::Flashbang); // T
    for (int i = 0; i < kInputActionCount; ++i) {
        EXPECT_NE(b.pad[i], kPadNone) << i;
        EXPECT_EQ(b.actionForPad(b.pad[i]), static_cast<InputAction>(i));
    }
    InputBindings copy = b;
    copy.sanitize();
    EXPECT_EQ(copy, b);
}

TEST(InputBindings, ConflictSwaps) {
    InputBindings b;
    ASSERT_TRUE(b.bindKey(InputAction::Interact, 0, 9)); // F, used by flashlight
    EXPECT_EQ(b.key(InputAction::Interact), 9);
    EXPECT_EQ(b.key(InputAction::Flashlight), 8);
    ASSERT_TRUE(b.bindKey(InputAction::Sprint, 0, 6)); // C, crouch alternate
    EXPECT_EQ(b.actionForKey(225), InputAction::Crouch);
    ASSERT_TRUE(b.bindPad(InputAction::Interact, kPadNorth));
    EXPECT_EQ(b.padButton(InputAction::Flashlight), kPadSouth);
}

TEST(InputBindings, ReservedInputsRejected) {
    InputBindings b;
    const InputBindings before = b;
    EXPECT_FALSE(b.bindKey(InputAction::Forward, 0, kKeyEscape));
    EXPECT_FALSE(b.bindKey(InputAction::Forward, 0, kKeyF3));
    EXPECT_FALSE(b.bindKey(InputAction::Forward, 0, 0));
    EXPECT_FALSE(b.bindPad(InputAction::Forward, kPadStart));
    EXPECT_EQ(b, before);
}

TEST(InputBindings, DuplicatesResetToDefaults) {
    InputBindings b;
    b.keys[0][0] = b.keys[1][0];
    b.sanitize();
    EXPECT_EQ(b, InputBindings{});
}

TEST(InputBindings, PromptTokenSubstitution) {
    const auto name = [](InputAction a) { return std::string(a == InputAction::Interact ? "A" : "Z"); };
    EXPECT_EQ(substitutePromptTokens("[E] DOOR [R] [F3] [", name), "[A] DOOR [R] [F3] [");
    EXPECT_EQ(substitutePromptTokens("[X] [T]", name), "[Z] [Z]");
}

TEST(InputMath, RadialDeadzone) {
    EXPECT_EQ(applyRadialDeadzone(0.1f, 0.1f).x, 0.0f);
    EXPECT_NEAR(applyRadialDeadzone(1.0f, 0.0f).x, 1.0f, 1e-5f);
    const Stick diag = applyRadialDeadzone(1.0f, 1.0f);
    EXPECT_NEAR(std::hypot(diag.x, diag.y), 1.0f, 1e-5f);
    EXPECT_NEAR(applyRadialDeadzone(kStickDeadzone + 0.001f, 0.0f).x, 0.0f, 0.01f);
    EXPECT_EQ(applyRadialDeadzone(std::nanf(""), 0.0f).x, 0.0f);
}

TEST(InputMath, CurveClampTriggerAndLook) {
    EXPECT_NEAR(applyLookCurve({0.5f, 0.0f}).x, 0.25f, 1e-5f);
    EXPECT_NEAR(applyLookCurve({-1.0f, 0.0f}).x, -1.0f, 1e-5f);
    const Stick c = clampToUnit(1.0f, 1.0f);
    EXPECT_NEAR(std::hypot(c.x, c.y), 1.0f, 1e-5f);
    EXPECT_EQ(clampToUnit(0.3f, 0.0f).x, 0.3f);

    EXPECT_FALSE(triggerPressed(false, 0.45f));
    EXPECT_TRUE(triggerPressed(false, 0.55f));
    EXPECT_TRUE(triggerPressed(true, 0.40f));
    EXPECT_FALSE(triggerPressed(true, 0.30f));

    // One 1/30 s frame equals two 1/60 s frames; yaw in radians is independent of mouse sensitivity
    const float whole = lookDelta({1.0f, 0.0f}, 1.0f / 30.0f, 1.0f, 0.002f).x;
    const float half = lookDelta({1.0f, 0.0f}, 1.0f / 60.0f, 1.0f, 0.002f).x;
    EXPECT_NEAR(whole, 2.0f * half, 1e-3f);
    EXPECT_NEAR(whole * 0.002f, kLookYawRate / 30.0f, 1e-5f);
}
