#include "BaseCombatWeapon.h"

#include "../../Vars.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"
#include "../../Feature/SequenceModify/SequenceModify.h"
#include "../../Feature/AdsSupport/AdsSupport.h"
#include <spdlog/spdlog.h>
#include <iostream>

using namespace Hooks;

const FileWeaponInfo_t& __fastcall BaseCombatWeapon::GetWpnData::Detour(C_BaseCombatWeapon* pThis, void* edx)
{
	const FileWeaponInfo_t& wpnData = Func.Original<FN>()(pThis, edx);
	if (!G::Vars.enableModelPolymorphism) {
		return wpnData;
	}

	// Resolve _nclN names back to originals when the cached struct carries
	// stale names from a previous map that are not in the current string table.
	auto resolveModelIdx = [](const char* name) -> int {
		int idx = I::ModelInfo->GetModelIndex(name);
		if (idx <= 0) {
			std::string stripped = G::Util.stripNclSuffix(name);
			if (stripped != name) {
				idx = I::ModelInfo->GetModelIndex(stripped.c_str());
			}
		}
		return idx;
	};

	if (!F::Polymorphism.IsEnabled()) {
		// Pure server: sanitize cached wpnData that may carry _nclN names
		// from a previous non-pure map.
		FileWeaponInfo_t* p = const_cast<FileWeaponInfo_t*>(&wpnData);
		int resolved;

		resolved = resolveModelIdx(p->szViewModel);
		if (resolved > 0) {
			strcpy_s(p->szViewModel, sizeof(p->szViewModel), I::ModelInfo->GetModelName(I::ModelInfo->GetModel(resolved)));
		}
		resolved = resolveModelIdx(p->szWorldModel);
		if (resolved > 0) {
			strcpy_s(p->szWorldModel, sizeof(p->szWorldModel), I::ModelInfo->GetModelName(I::ModelInfo->GetModel(resolved)));
		}

		if (G::Util.hasAddonModelWeapon(pThis->GetClientClass()->m_ClassID)
			&& p->GetAddonModel() != nullptr && p->GetAddonModel()[0] != '\0') {
			FileWeaponInfo_t& w = const_cast<FileWeaponInfo_t&>(wpnData);
			char* ptr = reinterpret_cast<char*>(&w) + 0x91D;
			resolved = resolveModelIdx(p->GetAddonModel());
			if (resolved > 0) {
				strncpy(ptr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(resolved)), 79);
				ptr[79] = '\0';
			}
		}

		if (pThis->GetClientClass()->m_ClassID == CPistol) {
			if (p->GetViewModelDual() != nullptr && p->GetViewModelDual()[0] != '\0') {
				FileWeaponInfo_t& w = const_cast<FileWeaponInfo_t&>(wpnData);
				char* ptr = reinterpret_cast<char*>(&w) + 0xC78;
				resolved = resolveModelIdx(p->GetViewModelDual());
				if (resolved > 0) {
					strncpy(ptr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(resolved)), 79);
					ptr[79] = '\0';
				}
			}
			if (p->GetPlayerModelDual() != nullptr && p->GetPlayerModelDual()[0] != '\0') {
				FileWeaponInfo_t& w = const_cast<FileWeaponInfo_t&>(wpnData);
				char* ptr = reinterpret_cast<char*>(&w) + 0xCC8;
				resolved = resolveModelIdx(p->GetPlayerModelDual());
				if (resolved > 0) {
					strncpy(ptr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(resolved)), 79);
					ptr[79] = '\0';
				}
			}
		}

		if (p->GetWorldModel() != nullptr && p->GetWorldModel()[0] != '\0') {
			FileWeaponInfo_t& w = const_cast<FileWeaponInfo_t&>(wpnData);
			char* ptr = reinterpret_cast<char*>(&w) + 0xD80;
			resolved = resolveModelIdx(p->GetWorldModel());
			if (resolved > 0) {
				strncpy(ptr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(resolved)), 79);
				ptr[79] = '\0';
			}
		}

		return wpnData;
	}

	int entindex = pThis->entindex();
	if (G::WeaponPoly.containsEntity(entindex)) {
		int poly = G::WeaponPoly.getPolyByEntityID(entindex);
		FileWeaponInfo_t* nonConstWpnData = const_cast<FileWeaponInfo_t*>(&wpnData);

		int newIViewModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(G::WeaponPoly.getPolyIndexBySourceIndex(resolveModelIdx(nonConstWpnData->szViewModel), 0), poly);
		int newIWorldModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(G::WeaponPoly.getPolyIndexBySourceIndex(resolveModelIdx(nonConstWpnData->szWorldModel), 0), poly);

		strcpy_s(nonConstWpnData->szViewModel, sizeof(nonConstWpnData->szViewModel), I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newIViewModelIndex)));
		strcpy_s(nonConstWpnData->szWorldModel, sizeof(nonConstWpnData->szWorldModel), I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newIWorldModelIndex)));

		if (G::Util.hasAddonModelWeapon(pThis->GetClientClass()->m_ClassID)) {
			if (nonConstWpnData->GetAddonModel() != nullptr && nonConstWpnData->GetAddonModel()[0] != '\0') {
				FileWeaponInfo_t& nonConstWeapon = const_cast<FileWeaponInfo_t&>(wpnData);
				char* wpnDataAddress = reinterpret_cast<char*>(&nonConstWeapon);
				char* m_aAddonModelPtr = wpnDataAddress + 0x91D;
				int newAddonModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(G::WeaponPoly.getPolyIndexBySourceIndex(resolveModelIdx(nonConstWpnData->GetAddonModel()), 0), poly);
				strncpy(m_aAddonModelPtr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newAddonModelIndex)), 79);
				m_aAddonModelPtr[79] = '\0';
			}
		}

		if (pThis->GetClientClass()->m_ClassID == CPistol) {
			if (nonConstWpnData->GetViewModelDual() != nullptr && nonConstWpnData->GetViewModelDual()[0] != '\0') {
				FileWeaponInfo_t& nonConstWeapon = const_cast<FileWeaponInfo_t&>(wpnData);
				char* wpnDataAddress = reinterpret_cast<char*>(&nonConstWeapon);
				char* m_aViewModelDualPtr = wpnDataAddress + 0xC78;
				int newViewModelDualIndex = G::WeaponPoly.getPolyIndexBySourceIndex(G::WeaponPoly.getPolyIndexBySourceIndex(resolveModelIdx(nonConstWpnData->GetViewModelDual()), 0), poly);
				strncpy(m_aViewModelDualPtr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newViewModelDualIndex)), 79);
				m_aViewModelDualPtr[79] = '\0';
			}
			if (nonConstWpnData->GetPlayerModelDual() != nullptr && nonConstWpnData->GetPlayerModelDual()[0] != '\0') {
				FileWeaponInfo_t& nonConstWeapon = const_cast<FileWeaponInfo_t&>(wpnData);
				char* wpnDataAddress = reinterpret_cast<char*>(&nonConstWeapon);
				char* m_aPlayerModelDualPtr = wpnDataAddress + 0xCC8;
				int newPlayerModelDualIndex = G::WeaponPoly.getPolyIndexBySourceIndex(G::WeaponPoly.getPolyIndexBySourceIndex(resolveModelIdx(nonConstWpnData->GetPlayerModelDual()), 0), poly);
				strncpy(m_aPlayerModelDualPtr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newPlayerModelDualIndex)), 79);
				m_aPlayerModelDualPtr[79] = '\0';
			}
		}

		if (nonConstWpnData->GetWorldModel() != nullptr && nonConstWpnData->GetWorldModel()[0] != '\0') {
			FileWeaponInfo_t& nonConstWeapon = const_cast<FileWeaponInfo_t&>(wpnData);
			char* wpnDataAddress = reinterpret_cast<char*>(&nonConstWeapon);
			char* m_aWorldModelPtr = wpnDataAddress + 0xD80;
			int newWorldModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(G::WeaponPoly.getPolyIndexBySourceIndex(resolveModelIdx(nonConstWpnData->GetWorldModel()), 0), poly);
			strncpy(m_aWorldModelPtr, I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newWorldModelIndex)), 79);
			m_aWorldModelPtr[79] = '\0';
		}
	}

	return wpnData;
}

