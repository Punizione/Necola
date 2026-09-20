#include "Hooks.h"

#include <string>

using namespace Hooks;

void CGlobal_Hooks::Init()
{
	const MH_STATUS MH_INIT_STATUS = MH_Initialize();
	bool viewModelCameraHookCreated = false;

	if (MH_INIT_STATUS == MH_STATUS::MH_OK
		|| MH_INIT_STATUS == MH_STATUS::MH_ERROR_ALREADY_INITIALIZED)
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
		viewModelCameraHookCreated = BasePlayer::Init();
		ModelRender::Init();
		
		EngineSound::Init();
		// ActivityList::Init();
		SoundEmitterSystem::Init();
		
		//ConVarProxy::Init();
		// TEEffectDispatch::Init();
		
		// ModelInfo::Init();
		// EngineClient::Init();
		

		
	}
	const MH_STATUS MH_ENABLE_STATUS = MH_EnableHook(MH_ALL_HOOKS);
	BasePlayer::SetEnabled(viewModelCameraHookCreated
		&& (MH_ENABLE_STATUS == MH_STATUS::MH_OK
			|| MH_ENABLE_STATUS == MH_STATUS::MH_ERROR_ENABLED));

}

void CGlobal_Hooks::undo()
{
	
	MH_DisableHook(MH_ALL_HOOKS);
	MH_Uninitialize();
}
