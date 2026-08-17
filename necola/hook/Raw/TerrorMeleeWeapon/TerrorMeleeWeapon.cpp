#include "TerrorMeleeWeapon.h"
#include <spdlog/spdlog.h>
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"

using namespace Hooks;

const char* __fastcall TerrorMeleeWeapon::GetMeleeViewModel::Detour(C_TerrorMeleeWeapon* pThis, void* edx, int a2)
{
	const char* meleeViewModel = Func.Original<FN>()(pThis, edx, a2);
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		int entindex = pThis->entindex();
		if(G::WeaponPoly.containsEntity(entindex)) {
			//spdlog::info("TerrorMeleeWeapon GetMeleeViewModel->ModelName [{}] ", I::ModelInfo->GetModelName(I::ModelInfo->GetModel(pThis->m_iWorldModelIndex())));
			return I::ModelInfo->GetModelName(I::ModelInfo->GetModel(pThis->m_iViewModelIndex()));
		}
	}
	return meleeViewModel;
}


const char* __fastcall TerrorMeleeWeapon::GetMeleeWorldModel::Detour(C_TerrorMeleeWeapon* pThis, void* edx)
{
	const char* meleeWorldModel = Func.Original<FN>()(pThis, edx);

	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		int entindex = pThis->entindex();
		if(G::WeaponPoly.containsEntity(entindex)) {
			// spdlog::info("TerrorMeleeWeapon GetMeleeWorldModel->ModelName [{}] ", I::ModelInfo->GetModelName(I::ModelInfo->GetModel(pThis->m_iWorldModelIndex())));
			return I::ModelInfo->GetModelName(I::ModelInfo->GetModel(pThis->m_iWorldModelIndex()));
		}
	}
	return meleeWorldModel;
}


void TerrorMeleeWeapon::Init()
{
	
	//GetMeleeViewModel
	// {
	// 	using namespace GetMeleeViewModel;
	// 	const FN pfGetMeleeViewModel = reinterpret_cast<FN>(U::Offsets.m_dwGetMeleeViewModel);
	// 	if( pfGetMeleeViewModel ) {
	// 		Func.Init(pfGetMeleeViewModel, &Detour);
	// 	}
	// }

	//GetMeleeWorldModel
	{
		using namespace GetMeleeWorldModel;
		const FN pfGetMeleeWorldModel = reinterpret_cast<FN>(U::Offsets.m_dwGetMeleeWorldModel);
		if( pfGetMeleeWorldModel ) {
			Func.Init(pfGetMeleeWorldModel, &Detour);
		}
	}
}