const char* __fastcall BaseCombatWeapon::GetViewModel::Detour(C_BaseCombatWeapon* pThis, void* edx, int a2)
{
	
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		int entindex = pThis->entindex();
		if(G::WeaponPoly.containsEntity(entindex)) {
			return I::ModelInfo->GetModelName(I::ModelInfo->GetModel(pThis->m_iViewModelIndex()));
		}

	}
	const char* viweModel = Func.Original<FN>()(pThis, edx, a2);
	//spdlog::debug("[NecolaPolymorphis]BaseCombatWeapon::GetWorldModel->entindex:[{}] worldModel:[{}] ", pThis->entindex(), worldModel);
	return viweModel;
}


const char* __fastcall BaseCombatWeapon::GetWorldModel::Detour(C_BaseCombatWeapon* pThis, void* edx)
{
	
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		int entindex = pThis->entindex();
		if(G::WeaponPoly.containsEntity(entindex)) {
			return I::ModelInfo->GetModelName(I::ModelInfo->GetModel(pThis->m_iWorldModelIndex()));
		}

	}
	const char* worldModel = Func.Original<FN>()(pThis, edx);
	//spdlog::debug("[NecolaPolymorphis]BaseCombatWeapon::GetWorldModel->entindex:[{}] worldModel:[{}] ", pThis->entindex(), worldModel);
	return worldModel;
}

