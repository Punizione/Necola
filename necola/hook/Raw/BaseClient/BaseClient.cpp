#include "BaseClient.h"
#include "../../Feature/InspectInitiative/InspectInitiative.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"
#include "../../Feature/MenuManager/MenuManager.h"
#include "../../Feature/DamageShower/DamageShower.h"
#include "../../Feature/KillStatistics/KillStatistics.h"
#include "../BaseEntity/BaseEntity.h"
#include "../../../sdk/utils/FeatureConfigManager.h"
#include "../../Feature/AdsSupport/AdsSupport.h"
#include "../../Feature/SequenceModify/SequenceModify.h"
#include "../../Feature/BodygroupFix/BodygroupFix.h"

#include <spdlog/spdlog.h>


using namespace Hooks;

void __fastcall BaseClient::LevelInitPreEntity::Detour(void* ecx, void* edx, char const* pMapName)
{
	//std::cout << "LevelInitPreEntity" << std::endl;
	if(G::Vars.openInspect) {
		F::Inspect.clearAmmoStore();
	}
	

	// Reset SequenceModify per-map state to prevent stale sequence/weapon
	// state from the previous map leaking into the new map. Without this,
	// weapon-change detection can fail when entity indices match across
	// map transitions, causing invalid sequences to be applied to the new
	// map's model variants.
	if (G::Vars.animSequenceModify) {
		F::SModify.init();
	}
	
	{
		F::Polymorphism.PrecacheNecolaSound();
	}
	{
		F::MenuMgr.InitMenuFonts();
	}
	// Merge all FeatureConfig.json reads/writes into a single file access.
	{
		nlohmann::json doc = NecolaConfig::LoadConfig();
		bool needsWrite = false;

		// DamageShower: save changes to doc if any, then load from doc.
		F::DMGShower.entityTimers.clear();
		if (F::DMGShower.hasChange) {
			F::DMGShower.saveToDoc(doc);
			needsWrite = true;
		}

		// KillStatistics persistent mode: merge total into doc, then reload base.
		if (G::Vars.openKillStatistics && F::KSCounter.killCountMode == KS_MODE_PERSISTENT) {
			F::KSCounter.onLevelInitPreEntityWithDoc(doc);
			needsWrite = true;
		}

		if (needsWrite) {
			NecolaConfig::SaveConfig(doc);
		}
		F::DMGShower.loadFromDoc(doc);
	}
	{
		F::MenuMgr.InitMenuFonts();
	}
	
	if(G::Vars.shootingParticlesFXChange) {

		F::ParticleMgr.SaveConfig();
		F::ParticleMgr.clear();
		F::MenuMgr.clearDefaultMenuOptions();
		F::MenuMgr.LoadConfigOptions();
		F::MenuMgr.InitParticleMenuOptions();

		F::ParticleMgr.LoadDefaultModel();
		
		F::ParticleMgr.LoadConfig();
		F::ParticleMgr.PrecacheParticle();
	}
	
	// Note: Entity hooks are now handled in real-time by EngineVGui::Paint
	// No need to reinitialize hooks here as Paint continuously updates entity hooks
	
	// if(G::Vars.customParticleManifest) {
		
	// }
	Table.Original<FN>(Index)(ecx, edx, pMapName);
	
}

void __fastcall BaseClient::LevelInitPostEntity::Detour(void* ecx, void* edx)
{
	
	Table.Original<FN>(Index)(ecx, edx);
	if(F::ParticleMgr.getMapTranstion()) {
		std::string& currentScene = F::ParticleMgr.getCurrentScene();
		if(!currentScene.empty()) {
			std::string combinedS = "ncl_particle_start " + currentScene;
			// F::ParticleMgr.setCurrentScene(option.particle.c_str());
			I::EngineClient->ClientCmd(combinedS.c_str());
		}
		F::ParticleMgr.setMapTranstion(false);
	}
	if(G::Vars.enableModelPolymorphism) {
		F::Polymorphism.UpdateEnableState();
		F::Polymorphism.ApplyPendingPolyMode();
		F::Polymorphism.clear();
		if (F::Polymorphism.IsEnabled()) {
			F::Polymorphism.LoadModel();
			if(G::Vars.enableModelPolymorphism) {
				F::Polymorphism.PrecacheSound();
			}
			
		}
	}
	if(G::Vars.shootingParticlesFXChange) {
		F::Polymorphism.RegisterNclQcParticles();
	}
}

void __fastcall BaseClient::LevelShutdown::Detour(void* ecx, void* edx)
{
	Table.Original<FN>(Index)(ecx, edx);
	if(G::Vars.openInspect) {
		F::Inspect.clearAmmoStore();
	}
	if(G::Vars.enableModelPolymorphism) {
		F::Polymorphism.clearModel();
		F::Polymorphism.clear();
	}
}




