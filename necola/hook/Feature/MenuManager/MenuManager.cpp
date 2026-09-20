#include "MenuManager.h"
#include "../../Vars.h"
#include "../KillStatistics/KillStatistics.h"
#include "../InspectInitiative/InspectInitiative.h"
#include <vector>


void InGameMenu::EngineDrawFilledRect(const int x1, const int y1, const int x2, const int y2, const Color& color) {
	// spdlog::info("[InGameMenu]drawFilledRect: x1[{}] y1[{}] x2[{}] y2[{}]", x1, y1, x2, y2);
	I::MatSystemSurface->DrawSetColor(color);
	I::MatSystemSurface->DrawFilledRect(x1, y1, x2, y2);
}


void InGameMenu::EngineDrawOutlinedRect(const int x1, const int y1, const int x2, const int y2, const Color& color){
	I::MatSystemSurface->DrawSetColor(color);
	I::MatSystemSurface->DrawOutlinedRect(x1, y1, x2, y2);
}


void InGameMenu::EngineDrawText(const char* text, const int x, const int y, const Color& color) {
	// va_list va_alist;
	// char cbuffer[1024] = { '\0' };
	wchar_t wstr[1024] = { '\0' };

	// va_start(va_alist, text);
	// vsprintf_s(cbuffer, text, va_alist);
	// va_end(va_alist);

	MultiByteToWideChar(CP_UTF8, 0, text, -1, wstr, 1024);
	I::MatSystemSurface->DrawSetTextFont(inGameMenuFONT);
	I::MatSystemSurface->DrawSetTextColor(color);
	I::MatSystemSurface->DrawSetTextPos(x, y);
	// I::MatSystemSurface->DrawSetTextFont(dwFont);
	I::MatSystemSurface->DrawPrintText(wstr, wcslen(wstr));

}


void InGameMenu::EngineDrawLine(const int x, const int y, const int x1, const int y1, const Color& color)
{
	I::MatSystemSurface->DrawSetColor(color);
	I::MatSystemSurface->DrawLine(x, y, x1, y1);
}

void InGameMenu::ToggleNecolaMenu(int* a1) {
	if(I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
		F::MenuMgr.Toggle();

	}

}


void InGameMenu::InitMenuFonts() {
	if(I::MatSystemSurface) {
		inGameMenuFONT = I::MatSystemSurface->CreateFont();
		I::MatSystemSurface->SetFontGlyphSet(inGameMenuFONT, "Tahoma", 25, 700, 0 , 0, FONTFLAG_OUTLINE, 0, 0);
	}
}

void InGameMenu::RebuildViewModelAddonCatalogMenu() {
	auto catalogMenu = FindMenuById("viewmodel_addons");
	if(!catalogMenu) return;
	catalogMenu->clearAllItems();
	catalogMenu->addOption("打开挂件编辑器", [this]() {
		const bool restoreMenu = IsVisible();
		if(restoreMenu) Toggle();
		std::string result;
		if(!F::ViewModelAddonEditorMgr.Open(result)) {
			if(G::Vars.viewModelAddonLog)
				spdlog::warn("[ViewModelAddonEditor] {}", result);
		}
	});
	catalogMenu->addSwitch("启用ViewModel挂件运行时",
		F::ViewModelAddonMgr.RuntimeEnabled(), [](bool enabled) {
			if(!F::ViewModelAddonMgr.SetRuntimeEnabled(enabled)) {
				if(G::Vars.viewModelAddonLog) {
					spdlog::warn("[ViewModelAddon] Failed to persist runtime switch "
						"to FeatureConfig.json");
				}
			}
		});
	// 早期测试期的状态/清单刷新/逐挂件详情/清单问题子菜单已移除：
	// 挂件清单不再写入菜单，运行时状态通过编辑器与日志查看。
}

void InGameMenu::LoadConfigOptions() {
	G::Particle.menuOptionClear();
	FileFindHandle_t handle;
	const char* pFilename = I::FileSystem->FindFirst("particles/necola_*.json", &handle);
	while (pFilename)
	{
		char fullPath[256];
		snprintf(fullPath, sizeof(fullPath), "particles/%s", pFilename);

		FileHandle_t file = I::FileSystem->Open(fullPath, "rb", "GAME");
		if (file && FILESYSTEM_INVALID_HANDLE != file) {
			LoadOption(file);
			I::FileSystem->Close(file);
		}
		pFilename = I::FileSystem->FindNext(handle);
	}
	I::FileSystem->FindClose(handle);
}

