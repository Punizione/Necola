#pragma once

#include "../../../sdk/SDK.h"

namespace Hooks {
namespace BasePlayer {

namespace CalcViewModelView {
	inline Hook::CFunction Func;
	using FN = void(__fastcall*)(C_BasePlayer*, void*,
		const Vector&, const Vector&);
	void __fastcall Detour(C_BasePlayer* player, void* edx,
		const Vector& eyeOrigin, const Vector& eyeAngles);
}

bool Init();
void SetEnabled(bool enabled);

} // namespace BasePlayer
} // namespace Hooks
