#pragma once

#include "../../../sdk/SDK.h"
#include "../../Vars.h"
#include <spdlog/spdlog.h>

namespace Hooks
{
	namespace BaseEntity
	{
		namespace SetParents
		{
			inline Hook::CFunction Func;
			using FN = void(__fastcall*)(C_BaseEntity*, void*,  C_BaseEntity*, int);

			void __fastcall Detour(C_BaseEntity* pThis, void* edx, C_BaseEntity* pParentEntity, int iParentAttachment);
		}

		namespace MakeTracer
		{
			inline Hook::CFunction Func;
			using FN = void(__fastcall*)(C_BaseEntity*, void*, const Vector&, const trace_t&, int);

			void __fastcall Detour(C_BaseEntity* pThis, void* edx, const Vector& vecTracerSrc, const trace_t& tr, int iTracerType);
		}

		// FireBullets and TraceAttack hooks removed - no longer needed
		// DamageShower now uses m_iHealth RecvProxy hook instead

		void Init();
	}
}
