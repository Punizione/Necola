#include "InspectInitiative.h"
#include "../../Vars.h"
#include <spdlog/spdlog.h>

#include "../InputManager/InputManager.h"
#include "../../../sdk/utils/FeatureConfigManager.h"
#include "../AdsSupport/AdsSupport.h"
#include "../ViewModelAddon/ViewModelAddonEditor.h"

void InspectInitiative::clearAmmoStore() {
	G::MaxAmmoStore.Clear();
}


void InspectInitiative::removeAmmoStore(int entindex) {
	G::MaxAmmoStore.Remove(entindex);
}

void InspectInitiative::updateAmmoStore() {
	for(auto it = G::MaxAmmoStore.store.begin(); it != G::MaxAmmoStore.store.end();) {
		int entIndex = it->first;
		auto* clientEntity = I::ClientEntityList
			? I::ClientEntityList->GetClientEntity(entIndex) : nullptr;
		C_BaseEntity* pEntity = clientEntity
			? clientEntity->As<C_BaseEntity*>() : nullptr;
		if(!pEntity || !pEntity->IsBaseCombatWeapon()) {
			it = G::MaxAmmoStore.store.erase(it);
			continue;
		}

		C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
		C_TerrorWeapon* pWeapon = pCombatWeapon
			? pCombatWeapon->As<C_TerrorWeapon*>() : nullptr;
		if(!pWeapon) {
			it = G::MaxAmmoStore.store.erase(it);
			continue;
		}

		int currentAmmo = pWeapon->m_iClip1();
		if(currentAmmo > it->second) {
			it->second = currentAmmo;
		}
		++it;
	}
}

void InspectInitiative::addAmmoStore(C_BaseEntity* pEntity) {
	if(pEntity->entindex() != -1) {
		if(pEntity->IsBaseCombatWeapon()) {
			C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
			if(pCombatWeapon) {
				C_TerrorWeapon* pWeapon = pCombatWeapon->As<C_TerrorWeapon*>();
				if(pWeapon) {
					int weaponId = pWeapon->GetWeaponID();
					if(weaponId != WEAPON_MELEE && G::Util.isNecolaWeapon(weaponId)) {
						int currentAmmo = pWeapon->m_iClip1();
						G::MaxAmmoStore.Add(pEntity->entindex(), currentAmmo);
					}
				}
			}
		}
	}
}

