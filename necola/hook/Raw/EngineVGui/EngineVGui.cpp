#include "EngineVGui.h"

#include "../../Vars.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/MenuManager/MenuManager.h"
#include "../../Feature/AdsSupport/AdsSupport.h"
#include "../../Feature/ViewModelAddon/ViewModelAddonEditor.h"
#include "../../Feature/ViewModelAddon/ViewModelAddonEditorInput.h"

using namespace Hooks;

void __fastcall EngineVGui::Paint::Detour(void* ecx, void* edx, int mode)
{

	Table.Original<FN>(Index)(ecx, edx, mode);

	// Run after the engine's own VGUI paint/cursor update. An editor closed by
	// a mouse press keeps this pending until the matching release has arrived.
	if(mode == PAINT_INGAMEPANELS)
		F::ViewModelAddonEditorInputMgr.UpdateGameplayCursorRestore();
	
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		F::Polymorphism.CacheEntityPolyInVGui();
	}
	
	if(G::Vars.openStatuStatistics && mode == PAINT_INGAMEPANELS) {
		if(I::EngineClient) {
			if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if (pLocal && !pLocal->deadflag())
				{
					//curtime
					//char cmd[64];
					//snprintf(cmd, sizeof(cmd), "%s %f", G::Util.STATU_TIME_CUR, I::GlobalVars->curtime);
					//I::EngineClient->ClientCmd(cmd);

					//
					int healthBuffer = pLocal->GetActualHealth();
					int health = pLocal->GetHealth();
					G::Util.setConvarGeneral(G::Util.STATU_HEALTH, healthBuffer);
					int healthColor = 0;
					if( health > 39 ) {
						healthColor = 0;
					} else if(health > 24 ) {
						healthColor = 1;
					} else {
						healthColor = 2;
					}
					G::Util.setConvarGeneral(G::Util.STATU_HEALTHCOLOR, healthColor);
					// std::wcout <<  health <<  std::endl;
					// std::wcout <<  healthBuffer <<  std::endl;
					C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					if (pWeapon)
					{
						int currentAmmo = 0;
						if(G::Util.isNecolaWeapon(pWeapon->GetWeaponID())) {
							currentAmmo = pWeapon->m_iClip1();
						}
						G::Util.setConvarGeneral(G::Util.STATU_AMMO, currentAmmo);
						// std::wcout <<  currentAmmo <<  std::endl;
					}
				}
			}
		}
	}


	// ADS/MIXED准星隐藏：根据全局/自定义模式和当前武器决定是否隐藏准星
	// s_crosshairHidden must be accessible outside the feature-enabled check so
	// crosshair is always restored when the feature is disabled or player is dead.
	static bool s_crosshairHidden = false;
	if (mode == PAINT_INGAMEPANELS) {
		if (G::Vars.enableAdsSupport && G::Vars.adsHideCrosshairMode > 0) {
			if (F::AdsMgr.ShouldHideCrosshair()) {
				if (!s_crosshairHidden) {
					if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
						I::EngineClient->ClientCmd("crosshair 0");
						s_crosshairHidden = true;
					}
				}
			} else {
				if (s_crosshairHidden) {
					if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
						I::EngineClient->ClientCmd("crosshair 1");
						s_crosshairHidden = false;
					}
				}
			}
		} else if (s_crosshairHidden) {
			// Feature disabled or mode off but crosshair was hidden — restore it
			if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
				I::EngineClient->ClientCmd("crosshair 1");
				s_crosshairHidden = false;
			}
		}
	}

	if(mode == PAINT_INGAMEPANELS) {
		if(F::ViewModelAddonEditorMgr.IsActive())
			F::ViewModelAddonEditorMgr.Paint();
		else
			F::MenuMgr.Draw();
	}
	
}

void EngineVGui::Init()
{
	Table.Init(I::EngineVGui);
	Table.Hook(&Paint::Detour, Paint::Index);
}
