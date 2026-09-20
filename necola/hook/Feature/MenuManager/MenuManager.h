#pragma once
#include "../../../sdk/SDK.h"
#include "../../Vars.h"
#include <vector>
#include <string>
#include <functional>
#include <memory>
#include <stack>
#include <cmath>

#include <spdlog/spdlog.h>


#include "../WeaponParticleModify/EngineParticleManager.h"
#include "../AdsSupport/AdsSupport.h"
#include "../AdsSupport/EmptyReloadController.h"
#include "../AdsSupport/AdsScopeRenderTarget.h"
#include "../ModPolymorphism/ModPolymorphism.h"
#include "../ViewModelAddon/ViewModelAddonCatalog.h"
#include "../ViewModelAddon/ViewModelAddonEditor.h"
#include "../ViewModelAddon/ViewModelAddonManager.h"
#include "../../../sdk/utils/FeatureConfigManager.h"


using json = nlohmann::json;

const int MENU_WIDTH = 480;
const int MENU_HEIGHT = 340;      
const int LINE_HEIGHT = 30;
const int TOTAL_LINES = 11;
const int TITLE_LINE = 0;
const int OPTION_START_LINE = 1;  
const int OPTION_END_LINE = 7;   
const int NAV_START_LINE = 8;     
const int MAX_OPTIONS_PER_PAGE = 7; 

// 颜色常量
const Color C_COLOR_BACKGROUND = {30, 30, 30, 230};    // 黑灰色半透明
const Color C_COLOR_BORDER = {200, 200, 200, 150};     // 灰白半透明
const Color C_COLOR_TEXT = {255, 255, 255, 255};       // 白色
const Color C_COLOR_TEXT_DISABLED = {150, 150, 150, 200}; // 灰色（禁用）
const Color C_COLOR_SWITCH_ON = {50, 255, 50, 255};    // 绿色（开关开)
const Color C_COLOR_SWITCH_OFF = {255, 50, 50, 255};   // 红色（开关关)
const Color C_COLOR_SUBMENU = {100, 200, 255, 255};    // 蓝色（子菜单)
const Color C_COLOR_NAV_ENABLED = {200, 200, 100, 255}; // 黄色（导航可用）
const Color C_COLOR_NAV_DISABLED = {100, 100, 100, 150}; // 灰色（导航禁用）
const Color C_COLOR_RETURN = {255, 150, 150, 255};     // 浅红色（返回)
const Color C_COLOR_LINE = {100, 100, 100, 200};       // 分割线顔色
const Color C_COLOR_LINE_NAV = {80, 80, 80, 200};      // 导航分割线顔色
const Color C_COLOR_FLASH_YELLOW = {255, 255, 0, 255}; // 闪烁黄色
const Color C_COLOR_FLASH_GREEN = {0, 255, 0, 255};    // 闪烁绿色


enum MenuItemType {
	ITEM_NORMAL,    // 普通选项
	ITEM_SWITCH,    // 开关选项
	ITEM_SUBMENU    // 子菜单选项
};


struct MenuItem {
	std::string name;
	MenuItemType type;
	std::function<void()> action;          // 普通项和子菜单项的回调
	std::function<void(bool)> toggleAction;// 开关项的回调
	std::shared_ptr<class MenuNode> subMenu; // 子菜单指令
	bool switchState;                      // 开关状态
	bool enabled;                          // 是否启用
	
	// 构造普通选项
	MenuItem(const std::string& n, std::function<void()> act = nullptr, bool en = true)
		: name(n), type(ITEM_NORMAL), action(act), subMenu(nullptr), switchState(false), enabled(en) {}
	
	// 构造开关选项
	MenuItem(const std::string& n, bool initialState, std::function<void(bool)> toggleFunc, bool en = true)
		: name(n), type(ITEM_SWITCH), toggleAction(toggleFunc), subMenu(nullptr), 
		  switchState(initialState), enabled(en) {}
	
	// 构造子菜单选项
	MenuItem(const std::string& n, std::shared_ptr<class MenuNode> sub, bool en = true)
		: name(n), type(ITEM_SUBMENU), action(nullptr), subMenu(sub), switchState(false), enabled(en) {}
	
	// 切换开关状态
	void toggle() {
		if (type == ITEM_SWITCH) {
			switchState = !switchState;
			if (toggleAction) {
				toggleAction(switchState);
			}
		}
	}
	
	// 执行动作
	void execute() {
		if (!enabled) return;
		
		switch (type) {
			case ITEM_NORMAL:
			case ITEM_SUBMENU:
				if (action) action();
				break;
			case ITEM_SWITCH:
				toggle();
				break;
		}
	}


};


class MenuNode {
private:
	std::string id;               // 唯一标识
	std::string title;            // 菜单标题
	std::vector<MenuItem> items;  // 菜单项列表
	int currentPage = 0;          // 当前页码
	
public:
	MenuNode(const std::string& nodeId, const std::string& t) 
		: id(nodeId), title(t) {}
	
	const std::string& getId() const { return id; }
	const std::string& getTitle() const { return title; }
	void setTitle(const std::string& t) { title = t; }
	
	// 添加普通选项
	void addOption(const std::string& name, std::function<void()> action = nullptr, bool enabled = true) {
		items.emplace_back(name, action, enabled);
	}
	
	// 添加开关选项
	void addSwitch(const std::string& name, bool initialState,  std::function<void(bool)> toggleFunc = nullptr, bool enabled = true) {
		items.emplace_back(name, initialState, toggleFunc, enabled);
	}

	// 在菜单最前面插入开关选项
	void prependSwitch(const std::string& name, bool initialState, std::function<void(bool)> toggleFunc = nullptr, bool enabled = true) {
		items.insert(items.begin(), MenuItem(name, initialState, toggleFunc, enabled));
	}
	
	// 添加子菜单选项（返回子菜单指针以便继续操作）
	std::shared_ptr<MenuNode> addSubMenu(const std::string& itemName,  const std::string& subMenuId,  const std::string& subMenuTitle) {
		auto subMenu = std::make_shared<MenuNode>(subMenuId, subMenuTitle);
		items.emplace_back(itemName, subMenu);
		return subMenu;
	}
	
	// 获取菜单项总数
	int getItemCount() const { return items.size(); }
	
	// 获取当前页的菜单
	std::vector<MenuItem> getCurrentPageItems() const {
		std::vector<MenuItem> pageItems;
		int startIdx = currentPage * MAX_OPTIONS_PER_PAGE;
		int endIdx = std::min(startIdx + MAX_OPTIONS_PER_PAGE, (int)items.size());
		
		for (int i = startIdx; i < endIdx; i++) {
			pageItems.push_back(items[i]);
		}
		
		return pageItems;
	}
	
	// 获取当前页的菜单项数
	int getCurrentPageItemCount() const {
		int startIdx = currentPage * MAX_OPTIONS_PER_PAGE;
		return std::min(MAX_OPTIONS_PER_PAGE, (int)items.size() - startIdx);
	}
	
	// 获取总页
	int getTotalPages() const {
		if (items.empty()) return 1;
		return (items.size() + MAX_OPTIONS_PER_PAGE - 1) / MAX_OPTIONS_PER_PAGE;
	}
	
	// 获取当前页码
	int getCurrentPage() const { return currentPage; }
	
	// 翻页操作
	void previousPage() { if (currentPage > 0) currentPage--; }
	void nextPage() { 
		int totalPages = getTotalPages();
		if (currentPage < totalPages - 1) currentPage++; 
	}
	
	// 重置到第一页
	void resetToFirstPage() { currentPage = 0; }
	
	// 查找菜单项
	MenuItem* getItem(int index) {
		if (index >= 0 && index < items.size()) {
			return &items[index];
		}
		return nullptr;
	}
	
	// 查找子菜单（通过ID）
	std::shared_ptr<MenuNode> findSubMenu(const std::string& targetId) {
		for (auto& item : items) {
			if (item.type == ITEM_SUBMENU && item.subMenu) {
				if (item.subMenu->getId() == targetId) {
					return item.subMenu;
				}
				// 递归查找
				auto found = item.subMenu->findSubMenu(targetId);
				if (found) return found;
			}
		}
		return nullptr;
	}

	// 更新子菜单项的显示名称（通过子菜单ID）
	bool updateSubMenuItemName(const std::string& subMenuId, const std::string& newName) {
		for (auto& item : items) {
			if (item.type == ITEM_SUBMENU && item.subMenu && item.subMenu->getId() == subMenuId) {
				item.name = newName;
				return true;
			}
		}
		return false;
	}