int __fastcall BaseCombatWeapon::FireBullet::Detour(C_BaseCombatWeapon* pThis, void* edx)
{
	// spdlog::info("BaseCombatWeapon FireBullet ");
	
	// if(I::GlobalVars->curtime >= G::Particle.getTimer()){

	// 	spdlog::info("BaseCombatWeapon FireBullet:Ret [{}]", ret);
	// }
	// spdlog::info("BaseCombatWeapon FireBullet Class[{}]", pThis->GetClientClass()->m_pNetworkName);
	int ret = Func.Original<FN>()(pThis, edx);
	if(G::Vars.shootingParticlesFXChange) { 
		C_TerrorWeapon* pWeapon = pThis->As<C_TerrorWeapon*>();
		C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
		if(pLocal && !pLocal->deadflag()) {
			if(pWeapon) {
				int weaponID = pWeapon->GetWeaponID();
				C_TerrorWeapon* localWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if(localWeapon && localWeapon->entindex() == pWeapon->entindex()) {
					if(I::GlobalVars->curtime >= G::Particle.getTimer()){
						// std::cout <<  "curtime: " << I::GlobalVars->curtime << "  getTimer():" <<  G::Particle.getTimer() << std::endl;
						if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
							weaponID = NECOLA_WEAPON_PISTOL_DUAL;
						}
						std::string muzzleName = "";
						if(!G::Particle.isEmptyCustomQcMuzzle(pWeapon->m_iViewModelIndex()) ) {
							muzzleName = G::Particle.getMuzzleQc(pWeapon->m_iViewModelIndex());
						} else if(G::Particle.hasMuzzleConfig(weaponID) ) {
							muzzleName = G::Particle.getMuzzleConfig(weaponID);
						} else if( (G::Particle.hasMuzzleConfig(NECOLA_WEAPON_PISTOL) && weaponID == NECOLA_WEAPON_PISTOL_DUAL)) {
							muzzleName = G::Particle.getMuzzleConfig(NECOLA_WEAPON_PISTOL);
						}
						if( !muzzleName.empty()) {
							G::Particle.setTimer(pThis->m_flNextPrimaryAttack());
							C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
							if(pViewModel) {
								int pAttachmentPoint = -1;
			
								if(weaponID != NECOLA_WEAPON_PISTOL_DUAL)  {
									//甜美海妖 - 星雪
									int leftAttachmentCustom = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flashL");
									// spdlog::debug("[ParticlesFXChange]BaseCombatWeapon FireBullet-> LookupAttachment(muzzle_flashL) -> [{}]", leftAttachmentCustom  );
									if(leftAttachmentCustom > 0) {
										int rightAttachmentCustom = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flashR");
										// spdlog::debug("[ParticlesFXChange]BaseCombatWeapon FireBullet-> LookupAttachment(muzzle_flashR) -> [{}]", rightAttachmentCustom  );
										if(rightAttachmentCustom > 0) {
											pAttachmentPoint = G::Util.fastRandomPick(leftAttachmentCustom, rightAttachmentCustom);
										} 
									} else {
										//其余双枪类型
										int leftAttachment = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flash_l");
										// spdlog::debug("[ParticlesFXChange]BaseCombatWeapon FireBullet-> LookupAttachment(muzzle_flash_l) -> [{}]", leftAttachment  );
										if(leftAttachment > 0) {
											int rightAttachment = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flash_r");
											// spdlog::debug("[ParticlesFXChange]BaseCombatWeapon FireBullet-> LookupAttachment(muzzle_flash_r) -> [{}]", rightAttachment  );
											if(rightAttachment > 0) {
												pAttachmentPoint = G::Util.fastRandomPick(leftAttachment, rightAttachment);
											}
										} else {
											//普通类�?
											pAttachmentPoint = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flash");
											// spdlog::debug("[ParticlesFXChange]BaseCombatWeapon FireBullet-> LookupAttachment(muzzle_flash) -> [{}]", pAttachmentPoint  );
										}
									}	
								} else {
									int sequence = pViewModel->m_nLayerSequence();
									int activity = pViewModel->GetBaseAnimating()->GetSequenceActivityOffset(sequence);
									if( activity == ACT_VM_PRIMARYATTACK_LAYER) {
										pAttachmentPoint = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flashR");
										if(pAttachmentPoint <= 0) {
											pAttachmentPoint = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flash_r");
										}
									} else if(activity == ACT_VM_SECONDARYATTACK_LAYER)  {
										pAttachmentPoint = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flashL");
										if(pAttachmentPoint <= 0) {
											pAttachmentPoint = pViewModel->GetBaseAnimating()->LookupAttachment("muzzle_flash_l");
										}
									}
								}
								if(pAttachmentPoint > 0) {
									// spdlog::debug("[ParticlesFXChange]BaseCombatWeapon CreateCustomParticle-> name [{}] -> pAttachmentPoint[{}]", muzzleName.c_str(), pAttachmentPoint  );
									F::ParticleMgr.CreateCustomParticle(pViewModel->GetBaseAnimating(), muzzleName.c_str(), 5, pAttachmentPoint);
								}
							}
						}
					}
				} else {
					/*
					if(G::Vars.enableTeammateMuzzle) {
						// C_BaseCombatCharacter* weaponOwner = pThis->m_hOwner()->As<C_BaseCombatCharacter*>();
						// if(weaponOwner) {
							if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
								weaponID = NECOLA_WEAPON_PISTOL_DUAL;
							}
							std::string muzzleName = "";
							if(!G::Particle.isEmptyCustomQcMuzzle(pWeapon->m_iViewModelIndex()) ) {
								muzzleName = G::Particle.getMuzzleQc(pWeapon->m_iViewModelIndex());
							} else if(G::Particle.hasMuzzleConfig(weaponID) ) {
								muzzleName = G::Particle.getMuzzleConfig(weaponID);
							} else if( (G::Particle.hasMuzzleConfig(NECOLA_WEAPON_PISTOL) && weaponID == NECOLA_WEAPON_PISTOL_DUAL)) {
								muzzleName = G::Particle.getMuzzleConfig(NECOLA_WEAPON_PISTOL);
							}
							if( !muzzleName.empty()) {
								
									int pAttachmentPoint = pThis->GetBaseAnimating()->LookupAttachment("muzzle_flash");
									if(pAttachmentPoint > 0) {
										F::ParticleMgr.CreateCustomParticle(pThis->GetBaseAnimating(), muzzleName.c_str(), 5, pAttachmentPoint);
									}
							
							
							}
						// }
					} */
					
				}
				
			}
		}
		
	}
	
	// spdlog::info("BaseCombatWeapon FireBullet:Ret [{}]", ret);
	return ret;
}

