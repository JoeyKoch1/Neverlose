#pragma once

// The Neverlose ImGui fork exposed a "cached" Win32 backend NewFrame that takes
// the render-target size instead of sampling the window's client rect. Upstream
// ImGui 1.92 only has ImGui_ImplWin32_NewFrame(), so the variant the cheat code
// calls lives here.

void ImGui_ImplWin32_NewFrameCached( float width, float height );