void __fastcall BaseClient::FrameStageNotify::Detour(void* ecx, void* edx, ClientFrameStage_t curStage)
{
	switch(curStage)
	{
		case FRAME_RENDER_START:
		{
			
			if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()){
				F::Polymorphism.ModifyEntityPolyPerFrame();
				F::Polymorphism.ModifyLocalPlayerViewModel();
			}

			// ADS: FRAME_RENDER_START在渲染前最后执行，用于检测武器变更/切换并触发SilentExitADS。
			// 序列设置由SetSequence::Detour和RecvProxySequenceViewModel::Detour负责。
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.FrameUpdate();
			}

			// Bodygroup fix: always-on, re-applies cached bodygroup values every frame
			// to work around the L4D2 engine bug where AE_CL_BODYGROUP_SET_VALUE doesn't function.
			F::BodygroupFix.FrameUpdate();
			break;
			
		}
		default: break;
	}
	Table.Original<FN>(Index)(ecx, edx, curStage);
	
	switch(curStage)
	{
		case FRAME_NET_UPDATE_END:
		//case FRAME_NET_UPDATE_POSTDATAUPDATE_END:
		{
			if(G::Vars.openInspect) {
				F::Inspect.updateAmmoStore();
			}
			if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()){
				F::Polymorphism.ModifyEntityPolyPerFrame();
				F::Polymorphism.ModifyLocalPlayerViewModel();
			}

			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.FrameUpdate();
			}
			break;
		}
		default: break;
	}
	
}


int __fastcall BaseClient::IN_KeyEvent::Detour(void* ecx, void* edx, int eventcode, int keynum, const char* pszCurrentBinding)
{
	//spdlog::info("[BaseClient]IN_KeyEvent-> eventcode:[{}] keynum:[{}] pszCurrentBinding:[{}]", eventcode, keynum, pszCurrentBinding);
	
	// Handle menu keys
	if((keynum == 70 || keynum == 57) && F::MenuMgr.IsVisible() && eventcode == 1) {
		F::MenuMgr.Toggle();
	}
	if((keynum > 0 && keynum < 11) && eventcode == 1) {
		if(F::MenuMgr.IsVisible()) {
			// spdlog::info("[BaseClient]IN_KeyEvent-> eventcode:[{}] keynum:[{}] pszCurrentBinding:[{}]", eventcode, keynum, pszCurrentBinding);
			F::MenuMgr.ProcessKey(keynum - 1);
			return 0;
		}
	}
	
	// Handle +zoom for ADS, +use (note: necola_ads and necola_ads_mixed handled via CommandManager callbacks only)
	if (G::Vars.enableAdsSupport && pszCurrentBinding) {
		// Block +attack/+attack2/+reload during ADS/MIXED transitions
		if (G::Vars.adsDisableFireDuringTransition
				&& (F::AdsMgr.IsAdsTransitioning() || F::AdsMgr.IsMixedTransitioning())
				&& eventcode == 1) {
			if (strcmp(pszCurrentBinding, "+attack") == 0
					|| strcmp(pszCurrentBinding, "+attack2") == 0
					|| strcmp(pszCurrentBinding, "+reload") == 0) {
				return 0;
			}
		}
		if (strcmp(pszCurrentBinding, "+zoom") == 0 && eventcode == 1) {
			// 禁用鼠标中键ADS切换时，跳过所有+zoom相关ADS逻辑
			if (!G::Vars.adsDisableMiddleMouseToggle) {
			// For native scope weapons with ADS_ONLY mode, block the original +zoom
			C_TerrorPlayer* pLocalAds = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocalAds && !pLocalAds->deadflag()) {
				C_TerrorWeapon* pWeaponAds = pLocalAds->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if (pWeaponAds && F::AdsMgr.ShouldBlockNativeZoom(pWeaponAds->GetWeaponID())) {
					// ADS_ONLY mode: trigger ADS first (caches animations on first use),
					// then check if weapon has ADS animations to decide whether to block native zoom.
					F::AdsMgr.OnZoomPressed();
					if (F::AdsMgr.HasAdsAnimations()) {
						return 0;
					}
					// No ADS animations even after caching: allow native zoom through.
					// OnZoomPressed ran and cached animations but did not enter ADS.
				} else {
					// Non-scope weapon or scope in disabled/mixed mode: trigger ADS normally
					F::AdsMgr.OnZoomPressed();
				}
			} else {
				// Player unavailable/dead: still trigger to handle state cleanup
				F::AdsMgr.OnZoomPressed();
			}
			} // !adsDisableMiddleMouseToggle
		} else if (strcmp(pszCurrentBinding, "+use") == 0 && eventcode == 1) {
			// +use triggers MIXED toggle in any state (normal or ADS)
			if (!G::Vars.adsDisableUseToggle) {
				F::AdsMgr.OnMixedPressed();
			}
			
		}
	}
	
	return Table.Original<FN>(Index)(ecx, edx, eventcode, keynum, pszCurrentBinding);
}

void BaseClient::Init()
{
	Table.Init(I::BaseClient);

	Table.Hook(&LevelInitPreEntity::Detour, LevelInitPreEntity::Index);
	Table.Hook(&LevelInitPostEntity::Detour, LevelInitPostEntity::Index);
	Table.Hook(&FrameStageNotify::Detour, FrameStageNotify::Index);
	Table.Hook(&IN_KeyEvent::Detour, IN_KeyEvent::Index);
	Table.Hook(&LevelShutdown::Detour, LevelShutdown::Index);
}
