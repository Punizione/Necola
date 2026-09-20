#include "ModelRender.h"

#include "../../Feature/AdsSupport/AdsScopeRenderTarget.h"
#include "../../Feature/ViewModelAddon/ViewModelAddonEditor.h"
#include "../../Feature/ViewModelAddon/ViewModelAddonManager.h"

using namespace Hooks;

void __fastcall ModelRender::DrawModelExecute::Detour(
    void* ecx, void* edx, const DrawModelState_t& state,
    const ModelRenderInfo_t& info, matrix3x4_t* customBoneToWorld)
{
    // Addon draws intentionally reuse the parent ViewModel entity index. Keep
    // them out of ADS consumer discovery now that local identity no longer
    // relies on an ABI-sensitive IClientRenderable cross-cast.
    const bool addonDraw = F::ViewModelAddonMgr.IsDrawingAddon();
	// The first-person model is submitted after ViewDrawScene returns. Suppress
	// only the exact local ViewModel captured by the active editor session.
	// Preview draws use entity index -1 and cannot match this session identity.
	if (!addonDraw
			&& F::ViewModelAddonEditorMgr.ShouldHideViewModel(info.entity_index)) {
		return;
	}
    F::AdsScopeRenderTarget::DrawOverrideHandle scopeOverrideHandle;
    const bool scopeOverrideApplied = !addonDraw
        && F::AdsScopeRT.BeginScopeViewModelDraw(info, scopeOverrideHandle);
    Table.Original<FN>(Index)(ecx, edx, state, info, customBoneToWorld);
    if (scopeOverrideApplied) {
        F::AdsScopeRT.EndScopeViewModelDraw(scopeOverrideHandle);
    }
    if (!addonDraw) F::AdsScopeRT.ObserveViewModelDraw(state, info);
    F::ViewModelAddonMgr.DrawForViewModel(state, info, customBoneToWorld);
}

void ModelRender::Init()
{
    Table.Init(I::ModelRender);
    Table.Hook(&DrawModelExecute::Detour, DrawModelExecute::Index);
}
