#include "Hooks.h"

#include <string>

using namespace Hooks;

void CGlobal_Hooks::Init()
{
	const MH_STATUS MH_INIT_STATUS = MH_Initialize();


	if (MH_INIT_STATUS == MH_STATUS::MH_OK)
	{
		ClientMode::Init();
		GameEventManager::Init();
		EngineVGui::Init();
		BaseClient::Init();

		MDLCache::Init();
		BaseCombatWeapon::Init();
		TerrorMeleeWeapon::Init();
		CClientTools::Init();
		ParticleSystemMgr::Init();
		BaseAnimating::Init();
		BaseEntity::Init();
		// UTIL::Init(); // UTIL_Tracer hook已禁用：vecStart在第一人称视角下不控制粒子起始点
		
		EngineSound::Init();
		// ActivityList::Init();
		SoundEmitterSystem::Init();
		
		//ConVarProxy::Init();
		// TEEffectDispatch::Init();
		
		// ModelInfo::Init();
		// EngineClient::Init();
		

		
	}
	MH_EnableHook(MH_ALL_HOOKS);

}

void CGlobal_Hooks::undo()
{
	
	MH_DisableHook(MH_ALL_HOOKS);
	MH_Uninitialize();
}
