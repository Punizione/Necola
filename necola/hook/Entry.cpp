#include "Entry.h"
#include <iostream>
#include <stdlib.h>
#include <time.h>
#include <spdlog/spdlog.h>

#include "./Feature/InspectInitiative/InspectInitiative.h"
#include "./Feature/KillStatistics/KillStatistics.h"
#include "./Feature/ModPolymorphism/AddonModelInlineHook.h"
#include "./Feature/ModPolymorphism/ModPolymorphism.h"
#include "./Feature/ModPolymorphism/MdlRuntimeBridge.h"

#include "./Feature/WeaponParticleModify/WeaponTracersInlineHook.h"
#include "./Feature/WeaponParticleModify/EngineParticleManager.h"
#include "./Feature/SequenceModify/SequenceModify.h"
#include "./Feature/CommandManager/CommandManager.h"
#include "./Feature/MenuManager/MenuManager.h"
#include "./Feature/HeapSizeHook/HeapSizeHook.h"
#include "../sdk/utils/FeatureConfigManager.h"
#include "./Feature/AdsSupport/AdsSupport.h"
#include "./Feature/AdsSupport/AdsScopeRenderTarget.h"
#include "./Feature/ViewModelAddon/ViewModelAddonConfig.h"
#include "./Feature/ViewModelAddon/ViewModelAddonEditor.h"
#include "./Feature/ViewModelAddon/ViewModelAddonManager.h"
#include "./Feature/ViewModelCamera/ViewModelCameraController.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>

