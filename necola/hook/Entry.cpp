#include "Entry.h"
#include <iostream>
#include <stdlib.h>
#include <time.h>
#include <spdlog/spdlog.h>

#include "./Feature/InspectInitiative/InspectInitiative.h"
#include "./Feature/KillStatistics/KillStatistics.h"
#include "./Feature/ModPolymorphism/AddonModelInlineHook.h"
#include "./Feature/ModPolymorphism/ModPolymorphism.h"

#include "./Feature/WeaponParticleModify/WeaponTracersInlineHook.h"
#include "./Feature/WeaponParticleModify/EngineParticleManager.h"
#include "./Feature/SequenceModify/SequenceModify.h"
#include "./Feature/CommandManager/CommandManager.h"
#include "./Feature/MenuManager/MenuManager.h"
#include "./Feature/HitMarker/HitMarker.h"
#include "./Feature/DamageShower/DamageShower.h"
#include "./Feature/HeapSizeHook/HeapSizeHook.h"
#include "../sdk/utils/FeatureConfigManager.h"
#include "./Feature/AdsSupport/AdsSupport.h"

void CGlobal_ModuleEntry::Load()
{
	G::Vars.Load();
	if(G::Vars.enableHeapSizeHook) {
		while (!GetModuleHandleA("tier0.dll")){
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		F::HeapSizeHook.Init();
		//spdlog::info("F::HeapSizeHook.Init();");

		while (!GetModuleHandleA("datacache.dll")){
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		F::HeapSizeHook.PatchDataCacheSizeLimit();
		//spdlog::info("F::HeapSizeHook Comp;");
	}
	/*
	HMODULE hTier0 = GetModuleHandleA("tier0.dll");
	auto pfnCommandLineTier0 = reinterpret_cast<ICommandLine* (*)()>(
		GetProcAddress(hTier0, "CommandLine_Tier0"));
	if(pfnCommandLineTier0) {
		ICommandLine* m_pCommandLine = pfnCommandLineTier0();
		if(m_pCommandLine) {
			const char* cmdT = m_pCommandLine->GetCmdLine();
			int ft = m_pCommandLine->FindParm("-heapsize");
			int hp = m_pCommandLine->ParmValue("-heapsize", 0);
			spdlog::info("[CommandLine_Tier0] Cmd: [{}] ft:[{}] hp:[{}]", cmdT, ft, hp);

			spdlog::info("engine: [{}]", GetModuleHandleA("engine.dll") == nullptr);
		}
	}*/
	/*
	if(G::Vars.enableHeapSizeHook) {
		F::HeapSizeHook.Init();
		spdlog::info("F::HeapSizeHook.Init();");
	}*/
	int repeat = 0;
	while (!GetModuleHandleA("serverbrowser.dll")){

		repeat ++ ;
		std::this_thread::sleep_for(std::chrono::seconds(1));
		if(G::Vars.injectWaitTime > 0) {
			if(repeat > G::Vars.injectWaitTime){
				spdlog::info("Get serverbrowser.dll out of [{}] sec. pass",  G::Vars.injectWaitTime);
				break;
			}
		}
		
	}
	while (!GetModuleHandleA("client.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("engine.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("datacache.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("filesystem_stdio.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("vgui2.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("vguimatsurface.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("soundemittersystem.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	while (!GetModuleHandleA("soundemittersystem.dll")){
		std::this_thread::sleep_for(std::chrono::seconds(1));
	}
	//spdlog::info("F::HeapSizeHook.Init();");
	U::Offsets.Init();
	
	
	//Interfaces
	{
		I::BaseClient       = U::Interface.Get<IBaseClientDLL*>("client.dll", "VClient016");
		I::ClientEntityList = U::Interface.Get<IClientEntityList*>("client.dll", "VClientEntityList003");
		I::Prediction       = U::Interface.Get<IPrediction*>("client.dll", "VClientPrediction001");
		I::ModelInfo        = U::Interface.Get<IVModelInfo*>("engine.dll", "VModelInfoClient004");
		// I::GameMovement     = U::Interface.Get<IGameMovement*>("client.dll", "GameMovement001");
		// I::AchievementMgr = U::Interface.Get<IAchievementMgr*>("engine.dll", "ACHIEVEMENTMGR_INTERFACE_VERSION001");
		// I::ModelRender      = U::Interface.Get<IVModelRender*>("engine.dll", "VEngineModel016");
		I::GameEventManager = U::Interface.Get<IGameEventManager2*>("engine.dll", "GAMEEVENTSMANAGER002");
		I::EngineVGui       = U::Interface.Get<IEngineVGui*>("engine.dll", "VEngineVGui001");
		I::EngineClient     = U::Interface.Get<IVEngineClient*>("engine.dll", "VEngineClient013");
		I::EngineSound 		= U::Interface.Get<IEngineSound*>("engine.dll", "IEngineSoundClient003");
		I::NetworkStringTable = U::Interface.Get<INetworkStringTableContainer*>("engine.dll", "VEngineClientStringTable001");
		I::EngineTrace		= U::Interface.Get<IEngineTrace*>("engine.dll", "EngineTraceClient003");
		
		I::MDLCache 		= U::Interface.Get<IMDLCache*>("datacache.dll", "MDLCache004");

		I::FileSystem 		= U::Interface.Get<IFileSystem*>("filesystem_stdio.dll", "VFileSystem018");
		// std::cout << I::FileSystem << std::endl;

		I::VGuiPanel        = U::Interface.Get<IVGuiPanel*>("vgui2.dll", "VGUI_Panel009");
		I::VGuiSurface      = U::Interface.Get<IVGuiSurface*>("vgui2.dll", "VGUI_Surface031");
		I::MatSystemSurface = U::Interface.Get<IMatSystemSurface*>("vguimatsurface.dll", "VGUI_Surface031");
		//I::InputSystem		= U::Interface.Get<IInputSystem*>("inputsystem.dll", "InputSystemVersion001");
		I::SoundEmitterSystemBase		= U::Interface.Get<ISoundEmitterSystemBase*>("soundemittersystem.dll", "VSoundEmitter003");
		//I::Cvars	        = U::Interface.Get<ICvar*>("vstdlib.dll", "VEngineCvar007");
		{
			I::ClientMode = **reinterpret_cast<void***>(U::Offsets.m_dwClientMode);
			I::GlobalVars = **reinterpret_cast<CGlobalVarsBase***>(U::Offsets.m_dwGlobalVars);
			I::ParticleSystemMgr = **reinterpret_cast<void***>(U::Offsets.m_dwCParticleSystemMgr);
			// std::cout << I::ParticleSystemMgr << std::endl;
		}
	}

	// rand seed
	{
		srand(time(NULL));
	}



	G::InputManagerI.Init();
	G::Hooks.Init();

	// Initialize EventListener2 subclasses for damage and hitmarker features
	// if (G::Vars.enableDamageShower) {
	//	F::DMGShower.Init();
	// }
	if (G::Vars.enableHitMarker) {
		F::HitMarkerInstance.Init();
	}

	if(G::Vars.enableModelPolymorphism) {
		if(U::Offsets.m_dwCreateAddonModel) {
			//spdlog::debug("[NecolaPolymorphis]Entry::Hook Sub10226320");
			F::AddonModelModify.SetBaseFunctionAddress(U::Offsets.m_dwCreateAddonModel);
			F::AddonModelModify.InstallHook();
		}
		F::Polymorphism.ScanAndLoadAddonVPKs();
	}

	if(G::Vars.shootingParticlesFXChange) {
		if(U::Offsets.m_dwOnWeaponFireFx) {
			F::WeaponTracersChangeHook.SetBaseFunctionAddress(U::Offsets.m_dwOnWeaponFireFx);
			F::WeaponTracersChangeHook.InstallHook();
		}

		if(U::Offsets.m_dwParticleTracerCallback) {
			F::ParticlekHook.SetBaseFunctionAddress(U::Offsets.m_dwParticleTracerCallback);
			F::ParticlekHook.InstallHook();
		}
	}
	// Load FeatureConfig BEFORE hooking RecvProps, so that logging flags
	// (sequenceLog, adsLog) are available when RecvPropDataHook runs.
	{
		nlohmann::json doc = NecolaConfig::LoadConfig();
		if(G::Vars.openKillStatistics) {
			F::KSCounter.loadFromDoc(doc);
			G::Vars.killCountMode = F::KSCounter.killCountMode;
		}
		F::Inspect.loadFromDoc(doc);
		if (doc.contains("SequenceModify")) {
			const auto& seq = doc["SequenceModify"];
			G::Vars.sequenceLog = seq.value("SequenceLog", false);
			G::Vars.animSequenceModify = seq.value("AnimSequenceModify", false);
			G::Vars.ignoreShotgunSequence = seq.value("IgnoreShotgunSequence", false);
			G::Vars.sequenceModifyMode = seq.value("SeqModifyMode", 1);
			// Per-weapon toggles
			G::Vars.seqModifyEnablePistol                  = seq.value("EnablePistol", true);
			G::Vars.seqModifyEnablePistolDual              = seq.value("EnablePistolDual", true);
			G::Vars.seqModifyEnableDeagle                  = seq.value("EnableDeagle", true);

			G::Vars.seqModifyEnableUzi                     = seq.value("EnableUzi", true);
			G::Vars.seqModifyEnableMac10                   = seq.value("EnableMac10", true);
			G::Vars.seqModifyEnableMP5                     = seq.value("EnableMP5", true);
			G::Vars.seqModifyEnablePumpShotgun             = seq.value("EnablePumpShotgun", true);
			G::Vars.seqModifyEnableAutoShotgun             = seq.value("EnableAutoShotgun", true);
			G::Vars.seqModifyEnableChromeShotgun           = seq.value("EnableChromeShotgun", true);
			G::Vars.seqModifyEnableSpas                    = seq.value("EnableSpas", true);
			G::Vars.seqModifyEnableM16A1                   = seq.value("EnableM16A1", true);
			G::Vars.seqModifyEnableScar                    = seq.value("EnableScar", true);
			G::Vars.seqModifyEnableAK47                    = seq.value("EnableAK47", true);
			G::Vars.seqModifyEnableSSG552                  = seq.value("EnableSSG552", true);
			G::Vars.seqModifyEnableM60                     = seq.value("EnableM60", true);
			G::Vars.seqModifyEnableHuntingRifle            = seq.value("EnableHuntingRifle", true);
			G::Vars.seqModifyEnableMilitarySniper          = seq.value("EnableMilitarySniper", true);
			G::Vars.seqModifyEnableAWP                     = seq.value("EnableAWP", true);
			G::Vars.seqModifyEnableScout                   = seq.value("EnableScout", true);
			G::Vars.seqModifyEnableGrenadeLauncher         = seq.value("EnableGrenadeLauncher", true);
			G::Vars.seqModifyEnableMeleeBat                = seq.value("EnableMeleeBat", true);
			G::Vars.seqModifyEnableMeleeCricketbat         = seq.value("EnableMeleeCricketbat", true);
			G::Vars.seqModifyEnableMeleeCrowbar            = seq.value("EnableMeleeCrowbar", true);
			G::Vars.seqModifyEnableMeleeGuitar             = seq.value("EnableMeleeGuitar", true);
			G::Vars.seqModifyEnableMeleeFireaxe            = seq.value("EnableMeleeFireaxe", true);
			G::Vars.seqModifyEnableMeleePan                = seq.value("EnableMeleePan", true);
			G::Vars.seqModifyEnableMeleeGolfclub           = seq.value("EnableMeleeGolfclub", true);
			G::Vars.seqModifyEnableMeleeKatana             = seq.value("EnableMeleeKatana", true);
			G::Vars.seqModifyEnableMeleeKnife              = seq.value("EnableMeleeKnife", true);
			G::Vars.seqModifyEnableMeleeMachete            = seq.value("EnableMeleeMachete", true);
			G::Vars.seqModifyEnableMeleePitchfork          = seq.value("EnableMeleePitchfork", true);
			G::Vars.seqModifyEnableMeleeShield             = seq.value("EnableMeleeShield", true);
			G::Vars.seqModifyEnableMeleeShovel             = seq.value("EnableMeleeShovel", true);
			G::Vars.seqModifyEnableMeleeTonfa              = seq.value("EnableMeleeTonfa", true);
			G::Vars.seqModifyEnableFirstaidKit             = seq.value("EnableFirstaidKit", true);
			G::Vars.seqModifyEnableDefibrillator           = seq.value("EnableDefibrillator", true);
			G::Vars.seqModifyEnableUpgradepackIncendiary   = seq.value("EnableUpgradepackIncendiary", true);
			G::Vars.seqModifyEnableUpgradepackExplosive    = seq.value("EnableUpgradepackExplosive", true);
			G::Vars.seqModifyEnableMolotov                 = seq.value("EnableMolotov", true);
			G::Vars.seqModifyEnablePipebomb                = seq.value("EnablePipebomb", true);
			G::Vars.seqModifyEnableVomitjar                = seq.value("EnableVomitjar", true);
			G::Vars.seqModifyEnablePainpills               = seq.value("EnablePainpills", true);
			G::Vars.seqModifyEnableAdrenaline              = seq.value("EnableAdrenaline", true);
		}
		if (doc.contains("SceneParticle")) {
			G::Vars.sceneParticlePlayMode = doc["SceneParticle"].value("PlayMode", 0);
		}
		if (doc.contains("WeaponParticle")) {
			G::Vars.tracerOnlySelf = doc["WeaponParticle"].value("TracerOnlySelf", false);
		}
		if (doc.contains("ModelPolymorphism")) {
			const auto& poly = doc["ModelPolymorphism"];
			G::Vars.modelPolymorphismMode = poly.value("PolyMode", 1);

			G::Vars.modelPolymorphismNoWorldModelReplace = poly.value("NoWorldModelReplace", false);
			G::Vars.modelPolymorphismNoDefaultVModel = poly.value("NoDefaultVModel", false);
		}
		// Load all ADS config (enableAdsSupport, adsLog, adsHideCrosshairMode, per-weapon crosshair, scope modes)
		F::AdsMgr.LoadConfig(doc);
		// Load DamageShower config (dmgParticle, maxDistance, dmgDisplayInterval)
		F::DMGShower.loadFromDoc(doc);
	}

	{
		F::SModify.RecvPropDataHook();
	}

	{
		F::Inspect.bindInspectInitiative();
	}

	// 初始化 ADS 支持
	if (G::Vars.enableAdsSupport) {
		F::AdsMgr.Init();
	}

	
	
	// G::InputManagerI.AddHotkey(84, [](){


	// 	//if(I::SoundEmitterSystemBase) {
	// 		// spdlog::info("I::SoundEmitterSystemBase AddSoundsFromFileOffsetNoPreload");
	// 		// I::SoundEmitterSystemBase->AddSoundsFromFileOffsetNoPreload("scripts/game_sounds_necola.txt");
	// 		// I::EngineClient->ClientCmd("necola_menu");
	
			
	// 		// 	int iAttachment = pWeapon->LookupAttachment("muzzle_flash");
	// 		// 	spdlog::info("BaseCombatWeapon FireBullet iAttachment[{}]", iAttachment);
	// 		// 	F::ParticleMgr.CreateCustomParticle(pWeapon->GetBaseAnimating(), "xx3C_MF1_YGD1-CF", 5, iAttachment);
	// 		// }
	// 		// C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
	// 		// if(pViewModel) {
	// 		// 	int iAttachment = pViewModel->LookupAttachment("muzzle_flash");
	// 		// 	spdlog::info("BaseCombatWeapon FireBullet iAttachment[{}]", iAttachment);
	// 		// 	F::ParticleMgr.CreateCustomParticle(pViewModel->GetBaseAnimating(), "xx3C_MF1_YGD1-CF", 5, iAttachment);
	// 		// }
			
	// 	//}
	// });
	
	/*
	G::InputManagerI.AddHotkey(VK_END, [](){
		if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if(pLocal && !pLocal->deadflag()){
				F::ParticleMgr.StopCustomParticle(pLocal->GetBaseAnimating(), "xx3_Scenery1_sakura");
			}
			
		}
	});
	*/

	{
		F::MenuMgr.InitMenuFonts();
		F::MenuMgr.InitConfigSwitches();
	}
	
	{
		F::CmdMgr.RegistCommand("ncl_particle_start", F::ParticleMgr.StartParticle, "start a particle");
		F::CmdMgr.RegistCommand("ncl_particle_stop", F::ParticleMgr.StopParticle, "stop a particle");
		F::CmdMgr.RegistCommand("necola_menu", F::MenuMgr.ToggleNecolaMenu, "toggle necola menu");
		F::CmdMgr.RegistCommand("necola_mod_next", [](int*) {
			F::Polymorphism.NextLocalWeaponPoly();
		}, "switch local active weapon polymorphism to next variant");
		// necola_ads: ADS toggle command for mixed scope mode
		F::CmdMgr.RegistCommand("necola_ads", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.OnNecolaAdsPressed();
			}
		}, "toggle Necola ADS");
		// necola_ads_mixed: MIXED state toggle command
		F::CmdMgr.RegistCommand("necola_ads_mixed", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.OnMixedPressed();
			}
		}, "toggle Necola ADS MIXED state");
		// necola_ads_foreceback: forceback to normal state from any ADS level
		F::CmdMgr.RegistCommand("necola_ads_forceback", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.OnForcebackPressed();
			}
		}, "forceback ADS to normal state");
		// necola_ads_back: go back to previous ADS/MIXED state
		F::CmdMgr.RegistCommand("necola_ads_back", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.OnAdsBackPressed();
			}
		}, "go back to previous ADS state");
		//spdlog::info("F::CmdMgr.RegistCommand");
	}
	
	// F::CmdMgr.RegistCommand("ncl_startparticle", )
	
}

void CGlobal_ModuleEntry::undo()
{
	// Cleanup EventListener2 registrations
	if (G::Vars.enableDamageShower) {
		F::DMGShower.Shutdown();
	}
	if (G::Vars.enableHitMarker) {
		F::HitMarkerInstance.Shutdown();
	}

	G::Hooks.undo();
	G::InputManagerI.undo();
	F::SModify.RecvPropDataUnhook();
	if(G::Vars.enableModelPolymorphism) {
		F::AddonModelModify.RemoveHook();
	}
	if(G::Vars.shootingParticlesFXChange) {
		F::ParticlekHook.RemoveHook();
		F::WeaponTracersChangeHook.RemoveHook();
	}
	F::HeapSizeHook.Undo();
}