void InGameMenu::LoadOption(FileHandle_t file) {
 	int fileSize = I::FileSystem->Size(file);
    if (fileSize <= 0)
    {
        return;
    }
    std::vector<char> jsonBuffer(static_cast<size_t>(fileSize) + 1);
    int bytesRead = I::FileSystem->Read(jsonBuffer.data(), fileSize, file);
    if (bytesRead < 0) {
        return;
    }
    if (bytesRead > fileSize) {
        return;
    }
    jsonBuffer[bytesRead] = '\0';

    try
    {
        json doc = json::parse(jsonBuffer.data());
        parseOption(doc);
    } catch (const std::exception& e) {
		return ;
	}
}

void InGameMenu::parseOption(const json& jsonData) {
	if(jsonData.is_array()) {
		if(!jsonData.empty()){
			for(const auto& element : jsonData) {
				std::string name = element.value("name", "");
				std::string particle = element.value("particle", "");
				int oType = element.value("type", 0);
				int sort = element.value("sort", 0);

				if(!name.empty() && F::ParticleMgr.FindParticleSystem(particle.c_str())) {
					// spdlog::debug("[InGameMenu]parseOption: name[{}] particle[{}] oType[{}] sort[{}]", name, particle, oType, sort);
					G::Particle.menuOptionInsert(name, particle, oType, sort);
				}
				if(oType == 4) {
					bool allDone = true;
						
					for(int i = 0; i< 10; i++) {
						std::string tmpStr = particle + "_" + std::to_string(i);
						if(!F::ParticleMgr.FindParticleSystem(tmpStr.c_str())) {
							allDone = false;
							break;
						}
					}
					if(allDone) {
						
						G::Particle.menuOptionInsert(name, particle, oType, sort);
						// spdlog::debug("[InGameMenu]parseOption: name[{}] particle[{}] oType[{}] sort[{}]", name, particle, oType, sort);
					}
				}
			}
		}
	}
}



void InGameMenu::InitParticleMenuOptions() {
	//muzzle
	// "无" option always first: erases the config entry for current weapon to restore game default
	AddOptionToMenu("muzzle", "无", [](){
		if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if (pWeapon) {
					int weaponClassId = pWeapon->GetClientClass()->m_ClassID;
					if(G::Util.isTracerChangerSupport(weaponClassId)) {
						int weaponID = pWeapon->GetWeaponID();
						if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
							weaponID = NECOLA_WEAPON_PISTOL_DUAL;
						}
						G::Particle.optionResetMuzzle(weaponID, "");
						F::ParticleMgr.SaveConfig();
					}
				}
			}
		}
	});

	std::vector<MenuOptionConfig> muzzleConfigOption =  G::Particle.getMenuOptionByTypeSorted(2);
	for (const auto& option : muzzleConfigOption) {
		AddOptionToMenu("muzzle", option.name, [option](){
			if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame())  {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if (pLocal && !pLocal->deadflag()) {
					C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					int weaponClassId = pWeapon->GetClientClass()->m_ClassID;

					if(G::Util.isTracerChangerSupport(weaponClassId)) {
						int weaponID = pWeapon->GetWeaponID();
						if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
							weaponID = NECOLA_WEAPON_PISTOL_DUAL;
						}
						G::Particle.optionResetMuzzle(weaponID, option.particle);
						F::ParticleMgr.SaveConfig();
					}
				}
			}
		});
        
    }

    // tracer: "仅对自己生效" switch first, then "无" option, then config options
	AddSwitchToMenu("tracer", "仅对自己生效", G::Vars.tracerOnlySelf, [](bool enabled) {
		G::Vars.tracerOnlySelf = enabled;
		nlohmann::json doc = NecolaConfig::LoadConfig();
		doc["WeaponParticle"]["TracerOnlySelf"] = G::Vars.tracerOnlySelf;
		NecolaConfig::SaveConfig(doc);
	});
	// "无" option: erases the config entry for current weapon to restore game default
	AddOptionToMenu("tracer", "无", [](){
		if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if (pWeapon) {
					int weaponClassId = pWeapon->GetClientClass()->m_ClassID;
					if(G::Util.isTracerChangerSupport(weaponClassId)) {
						int weaponID = pWeapon->GetWeaponID();
						if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
							weaponID = NECOLA_WEAPON_PISTOL_DUAL;
						}
						G::Particle.optionResetTracer(weaponID, "");
						F::ParticleMgr.SaveConfig();
					}
				}
			}
		}
	});

    std::vector<MenuOptionConfig> tracerConfigOption =  G::Particle.getMenuOptionByTypeSorted(1);
	for (const auto& option : tracerConfigOption) {
		AddOptionToMenu("tracer", option.name, [option](){
			if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame())  {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if (pLocal && !pLocal->deadflag()) {
					C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					int weaponClassId = pWeapon->GetClientClass()->m_ClassID;

					if(G::Util.isTracerChangerSupport(weaponClassId)) {
						int weaponID = pWeapon->GetWeaponID();
						if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
							weaponID = NECOLA_WEAPON_PISTOL_DUAL;
						}
						G::Particle.optionResetTracer(weaponID, option.particle);
						F::ParticleMgr.SaveConfig();
					}
				}
			}
		});
        
    }

    std::vector<MenuOptionConfig> sceneConfigOption =  G::Particle.getMenuOptionByTypeSorted(3);
	for (const auto& option : sceneConfigOption) {
		AddOptionToMenu("scene", option.name, [option](){
			std::string& currentScene = F::ParticleMgr.getCurrentScene();
			if(!currentScene.empty()) {
				std::string combined = "ncl_particle_stop " + currentScene;
				I::EngineClient->ClientCmd(combined.c_str());
			}
			std::string combinedS = "ncl_particle_start " + option.particle;
			F::ParticleMgr.setCurrentScene(option.particle.c_str());
			I::EngineClient->ClientCmd(combinedS.c_str());
		});
        
    }

}

