#pragma once
#include "../../../sdk/SDK.h"

#include <string>
#include <vector>

namespace F {

// Standalone bodygroup fix: intercepts AE_CL_BODYGROUP_SET_VALUE events and
// re-applies them every frame via SetBodygroup, working around the L4D2
// engine bug where the native event handler doesn't function correctly.
// This is always-on (no G::Vars switch) because any weapon animation using
// AE_CL_BODYGROUP_SET_VALUE is affected by the engine bug.
class BodygroupFixManager {
public:
    // Called from BaseAnimating::FireEvent::Detour when AE_CL_BODYGROUP_SET_VALUE (37) is intercepted.
    void OnBodygroupEvent(const char* groupName, int groupValue);

    // Clear all cached bodygroup data and reset bodygroups to default (0).
    // Called when the bodygroup state should be fully reverted (e.g. weapon switch, MIXED exit).
    void ClearBodygroupCache(C_BaseAnimating* viewModel);

    // Apply cached bodygroup values to the ViewModel every frame.
    // Called from FrameStageNotify (FRAME_RENDER_START) unconditionally.
    void FrameUpdate();

private:
    struct BodygroupEntry {
        std::string groupName;
        int groupIndex = -1;  // resolved via FindBodygroupByName (-1 = not yet resolved)
        int groupValue = 0;
    };
    std::vector<BodygroupEntry> m_bodygroupCache;
    int m_cachedWeaponEntIdx = -1;  // track weapon entindex for weapon-change clearing

    // Apply all cached bodygroup entries to the ViewModel
    void ApplyBodygroups(C_BaseAnimating* viewModel);
};

inline BodygroupFixManager BodygroupFix;

} // namespace F