	// 更新普通选项名称（通过名称前缀匹配）
	bool updateOptionNameByPrefix(const std::string& prefix, const std::string& newName) {
		for (auto& item : items) {
			if (item.type == ITEM_NORMAL && item.name.find(prefix) == 0) {
				item.name = newName;
				return true;
			}
		}
		return false;
	}

	// 设置开关状态（通过名称，不触发回调）
	bool setSwitchStateByName(const std::string& switchName, bool state) {
		for (auto& item : items) {
			if (item.type == ITEM_SWITCH && item.name == switchName) {
				item.switchState = state;
				return true;
			}
		}
		return false;
	}

	void clearAllItems() {
		items.clear();
		currentPage = 0; // 重置到第一页
	}
};


class InGameMenu {
private:
	std::shared_ptr<MenuNode> rootMenu;
	std::stack<std::shared_ptr<MenuNode>> menuStack;
	std::unordered_map<std::string, std::weak_ptr<MenuNode>> menuRegistry;

	HFont inGameMenuFONT;

	bool isVisible = false;
	int menuX = 0;
	int menuY = 0;

	int screenWidth = 1920;
	int screenHeight = 1080;

	// Flash feedback state
	int flashingItemIndex = -1;      // Index of the item currently flashing (-1 means no flash)
	float flashStartTime = 0.0f;     // Time when flash started
	int flashCount = 0;              // Number of flashes completed (0-3, stops at 4)
	bool flashYellow = true;         // true = yellow, false = green
	
	
public:
	InGameMenu() {
		rootMenu = std::make_shared<MenuNode>("root", "Necola");
		registerMenu(rootMenu);
		initializeDefaultMenus();
		menuStack.push(rootMenu);
	}
	

	static std::string GetPolyModeLabel(int mode) {
		switch (mode) {
			case 2: return "章节随机(部分加载)";
			case 3: return "章节随机(全加载)";
			case 1:
			default:
				return "全局随机";
		}
	}

	void SetScreenSize(int width, int height) {
		screenWidth = width;
		screenHeight = height;
		UpdatePosition();
	}

	void Toggle() { 
		isVisible = !isVisible; 
		if (isVisible) {
			UpdatePosition();
			while(menuStack.size() > 1) {
				menuStack.pop();
			}
			// 重置当前菜单到第一页
			if (!menuStack.empty()) {
				menuStack.top()->resetToFirstPage();
			}
		}
	}

