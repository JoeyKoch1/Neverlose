#include "platform/imgui_win32_cached.h"

#include "imgui.h"
#include "imgui_impl_win32.h"

void ImGui_ImplWin32_NewFrameCached( float width, float height )
{
    // Timestep, key/mouse event queues and gamepads must still be pumped by the
    // real backend; only the display size differs from the window's client rect
    // (a stretched/windowed game renders into a different sized back buffer).
    ImGui_ImplWin32_NewFrame( );

    ImGuiIO& io = ImGui::GetIO( );
    if ( width > 0.0f && height > 0.0f )
        io.DisplaySize = ImVec2( width, height );
}