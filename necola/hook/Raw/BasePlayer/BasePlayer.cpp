#include "BasePlayer.h"

#include "../../Feature/AdsSupport/AdsSupport.h"
#include "../../Feature/ViewModelCamera/ViewModelCameraController.h"

#include <windows.h>

#include <cstdint>

namespace {

bool IsExecutableClientAddress(std::uintptr_t address) {
	if(!address) return false;
	const HMODULE client = GetModuleHandleA("client.dll");
	if(!client) return false;
	MEMORY_BASIC_INFORMATION memory{};
	if(!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory)))
		return false;
	if(memory.State != MEM_COMMIT || memory.AllocationBase != client
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
	switch(memory.Protect & 0xff) {
		case PAGE_EXECUTE:
		case PAGE_EXECUTE_READ:
		case PAGE_EXECUTE_READWRITE:
		case PAGE_EXECUTE_WRITECOPY:
			return true;
		default:
			return false;
	}
}

} // namespace

namespace Hooks {
namespace BasePlayer {

void __fastcall CalcViewModelView::Detour(C_BasePlayer* player, void* edx,
		const Vector& eyeOrigin, const Vector& eyeAngles) {
	Vector adjustedOrigin = eyeOrigin;
	Vector adjustedAngles = eyeAngles;
	F::AdsMgr.AdjustModeCViewModelCamera(player, eyeOrigin, eyeAngles,
		adjustedOrigin, adjustedAngles);
	Func.Original<FN>()(player, edx, adjustedOrigin, adjustedAngles);
}

bool Init() {
	F::ViewModelCameraMgr.SetHookAvailable(false);
	using namespace CalcViewModelView;
	const FN target = reinterpret_cast<FN>(U::Offsets.m_dwCalcViewModelView);
	return IsExecutableClientAddress(
			static_cast<std::uintptr_t>(U::Offsets.m_dwCalcViewModelView))
		&& Func.Init(target, &Detour);
}

void SetEnabled(bool enabled) {
	F::ViewModelCameraMgr.SetHookAvailable(enabled);
}

} // namespace BasePlayer
} // namespace Hooks