// ADS/MIXED活动范围判断：已属于ADS或MIXED的Activity直接透传，不进行重映射
static bool IsNecolaAdsOrMixedActivity(int activity) {
	// ADS Level 1 base activities: ACT_PRIMARY_VM_DRAW ~ ACT_PRIMARY_VM_LOWERED_TO_IDLE
	if (activity >= ACT_PRIMARY_VM_DRAW && activity <= ACT_PRIMARY_VM_LOWERED_TO_IDLE) return true;
	// ADS Level 2 base activities: ACT_SECONDARY_VM_DRAW ~ ACT_SECONDARY_VM_LOWERED_TO_IDLE
	if (activity >= ACT_SECONDARY_VM_DRAW && activity <= ACT_SECONDARY_VM_LOWERED_TO_IDLE) return true;
	// ADS extended (Level 1-4 MELEE/INSPECT/DRYFIRE/RELOAD_EMPTY/RELOAD_LOOP/RELOAD_END/IDLE_TO_NEXT)
	// + MIXED transition (MIXED_ON/MIXED_OFF) + MIXED state activities + MIXED level transitions
	if (activity >= ACT_PRIMARY_VM_MELEE && activity <= MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED) return true;
	return false;
}

bool __fastcall BaseCombatWeapon::SendWeaponAnim::Detour(C_BaseCombatWeapon* pThis, void* edx, int a2)
{
	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
	if(pLocal && !pLocal->deadflag()) {
		if (G::Vars.enableAdsSupport) {
			// ADS/MIXED state: 武器变更检测 + Activity重定向
			// Necola custom activities (>= 2001) are now sent via SendViewModelAnim
			// directly from AdsSupport.cpp, so they no longer enter this detour.
			if (F::AdsMgr.NeedsRemapping()) {

				if (a2 == ACT_VM_IDLE) {
					if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: block normal IDLE (activity={}) during ADS/MIXED, return false", a2);
					return true;
				}

				// Already-remapped ADS/MIXED activities:
				//  - Engine-native (ADS1/ADS2 base, < ACT_PRIMARY_VM_MELEE/2001): pass through.
				//    The engine has valid layer config for these and sets up layers correctly.
				//  - Necola custom (>= 2001): handle with SendViewModelAnim directly.
				//    Passing custom activities to engine SendWeaponAnim would trigger
				//    SendViewModelMatchingSequence, which has no layer config for unknown
				//    activities and writes an unintended sequence index to layer 0 (the
				//    specific value depends on model ACT ordering within the MDL file).
				if (IsNecolaAdsOrMixedActivity(a2)) {
					if (a2 < ACT_PRIMARY_VM_MELEE) {
						if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: pass-through native ADS activity={}", a2);
						return Func.Original<FN>()(pThis, edx, a2);
					}
					// Necola custom activity (>= 2001): look up sequence and apply via
					// SendViewModelAnim.  Do NOT call RecordLocalChoice here --
					// SetIdealActivity::Detour already recorded with the original
					// engine-native activity (origAct), which must be preserved for
					// LOCAL-REUSE in HookedLayerSequence.
					C_TerrorWeapon* pWeaponCustom = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					if (pWeaponCustom && pWeaponCustom->entindex() == pThis->entindex()) {
						C_BaseViewModel* vm = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
						if (vm) {
							C_BaseAnimating* pAnim = vm->GetBaseAnimating();
							if (pAnim) {
								int seq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, a2);
								if (seq != -1) {
									if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: custom activity={} seq={}, SendViewModelAnim", a2, seq);
									pWeaponCustom->SendViewModelAnim(seq);
									return true;
								}
							}
						}
					}
					// Sequence not found or not local player's weapon: block engine
					// from processing this custom activity (engine doesn't know it).
					if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: custom activity={} blocked (no seq / not local)", a2);
					return true;
				}

				C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if (pWeapon) {
					if (pWeapon->entindex() != F::AdsMgr.GetCachedWeaponEntIdx()) {
						if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: weapon changed (active={} cached={}), SilentExitADS", pWeapon->entindex(), F::AdsMgr.GetCachedWeaponEntIdx());
						F::AdsMgr.SavePreservedAdsForCachedWeapon();
						F::AdsMgr.SilentExitADS();
					} else if (pWeapon->entindex() == pThis->entindex()) {
						int adsAct = F::AdsMgr.GetAdsRemappedActivity(a2);
						if (adsAct != -1) {
							if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: redirect {} -> {} (level={})", a2, adsAct, F::AdsMgr.GetAdsLevel());
							// Resolve and apply the ADS sequence directly for both engine-native
							// and Necola custom ADS activities.  The previous approach for
							// engine-native activities called Func.Original(adsAct) which
							// internally called SetIdealActivity(adsAct).  That path bypasses
							// the ADS redirect block in SetIdealActivity::Detour (isNecolaActivity
							// is false for already-remapped activities) and therefore never calls
							// RecordLocalChoice.  Without a recorded local choice, LOCAL-REUSE in
							// HookedLayerSequence/HookedAnimationParity fails when the server
							// confirms the action, and AdsResolveRemappedSequence picks a fresh
							// random variant that may differ from the one currently playing —
							// causing a 1-frame animation restart (visible flicker).
							C_BaseViewModel* vm = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
							if (vm) {
								C_BaseAnimating* pAnim = vm->GetBaseAnimating();
								if (pAnim) {
									int seq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, adsAct);
									if (seq != -1) {
										if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: remap {} -> seq={}, SendViewModelAnim", adsAct, seq);
										pWeapon->SendViewModelAnim(seq);
										// Anti-flicker: record the chosen ADS sequence so that
										// HookedLayerSequence LOCAL-REUSE applies the same seq
										// instead of picking a fresh random when the server
										// confirms the action (which would restart the animation).
										if (G::Vars.animSequenceModify) {
											F::SModify.RecordLocalChoice(seq, a2, pWeapon->entindex(), I::GlobalVars->curtime);
											if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim RECORD-LOCAL: act={} -> seq={}", a2, seq);
										}
										return true;
									}
									// MIXED fallback: try non-MIXED ADS version (Mode 2 MIXED
									// has no MIXED ACT sequences)
									if (F::AdsMgr.IsMixedActive()) {
										int nonMixedAct = F::AdsMgr.GetNonMixedAdsRemappedActivity(a2);
										if (nonMixedAct != -1 && nonMixedAct != adsAct) {
											int fallbackSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, nonMixedAct);
											if (fallbackSeq != -1) {
												if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: MIXED fallback {} -> seq={}, SendViewModelAnim", nonMixedAct, fallbackSeq);
												pWeapon->SendViewModelAnim(fallbackSeq);
												// Anti-flicker: same recording for the MIXED fallback path.
												if (G::Vars.animSequenceModify) {
													F::SModify.RecordLocalChoice(fallbackSeq, a2, pWeapon->entindex(), I::GlobalVars->curtime);
													if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim RECORD-LOCAL (MIXED fallback): act={} -> seq={}", a2, fallbackSeq);
												}
												return true;
											}
											// MIXED fallback for engine-native act: fall back to
											// Func.Original as last resort
											if (nonMixedAct < ACT_PRIMARY_VM_MELEE) {
												if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: MIXED fallback -> native original act={}", nonMixedAct);
												return Func.Original<FN>()(pThis, edx, nonMixedAct);
											}
										}
									}
								}
							}
							// Seq not found via direct lookup — last resort: fall through to
							// engine's original path for engine-native activities.
							if (adsAct < ACT_PRIMARY_VM_MELEE) {
								if (G::Vars.adsLog) spdlog::info("[ADS] SendWeaponAnim: native remap {} (seq not found, original fallback)", adsAct);
								return Func.Original<FN>()(pThis, edx, adsAct);
							}
							return false;
						}
					}
				}
			}
		}

		/*
		if(a2 != ACT_VM_IDLE) {
			C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
			bool isLocalWeapon = (pWeapon && pWeapon->entindex() == pThis->entindex());
			int logWeaponID = -1;
			if (pWeapon) {
				logWeaponID = pWeapon->GetWeaponID();
				if (logWeaponID == NECOLA_WEAPON_MELEE) {
					int vmIdx = pWeapon->m_iViewModelIndex();
					const model_t* model = I::ModelInfo->GetModel(vmIdx);
					if (model) logWeaponID = G::Util.getWeaponIDWithViewModelSubtype(I::ModelInfo->GetModelName(model));
				}
				if (logWeaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) logWeaponID = NECOLA_WEAPON_PISTOL_DUAL;
			}
			//if (G::Vars.sequenceLog) spdlog::info("[SeqMod] SendWeaponAnim: ENTRY entindex={} activity={} isLocal={} weaponID={}", pThis->entindex(), a2, isLocalWeapon, logWeaponID);
		}
		*/
	}
	
	return Func.Original<FN>()(pThis, edx, a2);
}

