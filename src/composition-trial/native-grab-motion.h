#pragma once
// Desktop grabs and window-preview emphasis share one measured motion recipe.
namespace NativeGrabMotion {
inline constexpr int LiftMs=220;
inline constexpr float LiftGain=.022f;
inline auto Ease(Compositor const &compositor){return compositor.CreateCubicBezierEasingFunction({.22f,1},{.36f,1});}
}
