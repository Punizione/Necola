#pragma once

#include "../../../sdk/SDK.h"

namespace Hooks
{
	namespace SoundEmitterSystem
	{
		
		/*
		namespace EmitSoundByHandle
		{
			using FN = void(__fastcall*)(void*, void*, IRecipientFilter& , int , const EmitSound_t& , HSOUNDSCRIPTHANDLE&);

			//constexpr uint32_t Index = 6u;

			void __fastcall Detour(void* pThis, void* edx, IRecipientFilter& filter, int entindex, const EmitSound_t & ep, HSOUNDSCRIPTHANDLE& handle);
		}*/

		namespace EmitSound
		{
			inline Hook::CFunction Func;
			using FN = void(__fastcall*)(void*, void*, IRecipientFilter& , int , const EmitSound_t& );
			void __fastcall Detour(void* pThis, void* edx, IRecipientFilter& filter, int entindex, const EmitSound_t & ep);
		}

		namespace InternalModInit
		{
			inline Hook::CFunction Func;
			using FN = bool(__fastcall*)(void*, void*);
			bool __fastcall Detour(void* pThis, void* edx);
		}


		namespace AddSoundsFromFile
		{
			inline Hook::CFunction Func;
			using FN = void(__fastcall*)(void*, void*, const char*, bool, bool);
			void __fastcall Detour(void* pThis, void* edx, const char* filename, bool bPreload, bool bIsOverride);
		}

		void Init();
	}
}