// Shared implementation for SetIdealActivity::Detour: weapon-ID resolution, debounce,
// sequence randomisation, cache invalidation, and ForceApply.  Used by both the direct
// Necola-activity path (a2 is already a layer activity) and the resolved path (a2 is a
// raw activity like ACT_VM_RELOAD that the engine internally maps to a layer activity).
//
// act        – the Necola layer activity to use (a2, or the captured resolved activity).
// fallbackSeq – fallback sequence when SelectRandomSequence returns -1; pass -1 for none.
// logSuffix  – appended to PICK/FORCE-APPLY log tags (e.g. "" or " (resolved)").
static void ApplyIdealActivityPick(C_BaseCombatWeapon* pThis,
	int act, int fallbackSeq, const char* logSuffix)
{
	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
	if (!pLocal || pLocal->deadflag()) return;
	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if (!pWeapon || pWeapon->entindex() != pThis->entindex()) return;

	int weaponID = pWeapon->GetWeaponID();
	if (weaponID == NECOLA_WEAPON_MELEE) {
		int vmIdx = pWeapon->m_iViewModelIndex();
		const model_t* model = I::ModelInfo->GetModel(vmIdx);
		if (model) {
			weaponID = G::Util.getWeaponIDWithViewModelSubtype(I::ModelInfo->GetModelName(model));
		}
	}
	if (weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
		weaponID = NECOLA_WEAPON_PISTOL_DUAL;
	}
	if (weaponID == -1 || !G::Util.IsSequenceModifyEnabledForWeapon(weaponID)
			|| F::SequenceModify::ShouldSkipActivity(weaponID, act)) {
		return;
	}

	C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
	if (!pViewModel) return;

	// Sync viewmodel model for _ncl melee poly weapons.
	// SelectRandomSequence uses the viewmodel's current model to
	// resolve the studiohdr - if it still points to the non-_ncl
	// original, only the original model's sequences are found and
	// the _ncl-extra sequences are never selected.
	if (G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled() && pWeapon->GetWeaponID() == NECOLA_WEAPON_MELEE) {
		if(G::WeaponPoly.containsEntity(pWeapon->entindex())) {
			int nclIdx = pWeapon->m_iViewModelIndex();
			const model_t* nclModel = I::ModelInfo->GetModel(nclIdx);
			if (nclModel && strstr(I::ModelInfo->GetModelName(nclModel), "_ncl")) {
				if (pViewModel->m_nModelIndex() != nclIdx) {
					pViewModel->m_nModelIndex() = nclIdx;
				}
				if (pViewModel->GetModel() != nclModel) {
					pViewModel->SetModelInternalOffset(I::ModelInfo->GetModelName(nclModel));
				}
			}
		}
		
	}

	float currentTime = I::GlobalVars->curtime;
	float debounceWindow = F::SequenceModify::kDebounceWindow;
	if (F::SModify.locallyChosenAct == act && F::SModify.locallyChosenSeq != -1) {
		if (F::SModify.locallyApplied
				&& F::SModify.locallyChosenWeaponEntIdx == pThis->entindex()) {
			// Validate: during rapid weapon switches, WEAPON-CHANGE-PICK may have
			// used the server's sequence or picked from the OLD weapon's model before
			// the viewmodel updated.  The cached sequence could be invalid (act=-1)
			// or map to a different activity on the NEW model.  Only debounce if the
			// cached sequence genuinely matches the expected activity AND we are
			// within the debounce time window.
			//
			// The time check is critical: without it, consecutive same-activity
			// operations (e.g. melee push → push) would be permanently blocked
			// because locallyApplied stays true and cachedSeqAct always matches.
			// Within one action (~30ms burst of SetIdealActivity calls), the time
			// check blocks re-picks (prevents held-push twitching).  Between
			// actions (>0.15s apart), the time check passes, allowing a fresh
			// random pick for the new action.
			int cachedSeqAct = pViewModel->GetSequenceActivityOffset(F::SModify.locallyChosenSeq);
			if (cachedSeqAct == act && (currentTime - F::SModify.lastPickTime) < debounceWindow) {
				return;
			}
			if (cachedSeqAct != act && G::Vars.sequenceLog) spdlog::info("[SeqMod] SetIdealActivity: DEBOUNCE-STALE-MODEL{} entindex={} cachedSeq={} expectedAct={} actualAct={} weaponID={}", logSuffix, pThis->entindex(), F::SModify.locallyChosenSeq, act, cachedSeqAct, weaponID);
		}
		if ((currentTime - F::SModify.lastPickTime) < debounceWindow) {
			if (G::Vars.sequenceLog) spdlog::info("[SeqMod] SetIdealActivity: DEBOUNCE{} entindex={} activity={} locallyChosenSeq={} locallyChosenAct={} applied={} weaponID={}", logSuffix, pThis->entindex(), act, F::SModify.locallyChosenSeq, F::SModify.locallyChosenAct, F::SModify.locallyApplied, weaponID);
			return;
		}
	}

	// Anti-flicker: when a fallbackSeq is provided it is the engine's already-chosen
	// sequence (captured by SWS::Detour via insideSetIdealActivityPickedSeq).  Using it
	// directly avoids a second independent SelectRandomSequence call that could return a
	// different variant than what the engine started playing, which would cause a
	// mismatch between the local animation and the server-confirmed one (1-frame flicker).
	int newSeq;
	if (fallbackSeq != -1) {
		newSeq = fallbackSeq;
	} else {
		newSeq = pViewModel->SelectRandomSequence(act);
	}
	if (G::Vars.sequenceLog) spdlog::info("[SeqMod] SetIdealActivity: PICK{} entindex={} activity={} seq={} weaponID={}", logSuffix, pThis->entindex(), act, newSeq, weaponID);
	if (newSeq == -1) return;

	F::SModify.locallyChosenSeq = newSeq;
	F::SModify.locallyChosenAct = act;
	F::SModify.locallyChosenWeaponEntIdx = pThis->entindex();
	F::SModify.lastPickTime = currentTime;
	F::SModify.locallyApplied = false;
	// Invalidate parity and serverSeq caches so the old action's cached entry
	// cannot overwrite the new action's sequence.
	F::SModify.lastProcessedAnimParity = -1;
	F::SModify.animParityChosenSeq = -1;
	F::SModify.lastLayerPickServerSeq = -1;
	F::SModify.lastLayerPickAct       = -1;
	F::SModify.lastLayerPickSeq       = -1;
	F::SModify.locallyApplied = true;
	if (G::Vars.sequenceLog) spdlog::info("[SeqMod] SetIdealActivity: PICK-APPLIED{} entindex={} activity={} seq={} weaponID={}", logSuffix, pThis->entindex(), act, newSeq, weaponID);
}

