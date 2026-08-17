#include "CClientTools.h"
#include "../../Feature/InspectInitiative/InspectInitiative.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"

using namespace Hooks;

void __fastcall CClientTools::OnEntityCreated::Detour(void* ecx, void* edx, C_BaseEntity* pEntity) 
{
	Func.Original<FN>()(ecx, edx, pEntity);

	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		F::Polymorphism.CacheEntityPolyInCreated(pEntity);
	}
	
	if(G::Vars.openInspect) {
		F::Inspect.addAmmoStore(pEntity);
	}
	
	// Note: Entity hooking moved to EngineVGui::Paint where entities are fully initialized
	// Previously called BaseEntity::HookSurvivorEntity(pEntity) here, but pEntity wasn't ready
}

void __fastcall CClientTools::OnEntityDeleted::Detour(void* ecx, void* edx, C_BaseEntity* pEntity) 
{
	
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		if(G::WeaponPoly.containsEntity(pEntity->entindex())) {
			//spdlog::debug("[NecolaPolymorphis]CClientTools::OnEntityDeleted->entindex:[{}] ClientClass:[{}]", pEntity->entindex(), pEntity->GetClientClass()->m_pNetworkName);
			G::WeaponPoly.removeEntity(pEntity->entindex());

		}
	}
	if(G::Vars.openInspect) {
		F::Inspect.removeAmmoStore(pEntity->entindex());
	}
	
	return Func.Original<FN>()(ecx, edx, pEntity);
}

void CClientTools::Init()
{
	//OnEntityCreated
	{
		using namespace OnEntityCreated;
		const FN pfOnEntityCreated = reinterpret_cast<FN>(U::Offsets.m_dwOnEntityCreated);
		if (pfOnEntityCreated){
			Func.Init(pfOnEntityCreated, &Detour);
		}
	}

	//OnEntityDeleted
	{
		using namespace OnEntityDeleted;
		const FN pfOnEntityDeleted = reinterpret_cast<FN>(U::Offsets.m_dwOnEntityDeleted);
		if (pfOnEntityDeleted){
			Func.Init(pfOnEntityDeleted, &Detour);
		}
	}
}
