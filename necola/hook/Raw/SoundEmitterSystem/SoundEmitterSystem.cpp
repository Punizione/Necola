#include "SoundEmitterSystem.h"
#include <spdlog/spdlog.h>

using namespace Hooks;

/*
void __fastcall SoundEmitterSystem::EmitSoundByHandle::Detour(void* pThis, void* edx, IRecipientFilter& filter, int entindex, const EmitSound_t& ep, HSOUNDSCRIPTHANDLE& handle)
{
	
	// if(pThis->IsBaseCombatWeapon()) {
	// 	C_BaseCombatWeapon* pCombatWeapon = pThis->MyCombatWeaponPointer();

	// 	spdlog::debug("[NecolaPolymorphis]BaseEntity::SetParents-> GetWorldModel:[{}]", pCombatWeapon->GetWorldModel());
	// }

	spdlog::debug("[SoundEmitterSystem]EmitSoundByHandle->entindex:[{}] soundName:[{}]", entindex, ep.m_pSoundName);

	Func.Original<FN>()(pThis, edx, filter, entindex, ep, handle);
}
*/



void __fastcall SoundEmitterSystem::EmitSound::Detour(void* pThis, void* edx, IRecipientFilter& filter, int entindex, const EmitSound_t& ep)
{
	
	// if(pThis->IsBaseCombatWeapon()) {
	// 	C_BaseCombatWeapon* pCombatWeapon = pThis->MyCombatWeaponPointer();

	// 	spdlog::debug("[NecolaPolymorphis]BaseEntity::SetParents-> GetWorldModel:[{}]", pCombatWeapon->GetWorldModel());
	// }

	spdlog::debug("[SoundEmitterSystem]EmitSound->entindex:[{}] soundName:[{}]", entindex, ep.m_pSoundName);

	Func.Original<FN>()(pThis, edx, filter, entindex, ep);
}


bool __fastcall SoundEmitterSystem::InternalModInit::Detour(void* pThis, void* edx)
{
	spdlog::info("[SoundEmitterSystem]InternalModInit.");
	return Func.Original<FN>()(pThis, edx);
}


void __fastcall SoundEmitterSystem::AddSoundsFromFile::Detour(void* pThis, void* edx, const char* filename, bool bPreload, bool bIsOverride)
{
	spdlog::info("[SoundEmitterSystem]AddSoundsFromFile. filename:[{}] preload:[{}] override:[{}]", filename, bPreload, bIsOverride);
	return Func.Original<FN>()(pThis, edx, filename, bPreload, bIsOverride);
}


void SoundEmitterSystem::Init()
{
	//EmitSound
	// {
	// 	using namespace EmitSound;

	// 	const FN EmitSound = reinterpret_cast<FN>(U::Offsets.m_dwEmitSound);
	// 	if( EmitSound ) {
	// 		Func.Init(EmitSound, &Detour);
	// 	}
		
	// }

	//InternalModInit
	{
		using namespace InternalModInit;
		const FN pfInternalModInit = reinterpret_cast<FN>(U::Offsets.m_dwInternalModInit);
		if( pfInternalModInit ) {
			//Func.Init(pfInternalModInit, &Detour);
		}
	}

	//AddSoundsFromFile
	{
		using namespace AddSoundsFromFile;
		const FN pfAddSoundsFromFile = reinterpret_cast<FN>(U::Offsets.m_dwAddSoundsFromFile);
		if( pfAddSoundsFromFile ) {
			//Func.Init(pfAddSoundsFromFile, &Detour);
		}
	}


}