bool __fastcall BaseCombatWeapon::SetIdealActivity::Detour(C_BaseCombatWeapon* pThis, void* edx, int a2)
{
	// ADS: Activity重定向 — redirect a2 to the ADS activity before calling the original
	// SetIdealActivity, so that the engine writes the ADS sequence to the viewmodel instead
	// of normalFireSeq/normalPushSeq.  Without this, CBaseCombatWeapon::SetIdealActivity
	// internally calls SendViewModelMatchingSequence on the viewmodel with the normal sequence,
	// writing it to m_nLayerSequence and causing 1–3 frames of flicker before the server
	// packet arrives and HookedLayerSequence corrects it.  Redirecting a2 to the ADS activity
	// causes original SIA to fail silently (weapon model lacks the ADS activity), so it never
	// writes normalFireSeq/normalPushSeq.  A pre-recorded ADS sequence is stored in
	// locallyChosenSeq for HLS/HAP LOCAL-REUSE so the server packet is handled correctly.
	//
	// After the original SIA call we also call SendViewModelAnim(locallyChosenSeq) to
	// guarantee m_nLayerSequence holds exactly the sequence that RecordLocalChoice stored:
	//  • For Necola custom ADS activities (>= 2001): the original SIA's internal
	//    SelectWeightedSequence returns -1 (engine doesn't know activity 2001), so SIA fails
	//    silently and m_nLayerSequence is never updated locally.  The animation only starts
	//    when the server packet arrives — visible as a delayed start / flicker.
	//  • For engine-native ADS activities (< 2001): the original SIA's SWS independently
	//    picks a random variant that may differ from the one RecordLocalChoice stored.
	//    LOCAL-REUSE in HookedLayerSequence then writes the stored seq, restarting the
	//    already-playing (different variant) animation — 1-frame flicker.
	int adsOrigAct = -1;                    // original activity before ADS redirect (used post-call)
	C_TerrorWeapon* pAdsWeaponForPostCall = nullptr;  // weapon for post-call SendViewModelAnim
	if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()
			&& G::Util.isNecolaActivity(a2)) {
		C_TerrorPlayer* pLocalAds = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
		if (pLocalAds && !pLocalAds->deadflag()) {
			C_TerrorWeapon* pWeaponAds = pLocalAds->GetActiveWeapon()->As<C_TerrorWeapon*>();
			if (pWeaponAds && pWeaponAds->entindex() == pThis->entindex()) {
				int origAct = a2;
				int adsAct = F::AdsMgr.GetAdsRemappedActivity(a2);
				if (adsAct != -1) {
					a2 = adsAct;
					C_BaseViewModel* pVMAds = pLocalAds->m_hViewModel()->As<C_BaseViewModel*>();
					if (pVMAds) {
						C_BaseAnimating* pAnimAds = pVMAds->GetBaseAnimating();
						if (pAnimAds) {
							int adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnimAds, adsAct);
							if (adsSeq == -1 && F::AdsMgr.IsMixedActive() && F::AdsMgr.IsAdsActive()) {
								int nonMixedAct = F::AdsMgr.GetNonMixedAdsRemappedActivity(origAct);
								if (nonMixedAct != -1 && nonMixedAct != adsAct)
									adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnimAds, nonMixedAct);
							}
							if (adsSeq != -1) {
								F::SModify.RecordLocalChoice(adsSeq, origAct, pWeaponAds->entindex(), I::GlobalVars->curtime);
								if (G::Vars.adsLog) spdlog::info("[ADS] SetIdealActivity: redirect {} -> {} seq={}", origAct, a2, adsSeq);
								// Hoist for post-call application (see SendViewModelAnim below)
								adsOrigAct            = origAct;
								pAdsWeaponForPostCall  = pWeaponAds;
							} else {
								if (G::Vars.adsLog) spdlog::info("[ADS] SetIdealActivity: redirect {} -> {} (no ADS seq found)", origAct, a2);
								// No ADS animation for this activity.  For shove/reload actions,
								// exit ADS immediately and restore the original activity so the
								// normal (non-ADS) path handles the action.  Without this:
								//   â¢ locallyChosenSeq/Act remain at the previous fire values,
								//     causing STALE-SKIP in HAP to apply the fire animation to
								//     the shove (Bug 2).
								//   â¢ ADS is never exited, so the shove plays in ADS posture
								//     with the wrong animation (Bug 3).
								if (G::Util.IsReloadOrMeleeActivity(origAct)) {
									if (G::Vars.adsLog) spdlog::info("[ADS] SetIdealActivity: SilentExitADS for no-ADS action origAct={}", origAct);
									F::AdsMgr.SilentExitADS();
									a2 = origAct;  // restore so normal SIA path handles the action
								}
							}
						}
					}
				}
			}
		}
	}

	// Guard flag so SelectWeightedSequence::Detour knows not to do RECORD-LOCAL when
	// called internally by the original SetIdealActivity (this detour handles its own
	// sequence picking).  When a2 is NOT a Necola layer activity (e.g. ACT_VM_RELOAD=193)
	// but the original resolves to one (e.g. ACT_VM_RELOAD_LAYER=1264),
	// SelectWeightedSequence::Detour captures the result in insideSetIdealActivityPickedAct/Seq.
	F::SModify.insideSetIdealActivityPickedAct = -1;
	F::SModify.insideSetIdealActivityPickedSeq = -1;
	F::SModify.insideSetIdealActivity = true;
	bool ret = Func.Original<FN>()(pThis, edx, a2);
	F::SModify.insideSetIdealActivity = false;
	int insidePickedAct = F::SModify.insideSetIdealActivityPickedAct;
	int insidePickedSeq = F::SModify.insideSetIdealActivityPickedSeq;
	F::SModify.insideSetIdealActivityPickedAct = -1;
	F::SModify.insideSetIdealActivityPickedSeq = -1;

	if (G::Vars.animSequenceModify) {
		if (G::Util.isNecolaActivity(a2)) {
			// Direct path: a2 is already a Necola layer activity (e.g. fire, deploy).
			// Pass insidePickedSeq when SWS::Detour captured the engine's actual pick
			// for this activity (including ADS-remapped sequences captured with the
			// anti-flicker fix in SWS::Detour).  ApplyIdealActivityPick will use it
			// directly instead of calling SelectRandomSequence again, ensuring the
			// locally-started animation and the server-confirmed one use the same
			// sequence variant.
			int seqToUse = (insidePickedAct == a2 && insidePickedSeq != -1) ? insidePickedSeq : -1;
			// ADS fix: when ADS/MIXED is active and this activity would be remapped, look up
			// the ADS sequence to use as seqToUse.  Without this, when insidePickedSeq is -1,
			// ApplyIdealActivityPick falls through to pViewModel->SelectRandomSequence(a2)
			// which returns a NORMAL (non-ADS) sequence.  This happens because
			// SelectWeightedSequence inside the original SetIdealActivity is called on the
			// weapon entity (not the viewmodel), so the CTerrorViewModel class-ID check in
			// SWS::Detour fails and insidePickedSeq stays -1.  The normal sequence then gets
			// stored in locallyChosenSeq, causing HookedLayerSequence/HookedAnimationParity
			// LOCAL-REUSE to apply the normal fire/shove animation while ADS is active.
			if (seqToUse == -1 && G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
				C_TerrorPlayer* pLocalAds = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if (pLocalAds && !pLocalAds->deadflag()) {
					C_TerrorWeapon* pWeaponAds = pLocalAds->GetActiveWeapon()->As<C_TerrorWeapon*>();
					if (pWeaponAds && pWeaponAds->entindex() == pThis->entindex()) {
						C_BaseViewModel* pVMAds = pLocalAds->m_hViewModel()->As<C_BaseViewModel*>();
						if (pVMAds) {
							int adsAct = F::AdsMgr.GetAdsRemappedActivity(a2);
							if (adsAct != -1) {
								C_BaseAnimating* pAnimAds = pVMAds->GetBaseAnimating();
								if (pAnimAds) {
									int adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnimAds, adsAct);
									// MIXED fallback: Mode 2 MIXED may have no MIXED ACT sequences;
									// fall back to non-MIXED ADS version.
									if (adsSeq == -1 && F::AdsMgr.IsMixedActive() && F::AdsMgr.IsAdsActive()) {
										int nonMixedAct = F::AdsMgr.GetNonMixedAdsRemappedActivity(a2);
										if (nonMixedAct != -1 && nonMixedAct != adsAct)
											adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnimAds, nonMixedAct);
									}
									if (adsSeq != -1) {
										seqToUse = adsSeq;
										if (G::Vars.adsLog) spdlog::info("[ADS] SetIdealActivity: ADS-SEQ-OVERRIDE act={} adsAct={} seq={}", a2, adsAct, seqToUse);
									}
								}
							}
						}
					}
				}
			}
			ApplyIdealActivityPick(pThis, a2, seqToUse, "");
		} else if (insidePickedAct != -1 && insidePickedSeq != -1
				&& G::Util.isNecolaActivity(insidePickedAct)) {
			// Resolved path: a2 is a raw activity (e.g. ACT_VM_RELOAD=193) that the
			// original call mapped to a Necola layer activity (e.g. ACT_VM_RELOAD_LAYER=1264).
			// Without handling this, locallyChosenAct would remain at the previous action
			// (e.g. fire=1252) and STALE-SKIP in HookedLayerSequence would block the
			// server's reload data, causing the fire animation to keep playing.
			ApplyIdealActivityPick(pThis, insidePickedAct, insidePickedSeq, " (resolved)");
		}
	}
	// ADS anti-flicker post-call: ensure m_nLayerSequence holds exactly the sequence that
	// RecordLocalChoice stored (locallyChosenSeq), so LOCAL-REUSE in HookedLayerSequence /
	// HookedAnimationParity writes the same value that is already playing — no animation
	// restart / flicker.  adsOrigAct is set above only when the ADS redirect ran and
	// RecordLocalChoice was invoked.  We use locallyChosenSeq (not the pre-captured adsSeq)
	// so that if RecordLocalChoice was debounced (e.g. SendWeaponAnim::Detour already
	// recorded an identical action a moment before), we still write the debounced value that
	// was actually stored.
	// FIX: dont use this code, cause error!!
	/*
	if (adsOrigAct != -1 && pAdsWeaponForPostCall != nullptr
			&& G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()
			&& F::SModify.locallyChosenAct == adsOrigAct
			&& F::SModify.locallyChosenSeq != -1
			&& F::SModify.locallyChosenWeaponEntIdx == pThis->entindex()) {
		if (G::Vars.adsLog) spdlog::info("[ADS] SetIdealActivity: anti-flicker SendViewModelAnim seq={} act={}", F::SModify.locallyChosenSeq, adsOrigAct);
		pAdsWeaponForPostCall->SendViewModelAnim(F::SModify.locallyChosenSeq);
	}
	*/
	return ret;
}