void InGameMenu::InitConfigSwitches() {
	{
		auto rootMenu = FindMenuById("root");
		if (rootMenu) {
			rootMenu->setTitle("主菜单");
		}
	}

	// The menu tree is constructed before configuration/catalog initialization.
	// Rebuild the complete add-on page now so its switch, status and catalog all
	// describe the initialized runtime rather than static-construction defaults.
	RebuildViewModelAddonCatalogMenu();

	PrependSwitchToMenu("seq", "忽略单喷开火/推击的多动作", G::Vars.ignoreShotgunSequence, [](bool enabled) {
		G::Vars.ignoreShotgunSequence = enabled;
		nlohmann::json doc = NecolaConfig::LoadConfig();
		doc["SequenceModify"]["IgnoreShotgunSequence"] = enabled;
		NecolaConfig::SaveConfig(doc);
	});
	PrependSwitchToMenu("seq", "服务器多动作序列修正", G::Vars.animSequenceModify, [](bool enabled) {
		G::Vars.animSequenceModify = enabled;
		nlohmann::json doc = NecolaConfig::LoadConfig();
		doc["SequenceModify"]["AnimSequenceModify"] = enabled;
		NecolaConfig::SaveConfig(doc);
	});

	// Sync seq weapon enable submenu label and per-weapon switch states
	{
		auto seqModeLabel = [](int mode) -> std::string {
			switch (mode) {
				case 0:  return "全局关";
				case 1:  return "全局开";
				case 2:  return "自定义";
				default: return "全局开";
			}
		};
		auto seqMenu = FindMenuById("seq");
		if (seqMenu) {
			seqMenu->updateSubMenuItemName("seq_weapon_enable",
				"武器独立开关设置 [" + seqModeLabel(G::Vars.sequenceModifyMode) + "]");
		}
		auto seqWeaponMenu = FindMenuById("seq_weapon_enable");
		if (seqWeaponMenu) {
			seqWeaponMenu->setSwitchStateByName("手枪",       G::Vars.seqModifyEnablePistol);
			seqWeaponMenu->setSwitchStateByName("双持手枪",   G::Vars.seqModifyEnablePistolDual);
			seqWeaponMenu->setSwitchStateByName("马格南",     G::Vars.seqModifyEnableDeagle);

			seqWeaponMenu->setSwitchStateByName("UZI",        G::Vars.seqModifyEnableUzi);
			seqWeaponMenu->setSwitchStateByName("MAC10",      G::Vars.seqModifyEnableMac10);
			seqWeaponMenu->setSwitchStateByName("MP5",        G::Vars.seqModifyEnableMP5);
			seqWeaponMenu->setSwitchStateByName("木喷",       G::Vars.seqModifyEnablePumpShotgun);
			seqWeaponMenu->setSwitchStateByName("一代连喷",   G::Vars.seqModifyEnableAutoShotgun);
			seqWeaponMenu->setSwitchStateByName("铁喷",       G::Vars.seqModifyEnableChromeShotgun);
			seqWeaponMenu->setSwitchStateByName("二代连喷",   G::Vars.seqModifyEnableSpas);
			seqWeaponMenu->setSwitchStateByName("M16",        G::Vars.seqModifyEnableM16A1);
			seqWeaponMenu->setSwitchStateByName("SCAR",       G::Vars.seqModifyEnableScar);
			seqWeaponMenu->setSwitchStateByName("AK47",       G::Vars.seqModifyEnableAK47);
			seqWeaponMenu->setSwitchStateByName("SG552",      G::Vars.seqModifyEnableSSG552);
			seqWeaponMenu->setSwitchStateByName("M60",        G::Vars.seqModifyEnableM60);
			seqWeaponMenu->setSwitchStateByName("一代连狙",   G::Vars.seqModifyEnableHuntingRifle);
			seqWeaponMenu->setSwitchStateByName("二代连狙",   G::Vars.seqModifyEnableMilitarySniper);
			seqWeaponMenu->setSwitchStateByName("AWP",        G::Vars.seqModifyEnableAWP);
			seqWeaponMenu->setSwitchStateByName("SCOUT",      G::Vars.seqModifyEnableScout);
			seqWeaponMenu->setSwitchStateByName("榴弹发射器", G::Vars.seqModifyEnableGrenadeLauncher);
			seqWeaponMenu->setSwitchStateByName("球棒",       G::Vars.seqModifyEnableMeleeBat);
			seqWeaponMenu->setSwitchStateByName("板球棒",     G::Vars.seqModifyEnableMeleeCricketbat);
			seqWeaponMenu->setSwitchStateByName("撬棍",       G::Vars.seqModifyEnableMeleeCrowbar);
			seqWeaponMenu->setSwitchStateByName("吉他",       G::Vars.seqModifyEnableMeleeGuitar);
			seqWeaponMenu->setSwitchStateByName("消防斧",     G::Vars.seqModifyEnableMeleeFireaxe);
			seqWeaponMenu->setSwitchStateByName("平底锅",     G::Vars.seqModifyEnableMeleePan);
			seqWeaponMenu->setSwitchStateByName("高尔夫球杆", G::Vars.seqModifyEnableMeleeGolfclub);
			seqWeaponMenu->setSwitchStateByName("武士刀",     G::Vars.seqModifyEnableMeleeKatana);
			seqWeaponMenu->setSwitchStateByName("匕首",       G::Vars.seqModifyEnableMeleeKnife);
			seqWeaponMenu->setSwitchStateByName("大砍刀",     G::Vars.seqModifyEnableMeleeMachete);
			seqWeaponMenu->setSwitchStateByName("干草叉",     G::Vars.seqModifyEnableMeleePitchfork);
			seqWeaponMenu->setSwitchStateByName("警盾",       G::Vars.seqModifyEnableMeleeShield);
			seqWeaponMenu->setSwitchStateByName("铲子",       G::Vars.seqModifyEnableMeleeShovel);
			seqWeaponMenu->setSwitchStateByName("警棍",       G::Vars.seqModifyEnableMeleeTonfa);
			seqWeaponMenu->setSwitchStateByName("急救包",     G::Vars.seqModifyEnableFirstaidKit);
			seqWeaponMenu->setSwitchStateByName("除颤器",     G::Vars.seqModifyEnableDefibrillator);
			seqWeaponMenu->setSwitchStateByName("燃烧弹药包", G::Vars.seqModifyEnableUpgradepackIncendiary);
			seqWeaponMenu->setSwitchStateByName("爆炸弹药包", G::Vars.seqModifyEnableUpgradepackExplosive);
			seqWeaponMenu->setSwitchStateByName("燃烧瓶",     G::Vars.seqModifyEnableMolotov);
			seqWeaponMenu->setSwitchStateByName("土制炸弹",   G::Vars.seqModifyEnablePipebomb);
			seqWeaponMenu->setSwitchStateByName("呕吐罐",     G::Vars.seqModifyEnableVomitjar);
			seqWeaponMenu->setSwitchStateByName("止痛药",     G::Vars.seqModifyEnablePainpills);
			seqWeaponMenu->setSwitchStateByName("肾上腺素",   G::Vars.seqModifyEnableAdrenaline);
		}
	}
	AddSwitchToMenu("inspect", "启用主动检视", G::Vars.openInspect, [](bool enabled) {
		G::Vars.openInspect = enabled;
		F::Inspect.SaveConfig();
	});

	AddSwitchToMenu("inspect", "忽略弹药数量", G::Vars.inspectIgnoreAmmo, [](bool enabled) {
		G::Vars.inspectIgnoreAmmo = enabled;
		F::Inspect.SaveConfig();
	});

	// 击杀计数类型子菜单
	auto killCountMenu = FindMenuById("kill_count");
	if (killCountMenu) {
		// 选项1：单章节
		killCountMenu->addOption("单章节", [this]() {
			F::KSCounter.killCountMode = KS_MODE_CHAPTER;
			G::Vars.killCountMode = KS_MODE_CHAPTER;
			F::KSCounter.SaveConfig();
			auto kcm = FindMenuById("kill_count");
			if (kcm) kcm->setTitle("击杀计数类型 (单章节)");
			auto root = FindMenuById("root");
			if (root) root->updateSubMenuItemName("kill_count", "击杀计数类型 (单章节)");
		});
		// 选项2：单次游戏
		killCountMenu->addOption("单次游戏", [this]() {
			F::KSCounter.killCountMode = KS_MODE_GAME;
			G::Vars.killCountMode = KS_MODE_GAME;
			F::KSCounter.SaveConfig();
			auto kcm = FindMenuById("kill_count");
			if (kcm) kcm->setTitle("击杀计数类型 (单次游戏)");
			auto root = FindMenuById("root");
			if (root) root->updateSubMenuItemName("kill_count", "击杀计数类型 (单次游戏)");
		});
		// 选项3：持久化存储
		killCountMenu->addOption("持久化存储", [this]() {
			F::KSCounter.killCountMode = KS_MODE_PERSISTENT;
			G::Vars.killCountMode = KS_MODE_PERSISTENT;
			F::KSCounter.SaveConfig();
			auto kcm = FindMenuById("kill_count");
			if (kcm) kcm->setTitle("击杀计数类型 (持久化存储)");
			auto root = FindMenuById("root");
			if (root) root->updateSubMenuItemName("kill_count", "击杀计数类型 (持久化存储)");
		});

		// Set initial title based on current mode
		const char* modeLabel = "单次游戏";
		if (G::Vars.killCountMode == KS_MODE_CHAPTER) modeLabel = "单章节";
		else if (G::Vars.killCountMode == KS_MODE_PERSISTENT) modeLabel = "持久化存储";
		killCountMenu->setTitle(std::string("击杀计数类型 (") + modeLabel + ")");
		auto root = FindMenuById("root");
		if (root) root->updateSubMenuItemName("kill_count",
			std::string("击杀计数类型 (") + modeLabel + ")");
	}

	// Sync the scene play-mode label even when the optional particle feature does
	// not rebuild its dynamic menu during level initialization.
	if (auto sceneMenu = FindMenuById("scene")) {
		const char* playMode = G::Vars.sceneParticlePlayMode == 0 ? "默认" : "跳舞";
		sceneMenu->updateOptionNameByPrefix(
			"播放模式", std::string("播放模式【") + playMode + "】");
	}

	// Sync ADS switch states and scope labels from loaded config
	{
		auto adsMenu = FindMenuById("ads");
		if (adsMenu) {
			adsMenu->setSwitchStateByName("启用ADS", G::Vars.enableAdsSupport);
			adsMenu->setSwitchStateByName("空仓换弹动画", G::Vars.adsEmptyReload);
			adsMenu->setSwitchStateByName("ADS切换时禁用开火与换弹", G::Vars.adsDisableFireDuringTransition);
			adsMenu->setSwitchStateByName("禁用鼠标中键ADS切换", G::Vars.adsDisableMiddleMouseToggle);
			adsMenu->setSwitchStateByName("禁用E键MIXED切换", G::Vars.adsDisableUseToggle);
			auto holdModeLabel = [](int mode) -> std::string {
				switch (mode) {
					case 0:  return "全局关";
					case 1:  return "全局开";
					case 2:  return "自定义";
					default: return "全局关";
				}
			};
			adsMenu->updateSubMenuItemName(
				"ads_hold_mode",
				"长按时切换ADS [" + holdModeLabel(G::Vars.adsHoldMode) + "]");

			auto holdWeaponMenu = FindMenuById("ads_hold_weapons");
			if (holdWeaponMenu) {
				holdWeaponMenu->setSwitchStateByName("手枪", G::Vars.adsHoldPistol);
				holdWeaponMenu->setSwitchStateByName("双持手枪", G::Vars.adsHoldPistolDual);
				holdWeaponMenu->setSwitchStateByName("马格南", G::Vars.adsHoldDeagle);
				holdWeaponMenu->setSwitchStateByName("UZI", G::Vars.adsHoldUzi);
				holdWeaponMenu->setSwitchStateByName("MAC10", G::Vars.adsHoldMac10);
				holdWeaponMenu->setSwitchStateByName("MP5", G::Vars.adsHoldMP5);
				holdWeaponMenu->setSwitchStateByName("木喷", G::Vars.adsHoldPumpShotgun);
				holdWeaponMenu->setSwitchStateByName("铁喷", G::Vars.adsHoldChromeShotgun);
				holdWeaponMenu->setSwitchStateByName("一代连喷", G::Vars.adsHoldAutoShotgun);
				holdWeaponMenu->setSwitchStateByName("二代连喷", G::Vars.adsHoldSpas);
				holdWeaponMenu->setSwitchStateByName("M16", G::Vars.adsHoldM16A1);
				holdWeaponMenu->setSwitchStateByName("SCAR", G::Vars.adsHoldScar);
				holdWeaponMenu->setSwitchStateByName("AK47", G::Vars.adsHoldAK47);
				holdWeaponMenu->setSwitchStateByName("SG552", G::Vars.adsHoldSSG552);
				holdWeaponMenu->setSwitchStateByName("一代连狙", G::Vars.adsHoldHuntingRifle);
				holdWeaponMenu->setSwitchStateByName("二代连狙", G::Vars.adsHoldMilitarySniper);
				holdWeaponMenu->setSwitchStateByName("SCOUT", G::Vars.adsHoldScout);
				holdWeaponMenu->setSwitchStateByName("AWP", G::Vars.adsHoldAWP);
				holdWeaponMenu->setSwitchStateByName("M60", G::Vars.adsHoldM60);
				holdWeaponMenu->setSwitchStateByName("榴弹发射器", G::Vars.adsHoldGrenadeLauncher);
			}

			auto weaponAdsMenu = FindMenuById("ads_weapon_enable");
			if (weaponAdsMenu) {
				weaponAdsMenu->setSwitchStateByName("手枪", G::Vars.adsEnablePistol);
				weaponAdsMenu->setSwitchStateByName("双持手枪", G::Vars.adsEnablePistolDual);
				weaponAdsMenu->setSwitchStateByName("马格南", G::Vars.adsEnableDeagle);
				weaponAdsMenu->setSwitchStateByName("UZI", G::Vars.adsEnableUzi);
				weaponAdsMenu->setSwitchStateByName("MAC10", G::Vars.adsEnableMac10);
				weaponAdsMenu->setSwitchStateByName("MP5", G::Vars.adsEnableMP5);
				weaponAdsMenu->setSwitchStateByName("木喷", G::Vars.adsEnablePumpShotgun);
				weaponAdsMenu->setSwitchStateByName("铁喷", G::Vars.adsEnableChromeShotgun);
				weaponAdsMenu->setSwitchStateByName("一代连喷", G::Vars.adsEnableAutoShotgun);
				weaponAdsMenu->setSwitchStateByName("二代连喷", G::Vars.adsEnableSpas);
				weaponAdsMenu->setSwitchStateByName("M16", G::Vars.adsEnableM16A1);
				weaponAdsMenu->setSwitchStateByName("SCAR", G::Vars.adsEnableScar);
				weaponAdsMenu->setSwitchStateByName("AK47", G::Vars.adsEnableAK47);
				weaponAdsMenu->setSwitchStateByName("SG552", G::Vars.adsEnableSSG552);
				weaponAdsMenu->setSwitchStateByName("一代连狙", G::Vars.adsEnableHuntingRifle);
				weaponAdsMenu->setSwitchStateByName("二代连狙", G::Vars.adsEnableMilitarySniper);
				weaponAdsMenu->setSwitchStateByName("SCOUT", G::Vars.adsEnableScout);
				weaponAdsMenu->setSwitchStateByName("AWP", G::Vars.adsEnableAWP);
				weaponAdsMenu->setSwitchStateByName("M60", G::Vars.adsEnableM60);
				weaponAdsMenu->setSwitchStateByName("榴弹发射器", G::Vars.adsEnableGrenadeLauncher);
				weaponAdsMenu->setSwitchStateByName("近战武器", G::Vars.adsEnableMelee);
			}

			auto preserveModeLabel = [](int mode) -> std::string {
				switch (mode) {
					case 0:  return "全局关";
					case 1:  return "全局开";
					case 2:  return "自定义";
					default: return "全局关";
				}
			};
			adsMenu->updateSubMenuItemName(
				"ads_preserve_switch",
				"切换时保留ADS状态 [" + preserveModeLabel(G::Vars.adsPreserveSwitchMode) + "]");

			auto preserveMenu = FindMenuById("ads_preserve_switch");
			if (preserveMenu) {
				preserveMenu->setSwitchStateByName("手枪", G::Vars.adsPreserveSwitchPistol);
				preserveMenu->setSwitchStateByName("双持手枪", G::Vars.adsPreserveSwitchPistolDual);
				preserveMenu->setSwitchStateByName("马格南", G::Vars.adsPreserveSwitchDeagle);
				preserveMenu->setSwitchStateByName("UZI", G::Vars.adsPreserveSwitchUzi);
				preserveMenu->setSwitchStateByName("MAC10", G::Vars.adsPreserveSwitchMac10);
				preserveMenu->setSwitchStateByName("MP5", G::Vars.adsPreserveSwitchMP5);
				preserveMenu->setSwitchStateByName("木喷", G::Vars.adsPreserveSwitchPumpShotgun);
				preserveMenu->setSwitchStateByName("铁喷", G::Vars.adsPreserveSwitchChromeShotgun);
				preserveMenu->setSwitchStateByName("一代连喷", G::Vars.adsPreserveSwitchAutoShotgun);
				preserveMenu->setSwitchStateByName("二代连喷", G::Vars.adsPreserveSwitchSpas);
				preserveMenu->setSwitchStateByName("M16", G::Vars.adsPreserveSwitchM16A1);
				preserveMenu->setSwitchStateByName("SCAR", G::Vars.adsPreserveSwitchScar);
				preserveMenu->setSwitchStateByName("AK47", G::Vars.adsPreserveSwitchAK47);
				preserveMenu->setSwitchStateByName("SG552", G::Vars.adsPreserveSwitchSSG552);
				preserveMenu->setSwitchStateByName("一代连狙", G::Vars.adsPreserveSwitchHuntingRifle);
				preserveMenu->setSwitchStateByName("二代连狙", G::Vars.adsPreserveSwitchMilitarySniper);
				preserveMenu->setSwitchStateByName("SCOUT", G::Vars.adsPreserveSwitchScout);
				preserveMenu->setSwitchStateByName("AWP", G::Vars.adsPreserveSwitchAWP);
				preserveMenu->setSwitchStateByName("M60", G::Vars.adsPreserveSwitchM60);
				preserveMenu->setSwitchStateByName("榴弹发射器", G::Vars.adsPreserveSwitchGrenadeLauncher);
				preserveMenu->setSwitchStateByName("球棒", G::Vars.adsPreserveSwitchMeleeBat);
				preserveMenu->setSwitchStateByName("板球棒", G::Vars.adsPreserveSwitchMeleeCricketbat);
				preserveMenu->setSwitchStateByName("撬棍", G::Vars.adsPreserveSwitchMeleeCrowbar);
				preserveMenu->setSwitchStateByName("吉他", G::Vars.adsPreserveSwitchMeleeGuitar);
				preserveMenu->setSwitchStateByName("消防斧", G::Vars.adsPreserveSwitchMeleeFireaxe);
				preserveMenu->setSwitchStateByName("平底锅", G::Vars.adsPreserveSwitchMeleePan);
				preserveMenu->setSwitchStateByName("高尔夫球杆", G::Vars.adsPreserveSwitchMeleeGolfclub);
				preserveMenu->setSwitchStateByName("武士刀", G::Vars.adsPreserveSwitchMeleeKatana);
				preserveMenu->setSwitchStateByName("匕首", G::Vars.adsPreserveSwitchMeleeKnife);
				preserveMenu->setSwitchStateByName("大砍刀", G::Vars.adsPreserveSwitchMeleeMachete);
				preserveMenu->setSwitchStateByName("干草叉", G::Vars.adsPreserveSwitchMeleePitchfork);
				preserveMenu->setSwitchStateByName("警盾", G::Vars.adsPreserveSwitchMeleeShield);
				preserveMenu->setSwitchStateByName("铲子", G::Vars.adsPreserveSwitchMeleeShovel);
				preserveMenu->setSwitchStateByName("警棍", G::Vars.adsPreserveSwitchMeleeTonfa);
			}

			auto scopeEnhancementMenu = FindMenuById("ads_scope_enhancement");
			if (scopeEnhancementMenu) {
				scopeEnhancementMenu->setSwitchStateByName(
					"功能开关", G::Vars.adsScopeRenderTarget);
				scopeEnhancementMenu->setSwitchStateByName(
					"全局保存缩放倍率", G::Vars.adsScopeSaveZoom);
				scopeEnhancementMenu->setSwitchStateByName(
					"使用滚轮缩放", G::Vars.adsScopeWheelZoom);
			}

			// Sync crosshair hide submenu label
			auto crosshairModeLabel = [](int mode) -> std::string {
				switch (mode) {
					case 0:  return "关";
					case 1:  return "开";
					case 2:  return "自定义";
					default: return "关";
				}
			};
			adsMenu->updateSubMenuItemName("ads_crosshair", "ADS状态隐藏准星 [" + crosshairModeLabel(G::Vars.adsHideCrosshairMode) + "]");

			// Sync per-weapon crosshair toggles
			auto crosshairMenu = FindMenuById("ads_crosshair");
			if (crosshairMenu) {
				crosshairMenu->setSwitchStateByName("手枪", G::Vars.adsHideCrosshairPistol);
				crosshairMenu->setSwitchStateByName("双持手枪", G::Vars.adsHideCrosshairPistolDual);
				crosshairMenu->setSwitchStateByName("UZI", G::Vars.adsHideCrosshairUzi);
				crosshairMenu->setSwitchStateByName("木喷", G::Vars.adsHideCrosshairPumpShotgun);
				crosshairMenu->setSwitchStateByName("一代连喷", G::Vars.adsHideCrosshairAutoShotgun);
				crosshairMenu->setSwitchStateByName("M16", G::Vars.adsHideCrosshairM16A1);
				crosshairMenu->setSwitchStateByName("一代连狙", G::Vars.adsHideCrosshairHuntingRifle);
				crosshairMenu->setSwitchStateByName("MAC10", G::Vars.adsHideCrosshairMac10);
				crosshairMenu->setSwitchStateByName("铁喷", G::Vars.adsHideCrosshairChromeShotgun);
				crosshairMenu->setSwitchStateByName("SCAR", G::Vars.adsHideCrosshairScar);
				crosshairMenu->setSwitchStateByName("二代连狙", G::Vars.adsHideCrosshairMilitarySniper);
				crosshairMenu->setSwitchStateByName("二代连喷", G::Vars.adsHideCrosshairSpas);
				crosshairMenu->setSwitchStateByName("榴弹发射器", G::Vars.adsHideCrosshairGrenadeLauncher);
				crosshairMenu->setSwitchStateByName("AK47", G::Vars.adsHideCrosshairAK47);
				crosshairMenu->setSwitchStateByName("马格南", G::Vars.adsHideCrosshairDeagle);
				crosshairMenu->setSwitchStateByName("MP5", G::Vars.adsHideCrosshairMP5);
				crosshairMenu->setSwitchStateByName("SG552", G::Vars.adsHideCrosshairSSG552);
				crosshairMenu->setSwitchStateByName("AWP", G::Vars.adsHideCrosshairAWP);
				crosshairMenu->setSwitchStateByName("SCOUT", G::Vars.adsHideCrosshairScout);
				crosshairMenu->setSwitchStateByName("M60", G::Vars.adsHideCrosshairM60);
			}

			auto scopeLabel = [](int mode) -> std::string {
				switch (mode) {
					case 0:  return "关闭";
					case 1:  return "仅ADS";
					case 2:  return "混合";
					default: return "关闭";
				}
			};
			// Scope submenus are children of ads_scope_weapons, not ads directly
			auto scopeWeaponMenu = FindMenuById("ads_scope_weapons");
			if (scopeWeaponMenu) {
				scopeWeaponMenu->updateSubMenuItemName("ads_ssg552", "SG552 ADS设置 [" + scopeLabel(G::Vars.adsScopeSSG552) + "]");
				scopeWeaponMenu->updateSubMenuItemName("ads_hunting_rifle", "一代连狙ADS设置 [" + scopeLabel(G::Vars.adsScopeHuntingRifle) + "]");
				scopeWeaponMenu->updateSubMenuItemName("ads_military_sniper", "二代连狙ADS设置 [" + scopeLabel(G::Vars.adsScopeMilitarySniper) + "]");
				scopeWeaponMenu->updateSubMenuItemName("ads_scout", "SCOUT ADS设置 [" + scopeLabel(G::Vars.adsScopeScout) + "]");
				scopeWeaponMenu->updateSubMenuItemName("ads_awp", "AWP ADS设置 [" + scopeLabel(G::Vars.adsScopeAWP) + "]");
			}
			if (auto scopeMenu = FindMenuById("ads_ssg552")) {
				scopeMenu->setTitle("SG552 ADS设置 (" + scopeLabel(G::Vars.adsScopeSSG552) + ")");
			}
			if (auto scopeMenu = FindMenuById("ads_hunting_rifle")) {
				scopeMenu->setTitle("一代连狙ADS设置 (" + scopeLabel(G::Vars.adsScopeHuntingRifle) + ")");
			}
			if (auto scopeMenu = FindMenuById("ads_military_sniper")) {
				scopeMenu->setTitle("二代连狙ADS设置 (" + scopeLabel(G::Vars.adsScopeMilitarySniper) + ")");
			}
			if (auto scopeMenu = FindMenuById("ads_scout")) {
				scopeMenu->setTitle("SCOUT ADS设置 (" + scopeLabel(G::Vars.adsScopeScout) + ")");
			}
			if (auto scopeMenu = FindMenuById("ads_awp")) {
				scopeMenu->setTitle("AWP ADS设置 (" + scopeLabel(G::Vars.adsScopeAWP) + ")");
			}
		}
	}

	// Sync Polymorphism coexist menu state from loaded config
	{
		std::string pmLabel = "模式 [" + GetPolyModeLabel(G::Vars.modelPolymorphismMode) + "]";
		auto coexistMenu = FindMenuById("poly_coexist");
		if (coexistMenu) {
			coexistMenu->setSwitchStateByName("*不替换W模", G::Vars.modelPolymorphismNoWorldModelReplace);
			coexistMenu->setSwitchStateByName("*停用默认MOD", G::Vars.modelPolymorphismNoDefaultVModel);
			coexistMenu->updateSubMenuItemName("polymode", pmLabel);
		}
		auto polyModeMenu = FindMenuById("polymode");
		if (polyModeMenu) {
			polyModeMenu->setTitle(pmLabel);
		}
	}
}