void CGlobal_ModuleEntry::Load()
{
	G::Vars.Load();
	const nlohmann::json loggingConfig = NecolaConfig::LoadConfig();
	if(loggingConfig.is_object()) {
		const auto addonSection = loggingConfig.find("ViewModelAddon");
		if(addonSection != loggingConfig.end()) {
			G::Vars.viewModelAddonLog = false;
			if(addonSection->is_object()) {
				const auto addonLog = addonSection->find("AddonLog");
				if(addonLog != addonSection->end() && addonLog->is_boolean()) {
					G::Vars.viewModelAddonLog = addonLog->get<bool>();
				}
			}
		}

		const auto adsSection = loggingConfig.find("AdsSupport");
		if(adsSection != loggingConfig.end()) {
			if(!adsSection->is_object()) {
				G::Vars.adsScopeLog = false;
				G::Vars.adsScopeRenderTargetSize = 512;
			} else {
				G::Vars.adsScopeLog = false;
				const auto scopeLog = adsSection->find("ScopeLog");
				if(scopeLog != adsSection->end() && scopeLog->is_boolean()) {
					G::Vars.adsScopeLog = scopeLog->get<bool>();
				}
				// Semi-hidden knob: read-only here and sanitized (256/512/1024,
				// else 512); never written back by SaveConfig. Must run before
				// the engine's native render-target allocation window.
				int scopeRenderTargetSize = 512;
				const auto configuredSize =
					adsSection->find("ScopeRenderTargetSize");
				if(configuredSize != adsSection->end()
						&& configuredSize->is_number_integer()) {
					const auto value = configuredSize->get<
						nlohmann::json::number_integer_t>();
					if(value == 256 || value == 512 || value == 1024) {
						scopeRenderTargetSize = static_cast<int>(value);
					}
				}
				G::Vars.adsScopeRenderTargetSize = scopeRenderTargetSize;
			}
		}
	}

	// The engine registers built-in render targets very early. Acquire
	// VMaterialSystem080 and hook the closing edge of that native allocation
	// window before the legacy serverbrowser/client initialization waits. The
	// ADS target size starts with the kpatch.ini value and may be replaced above
	// by the sanitized early JSON override before this allocation window.
	while (!GetModuleHandleA("materialsystem.dll")) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	while (!I::MaterialSystem) {
		I::MaterialSystem = U::Interface.Get<IMaterialSystem*>(
			"materialsystem.dll", "VMaterialSystem080");
		if (!I::MaterialSystem) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}
	F::AdsScopeRT.InstallNativeAllocationHook();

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
	while (!GetModuleHandleA("materialsystem.dll")){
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
		I::ModelRender      = U::Interface.Get<IVModelRender*>("engine.dll", "VEngineModel016");
		I::GameEventManager = U::Interface.Get<IGameEventManager2*>("engine.dll", "GAMEEVENTSMANAGER002");
		I::EngineVGui       = U::Interface.Get<IEngineVGui*>("engine.dll", "VEngineVGui001");
		I::EngineClient     = U::Interface.Get<IVEngineClient*>("engine.dll", "VEngineClient013");
		I::EngineSound 		= U::Interface.Get<IEngineSound*>("engine.dll", "IEngineSoundClient003");
		I::NetworkStringTable = U::Interface.Get<INetworkStringTableContainer*>("engine.dll", "VEngineClientStringTable001");
		I::EngineTrace		= U::Interface.Get<IEngineTrace*>("engine.dll", "EngineTraceClient003");
		I::RenderView       = U::Interface.Get<IVRenderView*>("engine.dll", "VEngineRenderView013");
		I::MaterialSystem  = U::Interface.Get<IMaterialSystem*>("materialsystem.dll", "VMaterialSystem080");
		
		I::MDLCache 		= U::Interface.Get<IMDLCache*>("datacache.dll", "MDLCache004");

		I::FileSystem 		= U::Interface.Get<IFileSystem*>("filesystem_stdio.dll", "VFileSystem018");
		// std::cout << I::FileSystem << std::endl;

		I::VGuiPanel        = U::Interface.Get<IVGuiPanel*>("vgui2.dll", "VGUI_Panel009");
		I::VGuiSurface      = U::Interface.Get<IVGuiSurface*>("vgui2.dll", "VGUI_Surface031");
		I::MatSystemSurface = U::Interface.Get<IMatSystemSurface*>("vguimatsurface.dll", "VGUI_Surface031");
		//I::InputSystem		= U::Interface.Get<IInputSystem*>("inputsystem.dll", "InputSystemVersion001");
		I::SoundEmitterSystemBase		= U::Interface.Get<ISoundEmitterSystemBase*>("soundemittersystem.dll", "VSoundEmitter003");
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
	F::ViewModelCameraMgr.Initialize();
	G::Hooks.Init();

	if(G::Vars.enableModelPolymorphism) {
		if(MdlRuntimeBridge::Enabled) F::MdlRuntime.Initialize();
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
	// Load FeatureConfig BEFORE feature initialization and RecvProp hooks so
	// category logging flags are available to every startup path.
	bool viewModelAddonEnabledConfigured = false;
	{
		nlohmann::json doc = NecolaConfig::LoadConfig();
		if(doc.contains("ViewModelAddon") && doc["ViewModelAddon"].is_object()) {
			const auto& addon = doc["ViewModelAddon"];
			G::Vars.viewModelAddonLog = addon.value("AddonLog", false);
			if(addon.contains("Enabled") && addon["Enabled"].is_boolean()) {
				G::Vars.viewModelAddonEnabled = addon["Enabled"].get<bool>();
				viewModelAddonEnabledConfigured = true;
			} else {
				G::Vars.viewModelAddonEnabled = false;
			}
		} else {
			G::Vars.viewModelAddonEnabled = false;
			G::Vars.viewModelAddonLog = false;
		}
		// The statistics runtime switch controls event processing, not whether its
		// persisted menu mode is visible. Always load the saved mode so the menu
		// title is correct even when statistics collection is disabled.
		F::KSCounter.loadFromDoc(doc);
		G::Vars.killCountMode = F::KSCounter.killCountMode;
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
	}
	std::optional<bool> legacyViewModelAddonEnabled;
	const bool viewModelAddonProfilesLoaded =
		F::ViewModelAddonConfigMgr.Load(&legacyViewModelAddonEnabled);
	if(!viewModelAddonProfilesLoaded) {
		if(G::Vars.viewModelAddonLog) {
			spdlog::warn("[ViewModelAddon] Profiles disabled for this session: {}",
				F::ViewModelAddonConfigMgr.LastError());
		}
	}
	if(legacyViewModelAddonEnabled.has_value()) {
		bool featureSwitchPersisted = viewModelAddonEnabledConfigured;
		if(!viewModelAddonEnabledConfigured) {
			// Preserve the legacy runtime state for this session even if the
			// FeatureConfig write fails. In that failure case the old field is
			// intentionally kept so migration can be retried next launch.
			G::Vars.viewModelAddonEnabled = *legacyViewModelAddonEnabled;
			nlohmann::json doc = NecolaConfig::LoadConfig();
			if(!doc.is_object()) doc = nlohmann::json::object();
			try {
				if(!doc.contains("ViewModelAddon")
						|| !doc["ViewModelAddon"].is_object()) {
					doc["ViewModelAddon"] = nlohmann::json::object();
				}
				doc["ViewModelAddon"]["Enabled"] = G::Vars.viewModelAddonEnabled;
				featureSwitchPersisted = NecolaConfig::SaveConfig(doc);
			} catch(...) {
				featureSwitchPersisted = false;
			}
			if(!featureSwitchPersisted && G::Vars.viewModelAddonLog) {
				spdlog::warn("[ViewModelAddon] Could not migrate the legacy runtime "
					"switch to FeatureConfig.json; migration will retry next launch");
			}
		}
		if(featureSwitchPersisted && viewModelAddonProfilesLoaded
				&& !F::ViewModelAddonConfigMgr.Save() && G::Vars.viewModelAddonLog) {
			spdlog::warn("[ViewModelAddon] Runtime switch migrated, but the legacy "
				"field could not be removed from ViewModelAddons.json: {}",
				F::ViewModelAddonConfigMgr.LastError());
		}
	}
	F::ViewModelAddonMgr.Initialize();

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
		F::CmdMgr.RegistCommand("necola_viewmodel_addon_editor", [](int*) {
			if(F::ViewModelAddonEditorMgr.IsActive()) return;
			const bool restoreMenu = F::MenuMgr.IsVisible();
			if(restoreMenu) F::MenuMgr.Toggle();
			std::string result;
			if(!F::ViewModelAddonEditorMgr.Open(result)) {
				if(G::Vars.viewModelAddonLog)
					spdlog::warn("[ViewModelAddonEditor] {}", result);
			}
		}, "open the Necola ViewModel addon editor");
		F::CmdMgr.RegistCommand("necola_viewmodel_camera_offset", [](int* rawArgs) {
			if(F::AdsMgr.IsModeCSession()) return;
			if(!rawArgs) return;
			const auto& args = *reinterpret_cast<const CCommand*>(rawArgs);
			if(args.ArgC() != 4) return;
			Vector target{};
			for(int index = 0; index < 3; ++index) {
				const char* text = args.Arg(index + 1);
				if(!text || !*text) return;
				char* end = nullptr;
				errno = 0;
				const float value = std::strtof(text, &end);
				if(text == end || !end || *end != '\0' || errno == ERANGE
						|| !std::isfinite(value)) return;
				target[index] = value;
			}
			F::ViewModelCameraMgr.SetTargetOffset(target);
		}, "move the local ViewModel camera origin by x y z over 0.2 seconds");
		F::CmdMgr.RegistCommand("necola_viewmodel_camera_reset", [](int* rawArgs) {
			if(F::AdsMgr.IsModeCSession()) return;
			if(!rawArgs) return;
			const auto& args = *reinterpret_cast<const CCommand*>(rawArgs);
			if(args.ArgC() != 1) return;
			F::ViewModelCameraMgr.ResetTargetOffset();
		}, "return the local ViewModel camera origin to zero over 0.2 seconds");
		F::CmdMgr.RegistCommand("necola_mod_next", [](int*) {
			F::Polymorphism.NextLocalWeaponPoly();
		}, "switch local active weapon polymorphism to next variant");
		// necola_ads: ADS toggle command for mixed scope mode
		F::CmdMgr.RegistCommand("necola_ads", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.OnNecolaAdsPressed();
			}
		}, "toggle Necola ADS when hold mode is disabled");
		F::CmdMgr.RegistCommand("+necola_ads", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.OnNecolaAdsPlusPressed();
			}
		}, "press Necola ADS: hold ADS1 when enabled, otherwise toggle");
		F::CmdMgr.RegistCommand("-necola_ads", [](int*) {
			F::AdsMgr.OnNecolaAdsMinusReleased();
		}, "release a +necola_ads hold and return ADS1 to normal");
		F::CmdMgr.RegistCommand("necola_ads_1", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPressed(F::AdsSupport::ADS_LEVEL1);
		}, "enter, advance, or exit Necola ADS level 1");
		F::CmdMgr.RegistCommand("necola_ads_2", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPressed(F::AdsSupport::ADS_LEVEL2);
		}, "enter, advance, or exit Necola ADS level 2");
		F::CmdMgr.RegistCommand("necola_ads_3", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPressed(F::AdsSupport::ADS_LEVEL3);
		}, "enter, advance, or exit Necola ADS level 3");
		F::CmdMgr.RegistCommand("necola_ads_4", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPressed(F::AdsSupport::ADS_LEVEL4);
		}, "enter, advance, or exit Necola ADS level 4");
		F::CmdMgr.RegistCommand("+necola_ads_1", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPlusPressed(F::AdsSupport::ADS_LEVEL1);
		}, "press Necola ADS level 1 with optional hold ownership");
		F::CmdMgr.RegistCommand("-necola_ads_1", [](int*) {
			F::AdsMgr.OnDirectAdsLevelMinusReleased(F::AdsSupport::ADS_LEVEL1);
		}, "release a +necola_ads_1 hold and return to normal");
		F::CmdMgr.RegistCommand("+necola_ads_2", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPlusPressed(F::AdsSupport::ADS_LEVEL2);
		}, "press Necola ADS level 2 with optional hold ownership");
		F::CmdMgr.RegistCommand("-necola_ads_2", [](int*) {
			F::AdsMgr.OnDirectAdsLevelMinusReleased(F::AdsSupport::ADS_LEVEL2);
		}, "release a +necola_ads_2 hold and return to normal");
		F::CmdMgr.RegistCommand("+necola_ads_3", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPlusPressed(F::AdsSupport::ADS_LEVEL3);
		}, "press Necola ADS level 3 with optional hold ownership");
		F::CmdMgr.RegistCommand("-necola_ads_3", [](int*) {
			F::AdsMgr.OnDirectAdsLevelMinusReleased(F::AdsSupport::ADS_LEVEL3);
		}, "release a +necola_ads_3 hold and return to normal");
		F::CmdMgr.RegistCommand("+necola_ads_4", [](int*) {
			F::AdsMgr.OnDirectAdsLevelPlusPressed(F::AdsSupport::ADS_LEVEL4);
		}, "press Necola ADS level 4 with optional hold ownership");
		F::CmdMgr.RegistCommand("-necola_ads_4", [](int*) {
			F::AdsMgr.OnDirectAdsLevelMinusReleased(F::AdsSupport::ADS_LEVEL4);
		}, "release a +necola_ads_4 hold and return to normal");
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
		F::CmdMgr.RegistCommand("necola_ads_scope_zoom_in", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsScopeRT.AdjustZoom(1, F::AdsMgr.IsAdsActive());
			}
		}, "increase Necola ADS scope magnification");
		F::CmdMgr.RegistCommand("necola_ads_scope_zoom_out", [](int*) {
			if (G::Vars.enableAdsSupport) {
				F::AdsScopeRT.AdjustZoom(-1, F::AdsMgr.IsAdsActive());
			}
		}, "decrease Necola ADS scope magnification");
		//spdlog::info("F::CmdMgr.RegistCommand");
	}
	
	// F::CmdMgr.RegistCommand("ncl_startparticle", )
	
}

void CGlobal_ModuleEntry::undo()
{
	F::ViewModelAddonEditorMgr.Shutdown();
	F::ViewModelAddonMgr.Shutdown();
	F::ViewModelCameraMgr.Shutdown();
	// Restore compatibility material variables before render hooks disappear.
	F::AdsScopeRT.Shutdown();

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