void BaseCombatWeapon::Init()
{
	
	//GetWpnData
	{
		using namespace GetWpnData;
		const FN pfGetWpnData = reinterpret_cast<FN>(U::Offsets.m_dwGetWpnData);
		if( pfGetWpnData ) {
			Func.Init(pfGetWpnData, &Detour);
		}
	}

	//GetWorldModel
	{
		using namespace GetWorldModel;
		const FN pfGetWorldModel = reinterpret_cast<FN>(U::Offsets.m_dwGetWorldModel);
		if( pfGetWorldModel ) {
			//Func.Init(pfGetWorldModel, &Detour);
		}
	}

	//GetViewModel
	{
		using namespace GetViewModel;
		const FN pfGetViewModel = reinterpret_cast<FN>(U::Offsets.m_dwGetViewModel);
		if( pfGetViewModel ) {
			//Func.Init(pfGetViewModel, &Detour);
		}
	}

	//FireBullet
	{
		using namespace FireBullet;
		const FN pfFireBullet = reinterpret_cast<FN>(U::Offsets.m_dwFireBullet);
		if( pfFireBullet ) {
			Func.Init(pfFireBullet, &Detour);
		}
	}

	//SendWeaponAnim
	{
		using namespace SendWeaponAnim;
		const FN pfSendWeaponAnim = reinterpret_cast<FN>(U::Offsets.m_dwSendWeaponAnim);
		if( pfSendWeaponAnim ) {
			Func.Init(pfSendWeaponAnim, &Detour);
		}
	}

	//SetIdealActivity
	{
		using namespace SetIdealActivity;
		const FN pfSetIdealActivity = reinterpret_cast<FN>(U::Offsets.m_dwSetIdealActivity);
		if( pfSetIdealActivity ) {
			Func.Init(pfSetIdealActivity, &Detour);
		}
	}


}
