#include "ModelRender.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include <spdlog/spdlog.h>


using namespace Hooks;


void __fastcall ModelRender::DrawModelExecute::Detour(void* ecx, void* edx, const DrawModelState_t& state, const ModelRenderInfo_t& pInfo, matrix3x4_t* pCustomBoneToWorld)
{

	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		if (pInfo.pModel && pInfo.entity_index) {
			//spdlog::info("ModelRender DrawModelExecute->ModelName [{}] ", pInfo.pModel->szName);
			// C_BaseEntity* pEntity = I::ClientEntityList->GetClientEntity(pInfo.entity_index)->As<C_BaseEntity*>();
			// if (pEntity && !pEntity->IsDormant()) {
			// 	if (pEntity->GetClientClass()) {
			// 		if (pEntity->GetClientClass()->m_ClassID == SurvivorBot || pEntity->GetClientClass()->m_ClassID == CTerrorPlayer) {

			// 		}
			// 	}
			// }
			// if(G::WeaponPoly.containsEntity(pInfo.entity_index)) {
			C_BaseEntity* pEntity = I::ClientEntityList->GetClientEntity(pInfo.entity_index)->As<C_BaseEntity*>();
			if (pEntity ) {
				if(pEntity->IsBaseCombatWeapon()) {
					C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
					const model_t* pModel = pInfo.pModel;
					int sourceIWorldModelIndex = pCombatWeapon->m_iWorldModelIndex();
					spdlog::info("ModelRender DrawModelExecute->ModelName [{}] ", pModel->szName);

				}
			}
			// }
		}
	}
	
	Table.Original<FN>(Index)(ecx, edx, state, pInfo, pCustomBoneToWorld);
}


void ModelRender::Init()
{

	// Table.Init(I::ModelRender);
	// Table.Hook(&DrawModelExecute::Detour, DrawModelExecute::Index);

}