	void initializeDefaultMenus() {
		// 主菜单

		// rootMenu->addSwitch("击杀反馈", false, [](bool enabled) { 
		// 	I::EngineClient->ClientCmd("necola_menu");
		// });
		auto seqMenu = rootMenu->addSubMenu("序列修正", "seq", "序列修正");
		auto polyCoexistMenu = rootMenu->addSubMenu("同模共存", "poly_coexist", "同模共存");
		auto tracerMenu = rootMenu->addSubMenu("曳光弹特效", "tracer", "曳光弹特效");
		auto muzzleMenu = rootMenu->addSubMenu("枪口火焰特效", "muzzle", "枪口火焰特效");
		auto sceneMenu = rootMenu->addSubMenu("场景特效", "scene", "场景特效");
		auto killCountMenu = rootMenu->addSubMenu("击杀计数类型", "kill_count", "击杀计数类型");
		auto adsMenu = rootMenu->addSubMenu("ADS功能", "ads", "ADS功能");
		auto inspectMenu = rootMenu->addSubMenu("主动检视", "inspect", "主动检视");
		auto viewModelAddonMenu = rootMenu->addSubMenu(
			"ViewModel挂件", "viewmodel_addons", "ViewModel挂件目录");

		registerMenu(seqMenu);
		registerMenu(tracerMenu);
		registerMenu(muzzleMenu);
		registerMenu(sceneMenu);
		registerMenu(killCountMenu);
		registerMenu(polyCoexistMenu);
		registerMenu(adsMenu);
		registerMenu(inspectMenu);
		registerMenu(viewModelAddonMenu);
		if(viewModelAddonMenu) {
			viewModelAddonMenu->addOption("打开挂件编辑器", [this]() {
				const bool restoreMenu = IsVisible();
				if(restoreMenu) Toggle();
				std::string result;
				if(!F::ViewModelAddonEditorMgr.Open(result)) {
					if(G::Vars.viewModelAddonLog)
						spdlog::warn("[ViewModelAddonEditor] {}", result);
				}
			});
			viewModelAddonMenu->addSwitch("启用ViewModel挂件运行时",
				F::ViewModelAddonMgr.RuntimeEnabled(), [](bool enabled) {
					if(!F::ViewModelAddonMgr.SetRuntimeEnabled(enabled)) {
						if(G::Vars.viewModelAddonLog) {
							spdlog::warn("[ViewModelAddon] Failed to persist runtime switch "
								"to FeatureConfig.json");
						}
					}
				});
		}

		// 序列修正-武器独立开关设置 submenu
		if (seqMenu) {
			auto seqModeLabel = [](int mode) -> std::string {
				switch (mode) {
					case 0:  return "全局关";
					case 1:  return "全局开";
					case 2:  return "自定义";
					default: return "全局开";
				}
			};
			std::string smLabel = "武器独立开关设置 [" + seqModeLabel(G::Vars.sequenceModifyMode) + "]";
			auto seqWeaponMenu = seqMenu->addSubMenu(smLabel, "seq_weapon_enable", "武器独立开关设置");
			registerMenu(seqWeaponMenu);
			if (seqWeaponMenu) {
				// Global mode options
				seqWeaponMenu->addOption("全局开", [this, seqModeLabel]() {
					G::Vars.sequenceModifyMode = 1;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["SequenceModify"]["SeqModifyMode"] = 1;
					NecolaConfig::SaveConfig(doc);
					auto s = FindMenuById("seq");
					if (s) s->updateSubMenuItemName("seq_weapon_enable", "武器独立开关设置 [" + seqModeLabel(1) + "]");
				});
				seqWeaponMenu->addOption("全局关", [this, seqModeLabel]() {
					G::Vars.sequenceModifyMode = 0;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["SequenceModify"]["SeqModifyMode"] = 0;
					NecolaConfig::SaveConfig(doc);
					auto s = FindMenuById("seq");
					if (s) s->updateSubMenuItemName("seq_weapon_enable", "武器独立开关设置 [" + seqModeLabel(0) + "]");
				});
				seqWeaponMenu->addOption("自定义", [this, seqModeLabel]() {
					G::Vars.sequenceModifyMode = 2;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["SequenceModify"]["SeqModifyMode"] = 2;
					NecolaConfig::SaveConfig(doc);
					auto s = FindMenuById("seq");
					if (s) s->updateSubMenuItemName("seq_weapon_enable", "武器独立开关设置 [" + seqModeLabel(2) + "]");
				});
				// Per-weapon toggles (effective only in custom mode)
				struct SeqWeaponEntry {
					const char* name;
					bool* varPtr;
					const char* configKey;
				};
				SeqWeaponEntry seqWeaponEntries[] = {
					{"手枪",             &G::Vars.seqModifyEnablePistol,                 "EnablePistol"},
					{"双持手枪",         &G::Vars.seqModifyEnablePistolDual,             "EnablePistolDual"},
					{"马格南",           &G::Vars.seqModifyEnableDeagle,                 "EnableDeagle"},

					{"UZI",              &G::Vars.seqModifyEnableUzi,                    "EnableUzi"},
					{"MAC10",            &G::Vars.seqModifyEnableMac10,                  "EnableMac10"},
					{"MP5",              &G::Vars.seqModifyEnableMP5,                    "EnableMP5"},
					{"木喷",             &G::Vars.seqModifyEnablePumpShotgun,            "EnablePumpShotgun"},
					{"一代连喷",         &G::Vars.seqModifyEnableAutoShotgun,            "EnableAutoShotgun"},
					{"铁喷",             &G::Vars.seqModifyEnableChromeShotgun,          "EnableChromeShotgun"},
					{"二代连喷",         &G::Vars.seqModifyEnableSpas,                   "EnableSpas"},
					{"M16",              &G::Vars.seqModifyEnableM16A1,                  "EnableM16A1"},
					{"SCAR",             &G::Vars.seqModifyEnableScar,                   "EnableScar"},
					{"AK47",             &G::Vars.seqModifyEnableAK47,                   "EnableAK47"},
					{"SG552",            &G::Vars.seqModifyEnableSSG552,                 "EnableSSG552"},
					{"M60",              &G::Vars.seqModifyEnableM60,                    "EnableM60"},
					{"一代连狙",         &G::Vars.seqModifyEnableHuntingRifle,           "EnableHuntingRifle"},
					{"二代连狙",         &G::Vars.seqModifyEnableMilitarySniper,         "EnableMilitarySniper"},
					{"AWP",              &G::Vars.seqModifyEnableAWP,                    "EnableAWP"},
					{"SCOUT",            &G::Vars.seqModifyEnableScout,                  "EnableScout"},
					{"榴弹发射器",       &G::Vars.seqModifyEnableGrenadeLauncher,        "EnableGrenadeLauncher"},
					{"球棒",             &G::Vars.seqModifyEnableMeleeBat,               "EnableMeleeBat"},
					{"板球棒",           &G::Vars.seqModifyEnableMeleeCricketbat,        "EnableMeleeCricketbat"},
					{"撬棍",             &G::Vars.seqModifyEnableMeleeCrowbar,           "EnableMeleeCrowbar"},
					{"吉他",             &G::Vars.seqModifyEnableMeleeGuitar,            "EnableMeleeGuitar"},
					{"消防斧",           &G::Vars.seqModifyEnableMeleeFireaxe,           "EnableMeleeFireaxe"},
					{"平底锅",           &G::Vars.seqModifyEnableMeleePan,               "EnableMeleePan"},
					{"高尔夫球杆",       &G::Vars.seqModifyEnableMeleeGolfclub,          "EnableMeleeGolfclub"},
					{"武士刀",           &G::Vars.seqModifyEnableMeleeKatana,            "EnableMeleeKatana"},
					{"匕首",             &G::Vars.seqModifyEnableMeleeKnife,             "EnableMeleeKnife"},
					{"大砍刀",           &G::Vars.seqModifyEnableMeleeMachete,           "EnableMeleeMachete"},
					{"干草叉",           &G::Vars.seqModifyEnableMeleePitchfork,         "EnableMeleePitchfork"},
					{"警盾",             &G::Vars.seqModifyEnableMeleeShield,            "EnableMeleeShield"},
					{"铲子",             &G::Vars.seqModifyEnableMeleeShovel,            "EnableMeleeShovel"},
					{"警棍",             &G::Vars.seqModifyEnableMeleeTonfa,             "EnableMeleeTonfa"},
					{"急救包",           &G::Vars.seqModifyEnableFirstaidKit,            "EnableFirstaidKit"},
					{"除颤器",           &G::Vars.seqModifyEnableDefibrillator,          "EnableDefibrillator"},
					{"燃烧弹药包",       &G::Vars.seqModifyEnableUpgradepackIncendiary,  "EnableUpgradepackIncendiary"},
					{"爆炸弹药包",       &G::Vars.seqModifyEnableUpgradepackExplosive,   "EnableUpgradepackExplosive"},
					{"燃烧瓶",           &G::Vars.seqModifyEnableMolotov,               "EnableMolotov"},
					{"土制炸弹",         &G::Vars.seqModifyEnablePipebomb,              "EnablePipebomb"},
					{"呕吐罐",           &G::Vars.seqModifyEnableVomitjar,              "EnableVomitjar"},
					{"止痛药",           &G::Vars.seqModifyEnablePainpills,             "EnablePainpills"},
					{"肾上腺素",         &G::Vars.seqModifyEnableAdrenaline,            "EnableAdrenaline"},
				};
				for (const auto& e : seqWeaponEntries) {
					bool* varPtr = e.varPtr;
					const char* key = e.configKey;
					seqWeaponMenu->addSwitch(e.name, *varPtr, [varPtr, key](bool state) {
						*varPtr = state;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						doc["SequenceModify"][key] = state;
						NecolaConfig::SaveConfig(doc);
					});
				}
			}
		}


		// Polymorphism coexist submenu
		if(polyCoexistMenu) {

			std::string pmInitLabel = "模式 [" + GetPolyModeLabel(G::Vars.modelPolymorphismMode) + "]";
			auto polyModeMenu = polyCoexistMenu->addSubMenu(pmInitLabel, "polymode", "模式");
			registerMenu(polyModeMenu);
			if(polyModeMenu) {
				polyModeMenu->addOption("*全局随机", [this]() {
					G::Vars.modelPolymorphismMode = 1;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["ModelPolymorphism"]["PolyMode"] = 1;
					NecolaConfig::SaveConfig(doc);
					std::string newLabel = "模式 [" + GetPolyModeLabel(1) + "]";
					auto pm = FindMenuById("polymode");
					if (pm) pm->setTitle(newLabel);
					auto coexist = FindMenuById("poly_coexist");
					if (coexist) coexist->updateSubMenuItemName("polymode", newLabel);
				});
				polyModeMenu->addOption("*章节随机(部分加载)", [this]() {
					G::Vars.modelPolymorphismMode = 2;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["ModelPolymorphism"]["PolyMode"] = 2;
					NecolaConfig::SaveConfig(doc);
					std::string newLabel = "模式 [" + GetPolyModeLabel(2) + "]";
					auto pm = FindMenuById("polymode");
					if (pm) pm->setTitle(newLabel);
					auto coexist = FindMenuById("poly_coexist");
					if (coexist) coexist->updateSubMenuItemName("polymode", newLabel);
				});
				polyModeMenu->addOption("*章节随机(全加载)", [this]() {
					G::Vars.modelPolymorphismMode = 3;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["ModelPolymorphism"]["PolyMode"] = 3;
					NecolaConfig::SaveConfig(doc);
					std::string newLabel = "模式 [" + GetPolyModeLabel(3) + "]";
					auto pm = FindMenuById("polymode");
					if (pm) pm->setTitle(newLabel);
					auto coexist = FindMenuById("poly_coexist");
					if (coexist) coexist->updateSubMenuItemName("polymode", newLabel);
				});
			}

			polyCoexistMenu->addSwitch("*不替换W模", G::Vars.modelPolymorphismNoWorldModelReplace, [](bool enabled) {
				G::Vars.modelPolymorphismNoWorldModelReplace = enabled;
				nlohmann::json doc = NecolaConfig::LoadConfig();
				doc["ModelPolymorphism"]["NoWorldModelReplace"] = enabled;
				NecolaConfig::SaveConfig(doc);
			});

			polyCoexistMenu->addSwitch("*停用默认MOD", G::Vars.modelPolymorphismNoDefaultVModel, [](bool enabled) {
				G::Vars.modelPolymorphismNoDefaultVModel = enabled;
				nlohmann::json doc = NecolaConfig::LoadConfig();
				doc["ModelPolymorphism"]["NoDefaultVModel"] = enabled;
				NecolaConfig::SaveConfig(doc);
			});


			polyCoexistMenu->addOption("切换至下一个MOD", []() {
				F::Polymorphism.NextLocalWeaponPoly();
			});
		}

		if (sceneMenu) {
			// registerMenu(sceneMenu);
			
			sceneMenu->addOption("停止播放场景特效", []() {
				std::string& currentScene = F::ParticleMgr.getCurrentScene();
				if(!currentScene.empty()) {
					std::string combined = "ncl_particle_stop " + currentScene;
					I::EngineClient->ClientCmd(combined.c_str());
				}
			});
			// Play mode toggle (persistent)
			{
				auto playModeLabel = [](int mode) -> std::string {
					return mode == 0 ? "默认" : "跳舞";
				};
				std::string label = "播放模式【" + playModeLabel(G::Vars.sceneParticlePlayMode) + "】";
				sceneMenu->addOption(label, [this, playModeLabel]() {
					G::Vars.sceneParticlePlayMode = (G::Vars.sceneParticlePlayMode == 0) ? 1 : 0;
					nlohmann::json doc = NecolaConfig::LoadConfig();
					doc["SceneParticle"]["PlayMode"] = G::Vars.sceneParticlePlayMode;
					NecolaConfig::SaveConfig(doc);
					// Update play mode label in-place
					auto sm = FindMenuById("scene");
					if (sm) {
						std::string newLabel = std::string("播放模式【") + playModeLabel(G::Vars.sceneParticlePlayMode) + "】";
						sm->updateOptionNameByPrefix("播放模式", newLabel);
					}
				});
			}
		}

		if (adsMenu) {
			{
				auto scopeEnhancementMenu = adsMenu->addSubMenu(
					"镜内增强", "ads_scope_enhancement", "镜内增强");
				registerMenu(scopeEnhancementMenu);
				if (scopeEnhancementMenu) {
					scopeEnhancementMenu->addSwitch(
						"功能开关",
						G::Vars.adsScopeRenderTarget,
						[](bool state) {
							G::Vars.adsScopeRenderTarget = state;
							F::AdsScopeRT.OnFeatureEnabledChanged(
								state, F::AdsMgr.IsAdsActive());
							nlohmann::json doc = NecolaConfig::LoadConfig();
							F::AdsMgr.SaveConfig(doc);
							NecolaConfig::SaveConfig(doc);
						});

					scopeEnhancementMenu->addSwitch(
						"全局保存缩放倍率",
						G::Vars.adsScopeSaveZoom,
						[](bool state) {
							F::AdsScopeRT.SetSaveZoom(state);
							nlohmann::json doc = NecolaConfig::LoadConfig();
							F::AdsMgr.SaveConfig(doc);
							NecolaConfig::SaveConfig(doc);
						});

					scopeEnhancementMenu->addSwitch(
						"使用滚轮缩放",
						G::Vars.adsScopeWheelZoom,
						[](bool state) {
							G::Vars.adsScopeWheelZoom = state;
							nlohmann::json doc = NecolaConfig::LoadConfig();
							F::AdsMgr.SaveConfig(doc);
							NecolaConfig::SaveConfig(doc);
						});

					scopeEnhancementMenu->addOption("", nullptr, false);
					scopeEnhancementMenu->addOption("", nullptr, false);

					scopeEnhancementMenu->addOption(
						"放大",
						[]() {
							if (I::EngineClient) {
								I::EngineClient->ClientCmd("necola_ads_scope_zoom_in");
							}
						});

					scopeEnhancementMenu->addOption(
						"缩小",
						[]() {
							if (I::EngineClient) {
								I::EngineClient->ClientCmd("necola_ads_scope_zoom_out");
							}
						});
				}
			}

			adsMenu->addSwitch("启用ADS", G::Vars.enableAdsSupport, [](bool state) {
				G::Vars.enableAdsSupport = state;
				if (state) {
					F::AdsMgr.Init();
				} else {
					// 关闭时强制退出ADS状态
					F::AdsMgr.OnHoldAdsConfigurationChanged();
					F::AdsMgr.ForceExitADS();
				}
				nlohmann::json doc = NecolaConfig::LoadConfig();
				F::AdsMgr.SaveConfig(doc);
				NecolaConfig::SaveConfig(doc);
			});

			adsMenu->addSwitch("空仓换弹动画", G::Vars.adsEmptyReload, [](bool state) {
				G::Vars.adsEmptyReload = state;
				if(!state) F::EmptyReloadMgr.Clear("menu_disabled");
				nlohmann::json doc = NecolaConfig::LoadConfig();
				F::AdsMgr.SaveConfig(doc);
				NecolaConfig::SaveConfig(doc);
			});

			{
				auto holdModeLabel = [](int mode) -> std::string {
					switch (mode) {
						case 0:  return "全局关";
						case 1:  return "全局开";
						case 2:  return "自定义";
						default: return "全局关";
					}
				};

				std::string holdLabel = "长按时切换ADS [" + holdModeLabel(G::Vars.adsHoldMode) + "]";
				auto holdModeMenu = adsMenu->addSubMenu(
					holdLabel, "ads_hold_mode",
					"长按时切换ADS");
				registerMenu(holdModeMenu);
				if (holdModeMenu) {
					auto setHoldMode = [this, holdModeLabel](int mode) {
						G::Vars.adsHoldMode = mode;
						F::AdsMgr.OnHoldAdsConfigurationChanged();
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) {
							a->updateSubMenuItemName(
								"ads_hold_mode",
								"长按时切换ADS [" + holdModeLabel(mode) + "]");
						}
					};
					holdModeMenu->addOption("全局关", [setHoldMode]() { setHoldMode(0); });
					holdModeMenu->addOption("全局开", [setHoldMode]() { setHoldMode(1); });
					holdModeMenu->addOption("自定义", [setHoldMode]() { setHoldMode(2); });

					auto holdWeaponMenu = holdModeMenu->addSubMenu(
						"长按ADS武器设置", "ads_hold_weapons", "长按ADS武器设置");
					registerMenu(holdWeaponMenu);
					if (holdWeaponMenu) {
						struct HoldAdsEntry {
							const char* name;
							int weaponId;
							bool* varPtr;
						};
						HoldAdsEntry entries[] = {
							{"手枪",       NECOLA_WEAPON_PISTOL,           &G::Vars.adsHoldPistol},
							{"双持手枪",   NECOLA_WEAPON_PISTOL_DUAL,      &G::Vars.adsHoldPistolDual},
							{"马格南",     NECOLA_WEAPON_DEAGLE,           &G::Vars.adsHoldDeagle},
							{"UZI",        NECOLA_WEAPON_UZI,              &G::Vars.adsHoldUzi},
							{"MAC10",      NECOLA_WEAPON_MAC10,            &G::Vars.adsHoldMac10},
							{"MP5",        NECOLA_WEAPON_MP5,              &G::Vars.adsHoldMP5},
							{"木喷",       NECOLA_WEAPON_PUMP_SHOTGUN,     &G::Vars.adsHoldPumpShotgun},
							{"铁喷",       NECOLA_WEAPON_CHROME_SHOTGUN,   &G::Vars.adsHoldChromeShotgun},
							{"一代连喷",   NECOLA_WEAPON_AUTO_SHOTGUN,     &G::Vars.adsHoldAutoShotgun},
							{"二代连喷",   NECOLA_WEAPON_SPAS,             &G::Vars.adsHoldSpas},
							{"M16",        NECOLA_WEAPON_M16A1,            &G::Vars.adsHoldM16A1},
							{"SCAR",       NECOLA_WEAPON_SCAR,             &G::Vars.adsHoldScar},
							{"AK47",       NECOLA_WEAPON_AK47,             &G::Vars.adsHoldAK47},
							{"SG552",      NECOLA_WEAPON_SSG552,           &G::Vars.adsHoldSSG552},
							{"一代连狙",   NECOLA_WEAPON_HUNTING_RIFLE,    &G::Vars.adsHoldHuntingRifle},
							{"二代连狙",   NECOLA_WEAPON_MILITARY_SNIPER,  &G::Vars.adsHoldMilitarySniper},
							{"SCOUT",      NECOLA_WEAPON_SCOUT,            &G::Vars.adsHoldScout},
							{"AWP",        NECOLA_WEAPON_AWP,              &G::Vars.adsHoldAWP},
							{"M60",        NECOLA_WEAPON_M60,              &G::Vars.adsHoldM60},
							{"榴弹发射器", NECOLA_WEAPON_GRENADE_LAUNCHER, &G::Vars.adsHoldGrenadeLauncher},
						};
						for (const auto& entry : entries) {
							bool* varPtr = entry.varPtr;
							const int weaponId = entry.weaponId;
							holdWeaponMenu->addSwitch(entry.name, *varPtr, [varPtr, weaponId](bool state) {
								*varPtr = state;
								F::AdsMgr.OnHoldAdsWeaponConfigurationChanged(weaponId);
								nlohmann::json doc = NecolaConfig::LoadConfig();
								F::AdsMgr.SaveConfig(doc);
								NecolaConfig::SaveConfig(doc);
							});
						}
					}
				}
			}

			// ADS切换时禁用开火与换弹 (default ON)
			adsMenu->addSwitch("ADS切换时禁用开火与换弹", G::Vars.adsDisableFireDuringTransition, [](bool state) {
				G::Vars.adsDisableFireDuringTransition = state;
				nlohmann::json doc = NecolaConfig::LoadConfig();
				F::AdsMgr.SaveConfig(doc);
				NecolaConfig::SaveConfig(doc);
			});

			// 禁用鼠标中键ADS切换 (default OFF)
			adsMenu->addSwitch("禁用鼠标中键ADS切换", G::Vars.adsDisableMiddleMouseToggle, [](bool state) {
				G::Vars.adsDisableMiddleMouseToggle = state;
				nlohmann::json doc = NecolaConfig::LoadConfig();
				F::AdsMgr.SaveConfig(doc);
				NecolaConfig::SaveConfig(doc);
			});

			// 禁用+USE MIXED切换 (default OFF)
			adsMenu->addSwitch("禁用E键MIXED切换", G::Vars.adsDisableUseToggle, [](bool state) {
				G::Vars.adsDisableUseToggle = state;
				nlohmann::json doc = NecolaConfig::LoadConfig();
				F::AdsMgr.SaveConfig(doc);
				NecolaConfig::SaveConfig(doc);
			});

			// 武器独立ADS开关设置 submenu
			{
				auto weaponAdsMenu = adsMenu->addSubMenu("武器独立ADS开关设置", "ads_weapon_enable", "武器独立ADS开关设置");
				registerMenu(weaponAdsMenu);
				if (weaponAdsMenu) {
					struct WeaponAdsEntry {
						const char* name;
						bool* varPtr;
					};
					WeaponAdsEntry weaponAdsEntries[] = {
						{"手枪",          &G::Vars.adsEnablePistol},
						{"双持手枪",      &G::Vars.adsEnablePistolDual},
						{"马格南",        &G::Vars.adsEnableDeagle},
						{"UZI",           &G::Vars.adsEnableUzi},
						{"MAC10",         &G::Vars.adsEnableMac10},
						{"MP5",           &G::Vars.adsEnableMP5},
						{"木喷",          &G::Vars.adsEnablePumpShotgun},
						{"铁喷",          &G::Vars.adsEnableChromeShotgun},
						{"一代连喷",      &G::Vars.adsEnableAutoShotgun},
						{"二代连喷",      &G::Vars.adsEnableSpas},
						{"M16",           &G::Vars.adsEnableM16A1},
						{"SCAR",          &G::Vars.adsEnableScar},
						{"AK47",          &G::Vars.adsEnableAK47},
						{"SG552",         &G::Vars.adsEnableSSG552},
						{"一代连狙",      &G::Vars.adsEnableHuntingRifle},
						{"二代连狙",      &G::Vars.adsEnableMilitarySniper},
						{"SCOUT",         &G::Vars.adsEnableScout},
						{"AWP",           &G::Vars.adsEnableAWP},
						{"M60",           &G::Vars.adsEnableM60},
						{"榴弹发射器",    &G::Vars.adsEnableGrenadeLauncher},
						{"近战武器",      &G::Vars.adsEnableMelee},
					};
					for (const auto& e : weaponAdsEntries) {
						bool* varPtr = e.varPtr;
						weaponAdsMenu->addSwitch(e.name, *varPtr, [varPtr](bool state) {
							*varPtr = state;
							nlohmann::json doc = NecolaConfig::LoadConfig();
							F::AdsMgr.SaveConfig(doc);
							NecolaConfig::SaveConfig(doc);
						});
					}
				}
			}

			// 切换时保留ADS状态 submenu (preserve ADS state on weapon switch)
			{
				auto preserveModeLabel = [](int mode) -> std::string {
					switch (mode) {
						case 0:  return "全局关";
						case 1:  return "全局开";
						case 2:  return "自定义";
						default: return "全局关";
					}
				};

				std::string psLabel = "切换时保留ADS状态 [" + preserveModeLabel(G::Vars.adsPreserveSwitchMode) + "]";
				auto preserveMenu = adsMenu->addSubMenu(psLabel, "ads_preserve_switch", "切换时保留ADS状态");
				registerMenu(preserveMenu);
				if (preserveMenu) {
					// Global mode options
					preserveMenu->addOption("全局关", [this, preserveModeLabel]() {
						G::Vars.adsPreserveSwitchMode = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) a->updateSubMenuItemName("ads_preserve_switch", "切换时保留ADS状态 [" + preserveModeLabel(0) + "]");
					});
					preserveMenu->addOption("全局开", [this, preserveModeLabel]() {
						G::Vars.adsPreserveSwitchMode = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) a->updateSubMenuItemName("ads_preserve_switch", "切换时保留ADS状态 [" + preserveModeLabel(1) + "]");
					});
					preserveMenu->addOption("自定义", [this, preserveModeLabel]() {
						G::Vars.adsPreserveSwitchMode = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) a->updateSubMenuItemName("ads_preserve_switch", "切换时保留ADS状态 [" + preserveModeLabel(2) + "]");
					});

