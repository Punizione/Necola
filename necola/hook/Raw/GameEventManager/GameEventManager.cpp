#include "GameEventManager.h"

#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/KillStatistics/KillStatistics.h"
#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"
#include "../../Feature/AdsSupport/AdsSupport.h"
 
using namespace Hooks;

// bool __fastcall GameEventManager::FireEvent::Detour(void* ecx, void* edx,  IGameEvent *event, bool bDontBroadcast)
// {
// 	const char *name = event->GetName();
// 	// std::cout << "Event: [" << name << "]" << std::endl;
// 	// if(G::Vars.openKillStatistics) {
// 	// 	F::KSCounter.FireEvent(name, event);
// 	// }
// 	spdlog::debug("Event: [{}] ", name);
//     return Table.Original<FN>(Index)(ecx, edx, event, bDontBroadcast);
// }


bool __fastcall GameEventManager::FireEventClient::Detour(void* ecx, void* edx,  IGameEvent *event) {
	
	// spdlog::debug("FireEvent: {}", event->GetName());
	const char *name = event->GetName();
	// std::cout << "EventClient: [" << name << "]" << std::endl;
	// spdlog::debug("EventClient: [{}] ", name);
	if(G::Vars.openKillStatistics) {
		F::KSCounter.FireEventClient(name, event);
	}
	if(G::Vars.enableModelPolymorphism) {
		if(strcmp("spawner_give_item", name) == 0) {
			if (F::Polymorphism.IsEnabled()) {
				// std::cout << "EventClient: [" << name << "]" << std::endl;
				int userid = event->GetInt("userid");
				const char* itemName = event->GetString("item");
				int spawnerEntityID = event->GetInt("spawner");
				F::Polymorphism.CacheEntityPolyInSpawnerGiveItem(userid, itemName, spawnerEntityID);
			}
				
		} else if(strcmp("mission_lost", name) == 0) {
			F::Polymorphism.clearWhenMisssonLost();
		}
	}

	if(strcmp("map_transition", name) == 0) {
		std::string& currentScene = F::ParticleMgr.getCurrentScene();
		if(!currentScene.empty()) {
			F::ParticleMgr.setMapTranstion(true);
		}
		// Reset ADS/MIXED state on map transition
		if (G::Vars.enableAdsSupport) {
			F::AdsMgr.SilentExitADS();
		}
	}

	// Reset ADS/MIXED state on mission lost
	if(strcmp("mission_lost", name) == 0) {
		if (G::Vars.enableAdsSupport) {
			F::AdsMgr.SilentExitADS();
		}
	}

	// Reset ADS/MIXED state on local player death
	if(strcmp("player_death", name) == 0) {
		if (G::Vars.enableAdsSupport) {
			int userid = event->GetInt("userid");
			int iLocal = I::EngineClient->GetLocalPlayer();
			if (I::EngineClient->GetPlayerForUserID(userid) == iLocal) {
				F::AdsMgr.SilentExitADS();
			}
		}
	}

	// Reset ADS/MIXED state on weapon change (safety net for weapon_pickup and player_use)
	if (strcmp("weapon_pickup", name) == 0 || strcmp("player_use", name) == 0) {
		if (G::Vars.enableAdsSupport && (F::AdsMgr.IsAdsActive() || F::AdsMgr.IsMixedActive())) {
			int userid = event->GetInt("userid");
			int iLocal = I::EngineClient->GetLocalPlayer();
			if (I::EngineClient->GetPlayerForUserID(userid) == iLocal) {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(iLocal)->As<C_TerrorPlayer*>();
				if (pLocal && !pLocal->deadflag()) {
					C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					if (weapon) {
						int weaponEntIdx = weapon->entindex();
						bool isDual = weapon->GetWeaponID() == WEAPON_PISTOL && weapon->IsDualWielding();
						if (weaponEntIdx != F::AdsMgr.GetCachedWeaponEntIdx() ||
							(weapon->GetWeaponID() == WEAPON_PISTOL && isDual != F::AdsMgr.GetCachedIsDualPistol())) {
							F::AdsMgr.SilentExitADS();
						}
					}
				}
			}
		}
	}
	
	return Table.Original<FN>(Index)(ecx, edx, event);
}

void GameEventManager::Init()
{
	Table.Init(I::GameEventManager);
	// Table.Hook(&FireEvent::Detour, FireEvent::Index);
	Table.Hook(&FireEventClient::Detour, FireEventClient::Index);
}