void InspectInitiative::bindInspectInitiative() {
	if(G::Vars.openInspect){
		G::InputManagerI.AddHotkey(G::Vars.inspectKey, [](){
			if(G::Vars.openInspect)
			{
				if(F::ViewModelAddonEditorMgr.IsActive()) return;
				//std::wcout <<  "start inspect event" <<  std::endl;
				if(I::EngineClient) {
					if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
						C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
						if (pLocal && !pLocal->deadflag())
						{
							if(pLocal->CanAttackFull())
							{
								C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
								if (pWeapon)
								{
									//std::wcout <<  "CanPrimaryAttack["<< pWeapon->CanPrimaryAttack() <<"] CanSecondaryAttack[" << pWeapon->CanSecondaryAttack() << "]" <<  std::endl;
									if(pWeapon->CanPrimaryAttack())
									{
										// Mode C never remaps weapon activities, so it cannot reach the
										// existing ADS-inspect fallback below. Clear its camera and Scope
										// state before any normal inspect animation is selected.
										if(F::AdsMgr.IsModeCSession()) {
											if(G::Vars.adsModeCLog)
												spdlog::info("[ADS C] inspect request exits Mode C");
											F::AdsMgr.SilentExitADS();
										}
										// --- ADS/MIXED inspect priority ---
										// (ADS, MIXED): MIXED_INSPECT → INSPECT → ACT_VM_FIDGET → ITEMPICKUP
										// (ADS, non-MIXED): INSPECT → ACT_VM_FIDGET → ITEMPICKUP
										// (Normal, MIXED): MIXED_INSPECT → ACT_VM_FIDGET → ITEMPICKUP
										// (Normal, non-MIXED): ACT_VM_FIDGET → ITEMPICKUP
										if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
											C_BaseViewModel* vm = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
											C_BaseAnimating* pAnim = vm ? vm->GetBaseAnimating() : nullptr;
											if (pAnim) {
												int adsLevel = F::AdsMgr.GetAdsLevel();
												bool isMixed = F::AdsMgr.IsMixedActive();

												if (adsLevel > 0 && isMixed) {
													// (ADS, MIXED): try MIXED_INSPECT → INSPECT
													int mixedInspectAct = -1;
													int inspectAct = -1;
													switch (adsLevel) {
														case 1: mixedInspectAct = MIXED_ACT_PRIMARY_VM_INSPECT; inspectAct = ACT_PRIMARY_VM_INSPECT; break;
														case 2: mixedInspectAct = MIXED_ACT_SECONDARY_VM_INSPECT; inspectAct = ACT_SECONDARY_VM_INSPECT; break;
														case 3: mixedInspectAct = MIXED_ACT_TERTIARY_VM_INSPECT; inspectAct = ACT_TERTIARY_VM_INSPECT; break;
														case 4: mixedInspectAct = MIXED_ACT_FOURTH_VM_INSPECT; inspectAct = ACT_FOURTH_VM_INSPECT; break;
													}
													if (mixedInspectAct != -1) {
														int seq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, mixedInspectAct);
														if (seq != -1) { pWeapon->SendViewModelAnim(seq); return; }
													}
													if (inspectAct != -1) {
														int seq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, inspectAct);
														if (seq != -1) { pWeapon->SendViewModelAnim(seq); return; }
													}
												} else if (adsLevel > 0) {
													// (ADS, non-MIXED): try INSPECT
													int inspectAct = -1;
													switch (adsLevel) {
														case 1: inspectAct = ACT_PRIMARY_VM_INSPECT; break;
														case 2: inspectAct = ACT_SECONDARY_VM_INSPECT; break;
														case 3: inspectAct = ACT_TERTIARY_VM_INSPECT; break;
														case 4: inspectAct = ACT_FOURTH_VM_INSPECT; break;
													}
													if (inspectAct != -1) {
														int seq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, inspectAct);
														if (seq != -1) { pWeapon->SendViewModelAnim(seq); return; }
													}
												} else if (isMixed) {
													// (Normal, MIXED): try MIXED_ACT_VM_INSPECT
													int seq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, MIXED_ACT_VM_INSPECT);
													if (seq != -1) { pWeapon->SendViewModelAnim(seq); return; }
												}
											}
											// Custom inspect not found — exit ADS (and MIXED) if ADS is active,
											// so FrameUpdate doesn't overwrite the fallback animation with ADS IDLE.
											// For normal MIXED (ADS_NONE + m_isMixed), don't exit MIXED: bodygroup
											// visual state is independent of gameplay animations (FIDGET/ITEMPICKUP).
											if (F::AdsMgr.IsAdsActive()) {
												F::AdsMgr.SilentExitADS();
											}
										}

										

										int weaponId = pWeapon->GetWeaponID();
										int randomNumber = (rand() % 99) + 1;
										//std::wcout <<  "Random:[" << randomNumber << "]" <<  std::endl;
										if(weaponId != WEAPON_MELEE) {
											// Try ACT_VM_FIDGET (engine native) as intermediate fallback
											if (pWeapon->SendWeaponAnim(ACT_VM_FIDGET)) return;
										}
										

										if(weaponId == WEAPON_MELEE)
										{
											if(randomNumber > G::Vars.helpingHandRandom){
												if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_LAYER)) {
													pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_LAYER);
												}
											} else {
												if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_LAYER)) {
													if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_LAYER)) {
														if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_LAYER)) {
															pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_LAYER);
														}
													}
												}
											}

										}

										else if (G::Util.isNecolaWeapon(weaponId)) 
										{

											int currentAmmo = pWeapon->m_iClip1();
											int maxAmmo = pWeapon->GetMaxClip1();
											maxAmmo = G::MaxAmmoStore.Get(pWeapon->entindex());
			
											
											if(G::Vars.inspectIgnoreAmmo || (maxAmmo != -1 && maxAmmo <= currentAmmo)) {
													if(weaponId == WEAPON_HUNTING_RIFLE)
													{

														if(randomNumber > G::Vars.helpingHandRandom){
															if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_SNIPER_LAYER)) {
																pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_SNIPER_LAYER);
															}
														} else {
															if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_SNIPER_LAYER)) {
																if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_SNIPER_LAYER)) {
																	if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_SNIPER_LAYER)) {
																		pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_SNIPER_LAYER);
																	}
																}
															}
														}
														
													}
													else
													{
														
														if(randomNumber > G::Vars.helpingHandRandom){
															if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_LAYER)) {
																pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_LAYER);
															}
														} else {
															if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_LAYER)) {
																if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_LAYER)) {
																	if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_LAYER)) {
																		pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_LAYER);
																	}
																}
															}
														}
														
													}
											}
											//try to load server max ammo
											//int m_iExtraPrimaryAmmo = pWeapon->m_iExtraPrimaryAmmo();
											
										
										} 
										else if(G::Util.isExtraWeapon(weaponId)) 
										{
											if(weaponId == WEAPON_MOLOTOV || weaponId == WEAPON_VOMITJAR) {
												if(randomNumber > G::Vars.helpingHandRandom){
													if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_MOLOTOV_LAYER)) {
														pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_MOLOTOV_LAYER);
													}
												} else {
													if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_MOLOTOV_LAYER)) {
														if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_MOLOTOV_LAYER)) {
															if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_MOLOTOV_LAYER)) {
																pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_MOLOTOV_LAYER);
															}
														}
													}
												}

											} else if(weaponId == WEAPON_PIPEBOMB) {
												if(randomNumber > G::Vars.helpingHandRandom){
													if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_PIPEBOMB_LAYER)) {
														pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_PIPEBOMB_LAYER);
													}
												} else {
													if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_PIPEBOMB_LAYER)) {
														if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_PIPEBOMB_LAYER)) {
															if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_PIPEBOMB_LAYER)) {
																pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_PIPEBOMB_LAYER);
															}
														}
													}
												}
											} else if(weaponId == WEAPON_PAINPILLS) {
												if(randomNumber > G::Vars.helpingHandRandom){
													if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_PAINPILLS_LAYER)) {
														pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_PAINPILLS_LAYER);
													}
												} else {
													if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_PAINPILLS_LAYER)) {
														if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_PAINPILLS_LAYER)) {
															if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_PAINPILLS_LAYER)) {
																pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_PAINPILLS_LAYER);
															}
														}
													}
												}
											} else {
												if(randomNumber > G::Vars.helpingHandRandom){
													if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_LAYER)) {
														pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_LAYER);
													}
												} else {
													if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_LOOP_LAYER)) {
														if(! pWeapon->SendWeaponAnim(ACT_VM_HELPINGHAND_EXTEND_LAYER)) {
															if(! pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_LOOP_LAYER)) {
																pWeapon->SendWeaponAnim(ACT_VM_ITEMPICKUP_EXTEND_LAYER);
															}
														}
													}
												}
											}
											
										}
									}
									
								}
							}

						}
					}
				}
			}
			
		});

		/*
		G::InputManagerI.AddHotkey(VK_END, [](){
			G::Vars.openInspect = !G::Vars.openInspect;
		});*/
	}
}

void InspectInitiative::loadFromDoc(const nlohmann::json& doc) {
	if (doc.contains("InspectInitiative")) {
		G::Vars.inspectIgnoreAmmo = doc["InspectInitiative"].value("InspectIgnoreAmmo", false);
		G::Vars.openInspect = doc["InspectInitiative"].value("EnableInspect", false);
	}

}

void InspectInitiative::LoadConfig() {
	loadFromDoc(NecolaConfig::LoadConfig());
}

void InspectInitiative::SaveConfig() {
	nlohmann::json doc = NecolaConfig::LoadConfig();
	doc["InspectInitiative"]["InspectIgnoreAmmo"] = G::Vars.inspectIgnoreAmmo;
	doc["InspectInitiative"]["EnableInspect"] = G::Vars.openInspect;
	NecolaConfig::SaveConfig(doc);
}