					// Per-weapon toggles (only effective in custom mode)
					struct WeaponPreserveEntry {
						const char* name;
						bool* varPtr;
					};
					WeaponPreserveEntry preserveEntries[] = {
						{"手枪",          &G::Vars.adsPreserveSwitchPistol},
						{"双持手枪",      &G::Vars.adsPreserveSwitchPistolDual},
						{"马格南",        &G::Vars.adsPreserveSwitchDeagle},
						{"UZI",           &G::Vars.adsPreserveSwitchUzi},
						{"MAC10",         &G::Vars.adsPreserveSwitchMac10},
						{"MP5",           &G::Vars.adsPreserveSwitchMP5},
						{"木喷",          &G::Vars.adsPreserveSwitchPumpShotgun},
						{"铁喷",          &G::Vars.adsPreserveSwitchChromeShotgun},
						{"一代连喷",      &G::Vars.adsPreserveSwitchAutoShotgun},
						{"二代连喷",      &G::Vars.adsPreserveSwitchSpas},
						{"M16",           &G::Vars.adsPreserveSwitchM16A1},
						{"SCAR",          &G::Vars.adsPreserveSwitchScar},
						{"AK47",          &G::Vars.adsPreserveSwitchAK47},
						{"SG552",         &G::Vars.adsPreserveSwitchSSG552},
						{"一代连狙",      &G::Vars.adsPreserveSwitchHuntingRifle},
						{"二代连狙",      &G::Vars.adsPreserveSwitchMilitarySniper},
						{"SCOUT",         &G::Vars.adsPreserveSwitchScout},
						{"AWP",           &G::Vars.adsPreserveSwitchAWP},
						{"M60",           &G::Vars.adsPreserveSwitchM60},
						{"榴弹发射器",    &G::Vars.adsPreserveSwitchGrenadeLauncher},
						{"球棒",          &G::Vars.adsPreserveSwitchMeleeBat},
						{"板球棒",        &G::Vars.adsPreserveSwitchMeleeCricketbat},
						{"撬棍",          &G::Vars.adsPreserveSwitchMeleeCrowbar},
						{"吉他",          &G::Vars.adsPreserveSwitchMeleeGuitar},
						{"消防斧",        &G::Vars.adsPreserveSwitchMeleeFireaxe},
						{"平底锅",        &G::Vars.adsPreserveSwitchMeleePan},
						{"高尔夫球杆",    &G::Vars.adsPreserveSwitchMeleeGolfclub},
						{"武士刀",        &G::Vars.adsPreserveSwitchMeleeKatana},
						{"匕首",          &G::Vars.adsPreserveSwitchMeleeKnife},
						{"大砍刀",        &G::Vars.adsPreserveSwitchMeleeMachete},
						{"干草叉",        &G::Vars.adsPreserveSwitchMeleePitchfork},
						{"警盾",          &G::Vars.adsPreserveSwitchMeleeShield},
						{"铲子",          &G::Vars.adsPreserveSwitchMeleeShovel},
						{"警棍",          &G::Vars.adsPreserveSwitchMeleeTonfa},
					};
					for (const auto& e : preserveEntries) {
						bool* varPtr = e.varPtr;
						preserveMenu->addSwitch(e.name, *varPtr, [varPtr](bool state) {
							*varPtr = state;
							nlohmann::json doc = NecolaConfig::LoadConfig();
							F::AdsMgr.SaveConfig(doc);
							NecolaConfig::SaveConfig(doc);
						});
					}
				}
			}

			// Per-weapon ADS crosshair hide submenu
			{
				auto crosshairModeLabel = [](int mode) -> std::string {
					switch (mode) {
						case 0:  return "关";
						case 1:  return "开";
						case 2:  return "自定义";
						default: return "关";
					}
				};

				std::string chLabel = "ADS状态隐藏准星 [" + crosshairModeLabel(G::Vars.adsHideCrosshairMode) + "]";
				auto crosshairMenu = adsMenu->addSubMenu(chLabel, "ads_crosshair", "ADS状态隐藏准星");
				registerMenu(crosshairMenu);
				if (crosshairMenu) {
					// Global mode options
					crosshairMenu->addOption("全局关", [this, crosshairModeLabel]() {
						G::Vars.adsHideCrosshairMode = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) a->updateSubMenuItemName("ads_crosshair", "ADS状态隐藏准星 [" + crosshairModeLabel(0) + "]");
					});
					crosshairMenu->addOption("全局开", [this, crosshairModeLabel]() {
						G::Vars.adsHideCrosshairMode = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) a->updateSubMenuItemName("ads_crosshair", "ADS状态隐藏准星 [" + crosshairModeLabel(1) + "]");
					});
					crosshairMenu->addOption("自定义", [this, crosshairModeLabel]() {
						G::Vars.adsHideCrosshairMode = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto a = FindMenuById("ads");
						if (a) a->updateSubMenuItemName("ads_crosshair", "ADS状态隐藏准星 [" + crosshairModeLabel(2) + "]");
					});

					// Per-weapon toggles (only effective in custom mode)
					struct WeaponCrosshairEntry {
						const char* name;
						bool* varPtr;
						const char* configKey;
					};
					WeaponCrosshairEntry weapons[] = {
						{"手枪",          &G::Vars.adsHideCrosshairPistol,         "HideCrosshairPistol"},
						{"双持手枪",      &G::Vars.adsHideCrosshairPistolDual,     "HideCrosshairPistolDual"},
						{"马格南",        &G::Vars.adsHideCrosshairDeagle,         "HideCrosshairDeagle"},
						{"UZI",           &G::Vars.adsHideCrosshairUzi,            "HideCrosshairUzi"},
						{"MAC10",         &G::Vars.adsHideCrosshairMac10,          "HideCrosshairMac10"},
						{"MP5",           &G::Vars.adsHideCrosshairMP5,            "HideCrosshairMP5"},
						{"木喷",          &G::Vars.adsHideCrosshairPumpShotgun,    "HideCrosshairPumpShotgun"},
						{"铁喷",          &G::Vars.adsHideCrosshairChromeShotgun,  "HideCrosshairChromeShotgun"},
						{"一代连喷",      &G::Vars.adsHideCrosshairAutoShotgun,    "HideCrosshairAutoShotgun"},
						{"二代连喷",      &G::Vars.adsHideCrosshairSpas,           "HideCrosshairSpas"},
						{"M16",           &G::Vars.adsHideCrosshairM16A1,          "HideCrosshairM16A1"},
						{"SCAR",          &G::Vars.adsHideCrosshairScar,           "HideCrosshairScar"},
						{"AK47",          &G::Vars.adsHideCrosshairAK47,           "HideCrosshairAK47"},
						{"SG552",         &G::Vars.adsHideCrosshairSSG552,         "HideCrosshairSSG552"},
						{"一代连狙",      &G::Vars.adsHideCrosshairHuntingRifle,   "HideCrosshairHuntingRifle"},
						{"二代连狙",      &G::Vars.adsHideCrosshairMilitarySniper, "HideCrosshairMilitarySniper"},
						{"SCOUT",         &G::Vars.adsHideCrosshairScout,          "HideCrosshairScout"},
						{"AWP",           &G::Vars.adsHideCrosshairAWP,            "HideCrosshairAWP"},
						{"M60",           &G::Vars.adsHideCrosshairM60,            "HideCrosshairM60"},
						{"榴弹发射器",    &G::Vars.adsHideCrosshairGrenadeLauncher, "HideCrosshairGrenadeLauncher"},
					};

					for (const auto& w : weapons) {
						bool* varPtr = w.varPtr;
						crosshairMenu->addSwitch(w.name, *varPtr, [varPtr](bool state) {
							*varPtr = state;
							nlohmann::json doc = NecolaConfig::LoadConfig();
							F::AdsMgr.SaveConfig(doc);
							NecolaConfig::SaveConfig(doc);
						});
					}
				}
			}

			// Per-weapon scope settings (5 weapons × 3 states)
			// Helper: scope mode status label
			auto scopeLabel = [](int mode) -> std::string {
				switch (mode) {
					case 0:  return "关闭";
					case 1:  return "仅ADS";
					case 2:  return "混合";
					default: return "关闭";
				}
			};

			// Per-weapon scope settings submenu
			auto scopeWeaponMenu = adsMenu->addSubMenu("原生开镜武器设置", "ads_scope_weapons", "原生开镜武器设置");
			registerMenu(scopeWeaponMenu);

			if (scopeWeaponMenu) {
			// SG552 (SSG552)
			{
				std::string label = "SG552 ADS设置 [" + scopeLabel(G::Vars.adsScopeSSG552) + "]";
				auto sgMenu = scopeWeaponMenu->addSubMenu(label, "ads_ssg552", "SG552 ADS设置");
				registerMenu(sgMenu);
				if (sgMenu) {
					sgMenu->addOption("关闭", [this, scopeLabel]() {
						G::Vars.adsScopeSSG552 = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_ssg552");
						if (m) m->setTitle("SG552 ADS设置 (关闭)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_ssg552", "SG552 ADS设置 [" + scopeLabel(0) + "]");
					});
					sgMenu->addOption("仅ADS", [this, scopeLabel]() {
						G::Vars.adsScopeSSG552 = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_ssg552");
						if (m) m->setTitle("SG552 ADS设置 (仅ADS)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_ssg552", "SG552 ADS设置 [" + scopeLabel(1) + "]");
					});
					sgMenu->addOption("混合", [this, scopeLabel]() {
						G::Vars.adsScopeSSG552 = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_ssg552");
						if (m) m->setTitle("SG552 ADS设置 (混合)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_ssg552", "SG552 ADS设置 [" + scopeLabel(2) + "]");
					});
				}
			}

			// 一代连狙 (Hunting Rifle)
			{
				std::string label = "一代连狙ADS设置 [" + scopeLabel(G::Vars.adsScopeHuntingRifle) + "]";
				auto hrMenu = scopeWeaponMenu->addSubMenu(label, "ads_hunting_rifle", "一代连狙ADS设置");
				registerMenu(hrMenu);
				if (hrMenu) {
					hrMenu->addOption("关闭", [this, scopeLabel]() {
						G::Vars.adsScopeHuntingRifle = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_hunting_rifle");
						if (m) m->setTitle("一代连狙ADS设置 (关闭)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_hunting_rifle", "一代连狙ADS设置 [" + scopeLabel(0) + "]");
					});
					hrMenu->addOption("仅ADS", [this, scopeLabel]() {
						G::Vars.adsScopeHuntingRifle = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_hunting_rifle");
						if (m) m->setTitle("一代连狙ADS设置 (仅ADS)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_hunting_rifle", "一代连狙ADS设置 [" + scopeLabel(1) + "]");
					});
					hrMenu->addOption("混合", [this, scopeLabel]() {
						G::Vars.adsScopeHuntingRifle = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_hunting_rifle");
						if (m) m->setTitle("一代连狙ADS设置 (混合)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_hunting_rifle", "一代连狙ADS设置 [" + scopeLabel(2) + "]");
					});
				}
			}

			// 二代连狙 (Military Sniper)
			{
				std::string label = "二代连狙ADS设置 [" + scopeLabel(G::Vars.adsScopeMilitarySniper) + "]";
				auto msMenu = scopeWeaponMenu->addSubMenu(label, "ads_military_sniper", "二代连狙ADS设置");
				registerMenu(msMenu);
				if (msMenu) {
					msMenu->addOption("关闭", [this, scopeLabel]() {
						G::Vars.adsScopeMilitarySniper = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_military_sniper");
						if (m) m->setTitle("二代连狙ADS设置 (关闭)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_military_sniper", "二代连狙ADS设置 [" + scopeLabel(0) + "]");
					});
					msMenu->addOption("仅ADS", [this, scopeLabel]() {
						G::Vars.adsScopeMilitarySniper = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_military_sniper");
						if (m) m->setTitle("二代连狙ADS设置 (仅ADS)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_military_sniper", "二代连狙ADS设置 [" + scopeLabel(1) + "]");
					});
					msMenu->addOption("混合", [this, scopeLabel]() {
						G::Vars.adsScopeMilitarySniper = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_military_sniper");
						if (m) m->setTitle("二代连狙ADS设置 (混合)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_military_sniper", "二代连狙ADS设置 [" + scopeLabel(2) + "]");
					});
				}
			}

			// SCOUT
			{
				std::string label = "SCOUT ADS设置 [" + scopeLabel(G::Vars.adsScopeScout) + "]";
				auto scoutMenu = scopeWeaponMenu->addSubMenu(label, "ads_scout", "SCOUT ADS设置");
				registerMenu(scoutMenu);
				if (scoutMenu) {
					scoutMenu->addOption("关闭", [this, scopeLabel]() {
						G::Vars.adsScopeScout = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_scout");
						if (m) m->setTitle("SCOUT ADS设置 (关闭)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_scout", "SCOUT ADS设置 [" + scopeLabel(0) + "]");
					});
					scoutMenu->addOption("仅ADS", [this, scopeLabel]() {
						G::Vars.adsScopeScout = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_scout");
						if (m) m->setTitle("SCOUT ADS设置 (仅ADS)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_scout", "SCOUT ADS设置 [" + scopeLabel(1) + "]");
					});
					scoutMenu->addOption("混合", [this, scopeLabel]() {
						G::Vars.adsScopeScout = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_scout");
						if (m) m->setTitle("SCOUT ADS设置 (混合)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_scout", "SCOUT ADS设置 [" + scopeLabel(2) + "]");
					});
				}
			}

			// AWP
			{
				std::string label = "AWP ADS设置 [" + scopeLabel(G::Vars.adsScopeAWP) + "]";
				auto awpMenu = scopeWeaponMenu->addSubMenu(label, "ads_awp", "AWP ADS设置");
				registerMenu(awpMenu);
				if (awpMenu) {
					awpMenu->addOption("关闭", [this, scopeLabel]() {
						G::Vars.adsScopeAWP = 0;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_awp");
						if (m) m->setTitle("AWP ADS设置 (关闭)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_awp", "AWP ADS设置 [" + scopeLabel(0) + "]");
					});
					awpMenu->addOption("仅ADS", [this, scopeLabel]() {
						G::Vars.adsScopeAWP = 1;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_awp");
						if (m) m->setTitle("AWP ADS设置 (仅ADS)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_awp", "AWP ADS设置 [" + scopeLabel(1) + "]");
					});
					awpMenu->addOption("混合", [this, scopeLabel]() {
						G::Vars.adsScopeAWP = 2;
						nlohmann::json doc = NecolaConfig::LoadConfig();
						F::AdsMgr.SaveConfig(doc);
						NecolaConfig::SaveConfig(doc);
						auto m = FindMenuById("ads_awp");
						if (m) m->setTitle("AWP ADS设置 (混合)");
						auto a = FindMenuById("ads_scope_weapons");
						if (a) a->updateSubMenuItemName("ads_awp", "AWP ADS设置 [" + scopeLabel(2) + "]");
					});
				}
			}
			} // scopeWeaponMenu
		}

		// 设置根菜单


		
		// menuStack.push(mainMenu);
	}



	bool IsVisible() const { return isVisible; }


	std::shared_ptr<MenuNode> FindMenuById(const std::string& menuId) {
		auto it = menuRegistry.find(menuId);
		if (it != menuRegistry.end() && !it->second.expired()) {
			return it->second.lock();
		}
		return nullptr;
	}


	 bool AddOptionToMenu(const std::string& menuId,  const std::string& optionName, std::function<void()> action = nullptr, bool enabled = true) {
		auto menu = FindMenuById(menuId);
		if (!menu) return false;
		
		menu->addOption(optionName, action, enabled);
		return true;
	}

	bool AddSwitchToMenu(const std::string& menuId, const std::string& switchName, bool initialState = false, std::function<void(bool)> toggleFunc = nullptr, bool enabled = true) {
		auto menu = FindMenuById(menuId);
		if (!menu) return false;
		
		menu->addSwitch(switchName, initialState, toggleFunc, enabled);
		return true;
	}

	bool PrependSwitchToMenu(const std::string& menuId, const std::string& switchName, bool initialState = false, std::function<void(bool)> toggleFunc = nullptr, bool enabled = true) {
		auto menu = FindMenuById(menuId);
		if (!menu) return false;

		menu->prependSwitch(switchName, initialState, toggleFunc, enabled);
		return true;
	}

	void InitConfigSwitches();
	void RebuildViewModelAddonCatalogMenu();


	 std::shared_ptr<MenuNode> CreateSubMenu(const std::string& parentMenuId, const std::string& newMenuId, const std::string& newMenuTitle) {
		auto parentMenu = FindMenuById(parentMenuId);
		if (!parentMenu) return nullptr;
		
		auto newMenu = std::make_shared<MenuNode>(newMenuId, newMenuTitle);
		parentMenu->addSubMenu(newMenuTitle, newMenuId, newMenuTitle);
		
		registerMenu(newMenu);
		return newMenu;
	}


	// 5. 向当前打开的菜单添加选项
	bool AddOptionToCurrentMenu(const std::string& optionName, std::function<void()> action = nullptr, bool enabled = true) {
		if (menuStack.empty()) return false;
		
		auto currentMenu = menuStack.top();
		currentMenu->addOption(optionName, action, enabled);
		return true;
	}

	bool AddSwitchToCurrentMenu(const std::string& switchName, bool initialState = false, std::function<void(bool)> toggleFunc = nullptr, bool enabled = true) {
		if (menuStack.empty()) return false;
		
		auto currentMenu = menuStack.top();
		currentMenu->addSwitch(switchName, initialState, toggleFunc, enabled);
		return true;
	}


	bool ClearMenuItems(const std::string& menuId) {
		auto menu = FindMenuById(menuId);
		if (!menu) return false;
		
		menu->clearAllItems();
		return true;
	}

	void clearDefaultMenuOptions(){
		ClearMenuItems("tracer");
		ClearMenuItems("muzzle");
		ClearMenuItems("scene");
		ClearMenuItems("damage");
		rebuildSceneMenuItems();
	}

	void rebuildSceneMenuItems() {
		auto sceneMenu = FindMenuById("scene");
		if (!sceneMenu) return;
		sceneMenu->addOption("停止播放场景特效", []() {
			std::string& currentScene = F::ParticleMgr.getCurrentScene();
			if(!currentScene.empty()) {
				std::string combined = "ncl_particle_stop " + currentScene;
				F::ParticleMgr.setCurrentScene("");
				I::EngineClient->ClientCmd(combined.c_str());
			}
		});
		// Persistent play mode toggle
		auto playModeLabel = [](int mode) -> std::string {
			return mode == 0 ? "默认" : "跳舞";
		};
		std::string label = "播放模式【" + playModeLabel(G::Vars.sceneParticlePlayMode) + "】";
		sceneMenu->addOption(label, [this, playModeLabel]() {
			G::Vars.sceneParticlePlayMode = (G::Vars.sceneParticlePlayMode == 0) ? 1 : 0;
			nlohmann::json doc = NecolaConfig::LoadConfig();
			doc["SceneParticle"]["PlayMode"] = G::Vars.sceneParticlePlayMode;
			NecolaConfig::SaveConfig(doc);
			// Update play mode label in-place
			auto sm = FindMenuById("scene");
			if (sm) {
				std::string newLabel = std::string("播放模式【") + playModeLabel(G::Vars.sceneParticlePlayMode) + "】";
				sm->updateOptionNameByPrefix("播放模式", newLabel);
			}
		});
	}

	bool ProcessKey(int keynum) {

		if (!isVisible) return false;
		
		if (menuStack.empty()) return false;
		auto currentMenu = menuStack.top();
		
		// 数字0：返回上一级（主菜单时关闭）
		if (keynum == 0) { // '0'
			return handleReturn();
		}
		
		// 数字8：上一页
		if (keynum == 8) { // '8'
			currentMenu->previousPage();
			return true;
		}
		
		// 数字9：下一页
		if (keynum == 9) { // '9'
			currentMenu->nextPage();
			return true;
		}
		
		// 数字1-7：选择当前页功能选项
		if (keynum >= 1 && keynum <= 7) { // '1' to '7'
			int index = keynum - 1; // 转换 6
			return handleMenuItemSelection(index);
		}
		
		return false;
	}




	// 绘制菜单
	void Draw() {
		if (!isVisible || menuStack.empty()) return;
		
		auto currentMenu = menuStack.top();
		auto pageItems = currentMenu->getCurrentPageItems();
		int totalPages = currentMenu->getTotalPages();
		int currentPage = currentMenu->getCurrentPage();

		// Update flash animation state
		if (flashingItemIndex >= 0 && I::GlobalVars) {
			float elapsed = I::GlobalVars->curtime - flashStartTime;
			// Each color displays for 0.3 seconds (yellow then green)
			// Total of 2 flashes = 4 half-cycles = 1.2 seconds total
			const float FLASH_CYCLE_TIME = 0.3f;
			const int MAX_FLASHES = 2;
			
			if (elapsed >= FLASH_CYCLE_TIME) {
				flashCount++;
				flashStartTime = I::GlobalVars->curtime;
				flashYellow = !flashYellow;
				
				// Stop flashing after 4 half-cycles (2 full yellow-green cycles)
				if (flashCount >= MAX_FLASHES * 2) {
					flashingItemIndex = -1;
					flashCount = 0;
				}
			}
		}

		DrawBackground();

		DrawTitleLine(currentMenu, currentPage, totalPages);
		DrawOptionLines(pageItems);
		DrawNavigationLines(currentPage, totalPages);

	}

		// 获取当前菜单路径
	std::string getCurrentPath() const {
		if (menuStack.empty()) return "";
		
		std::string path;
		auto tempStack = menuStack;
		std::stack<std::shared_ptr<MenuNode>> reverseStack;
		
		// 反转栈顺序
		while (!tempStack.empty()) {
			reverseStack.push(tempStack.top());
			tempStack.pop();
		}
		
		// 构建路径
		while (!reverseStack.empty()) {
			if (!path.empty()) path += " > ";
			path += reverseStack.top()->getTitle();
			reverseStack.pop();
		}
		
		return path;
	}

	void DrawBackground() {
		EngineDrawFilledRect(menuX, menuY, menuX + MENU_WIDTH, menuY + MENU_HEIGHT, C_COLOR_BACKGROUND);
		EngineDrawOutlinedRect(menuX, menuY, menuX + MENU_WIDTH, menuY + MENU_HEIGHT, C_COLOR_BORDER);
	}


	void DrawTitleLine(std::shared_ptr<MenuNode> menu, int currentPage, int totalPages) {
		std::string title = menu->getTitle();
		if (menuStack.size() > 1) {
			auto tempStack = menuStack;
			tempStack.pop();
			if (!tempStack.empty()) {
				title = tempStack.top()->getTitle() + " > " + title;
			}
		} else {
			title = title + " v" + G::Vars.menuVersion;
		}
		EngineDrawText(title.c_str(), menuX + 10, menuY + TITLE_LINE * LINE_HEIGHT + 5, C_COLOR_TEXT );

		EngineDrawLine(menuX + 10, menuY + LINE_HEIGHT - 2,  menuX + MENU_WIDTH - 10, menuY + LINE_HEIGHT - 2, C_COLOR_TEXT);
	}

	void DrawOptionLines(const std::vector<MenuItem>& pageItems) {

		if (menuStack.empty()) return;
		auto currentMenu = menuStack.top();
		int currentPage = currentMenu->getCurrentPage();

		int availableLines = OPTION_END_LINE - OPTION_START_LINE + 1;

		size_t itemsToShow = std::min(pageItems.size(), (size_t)availableLines);

		for (size_t i = 0; i < itemsToShow; i++) {
			int lineIndex = OPTION_START_LINE + i;
			int actualIndex = currentPage * MAX_OPTIONS_PER_PAGE + i;
			DrawMenuItem(menuX+12 , menuY + lineIndex * LINE_HEIGHT + 5 , pageItems[i], (int)i + 1, actualIndex);
		}
	}

	void DrawMenuItem(int x, int y, const MenuItem& item, int index, int actualIndex) {
		if (item.type == ITEM_SWITCH) {
			// Switches always use their own colors (green/red), never flash
			std::string statusText = item.switchState ? "【开】" : "【关】";
			std::string itemText = "[" + std::to_string(index) + "] " +  item.name + " " +  statusText;
			if (item.switchState) {
				EngineDrawText(itemText.c_str(), x, y, C_COLOR_SWITCH_ON );
			} else {
				EngineDrawText(itemText.c_str(), x, y, C_COLOR_SWITCH_OFF );
			}
		} else {
			std::string itemText = "[" + std::to_string(index) + "] " +  item.name;
			if(item.subMenu) {
				itemText = itemText + " >";
			}
			
			// Determine text color: flash for ITEM_NORMAL, white for others
			Color textColor = C_COLOR_TEXT;
			if (flashingItemIndex == actualIndex && item.type == ITEM_NORMAL) {
				textColor = flashYellow ? C_COLOR_FLASH_YELLOW : C_COLOR_FLASH_GREEN;
			}
			
			EngineDrawText(itemText.c_str(), x, y , textColor);
		}
	}

	void DrawNavigationLines( int currentPage, int totalPages) {
		int line8 = NAV_START_LINE; 
		bool canPrev = currentPage > 0 && (currentPage != totalPages);
		if(canPrev) {

			EngineDrawText("[8] 上一页", menuX  + 15, menuY + line8 * LINE_HEIGHT + 5, Color{200, 200, 100, 255});
		}
		
		int line9 = NAV_START_LINE + 1;
		bool canNext = currentPage < totalPages - 1;
		if(canNext) {
			EngineDrawText("[9] 下一页", menuX  + 15, menuY + line9 * LINE_HEIGHT + 5, Color{200, 200, 100, 255});
		}

		int line0 = NAV_START_LINE + 2;
		bool isMainMenu = menuStack.size() == 1;
		if(isMainMenu) {
			EngineDrawText("[0] 关闭", menuX  + 15, menuY + line0 * LINE_HEIGHT + 5, Color{200, 200, 100, 255});
		} else {
			EngineDrawText("[0] 返回", menuX  + 15, menuY + line0 * LINE_HEIGHT + 5, Color{200, 200, 100, 255});
		}
		
	}

	void InitMenuFonts();

	// options
	void LoadConfigOptions();


	void Settle();
	void InitParticleMenuOptions();

	private:
		void UpdatePosition() {
			const int LEFT_MARGIN = 10;
			menuX = LEFT_MARGIN;
			menuY = (screenHeight - MENU_HEIGHT) / 2;
		}

		void registerMenu(std::shared_ptr<MenuNode> menu) {
			menuRegistry[menu->getId()] = menu;
		}


		bool handleReturn() {
			if (menuStack.size() > 1) {
				menuStack.pop(); // 返回上一页
				return true;
			} else {
				Toggle(); // 关闭菜单
				return true;
			}
		}

		bool handleMenuItemSelection(int index) {
			if (menuStack.empty()) return false;
			
			auto currentMenu = menuStack.top();
			
			// Calculate the actual item index in the items vector
			int actualIndex = currentMenu->getCurrentPage() * MAX_OPTIONS_PER_PAGE + index;
			
			// Get pointer to the actual item (not a copy) to maintain state consistency.
			// This ensures that execute() modifies the original item's switchState,
			// which will be reflected in the UI on the next draw call.
			// Note: getItem() performs bounds checking and returns nullptr if index is invalid.
			MenuItem* item = currentMenu->getItem(actualIndex);
			
			// Check if item is valid and enabled before executing
			if (item && item->enabled) {
				// A callback may rebuild currentMenu and destroy item. Retain only
				// the metadata needed after execute() before invoking the callback.
				const MenuItemType itemType = item->type;
				const std::shared_ptr<MenuNode> subMenu = item->subMenu;

				// Trigger flash animation for ITEM_NORMAL only (not switches or submenus)
				if (itemType == ITEM_NORMAL && I::GlobalVars) {
					flashingItemIndex = actualIndex;
					flashStartTime = I::GlobalVars->curtime;
					flashCount = 0;
					flashYellow = true;
				}
				
				// 执行菜单项动作
				item->execute();
				
				// 如果是子菜单，进入子菜单
				if (itemType == ITEM_SUBMENU && subMenu) {
					menuStack.push(subMenu);
					subMenu->resetToFirstPage();
				}
				
				return true;
			}
			
			return false;
		}

		void LoadOption(FileHandle_t file);
		void parseOption(const json& doc);

		void EngineDrawFilledRect(const int x1, const int y1, const int x2, const int y2, const Color& color);
		
		void EngineDrawOutlinedRect(const int x1, const int y1, const int x2, const int y2, const Color& color);
		
		void EngineDrawText(const char* text, const int x, const int y, const Color& color);

		void EngineDrawLine(const int x, const int y, const int x1, const int y1, const Color& color);

	public:
		static void ToggleNecolaMenu(int* a1);
};

namespace F { inline InGameMenu MenuMgr; }
