#include "BaseAnimating.h"
#include <spdlog/spdlog.h>
#include "../../Vars.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"
#include "../../Feature/SequenceModify/SequenceModify.h"
#include "../../Feature/AdsSupport/AdsSupport.h"
#include "../../Feature/AdsSupport/EmptyReloadController.h"
#include "../../Feature/BodygroupFix/BodygroupFix.h"

using namespace Hooks;

namespace {

thread_local bool g_insideSelectWeightedSequenceDetour = false;

class ScopedSelectWeightedSequenceDetour final {
public:
	explicit ScopedSelectWeightedSequenceDetour(bool& active) : m_active(active) {
		m_active = true;
	}

	~ScopedSelectWeightedSequenceDetour() {
		m_active = false;
	}

	ScopedSelectWeightedSequenceDetour(
		const ScopedSelectWeightedSequenceDetour&) = delete;
	ScopedSelectWeightedSequenceDetour& operator=(
		const ScopedSelectWeightedSequenceDetour&) = delete;

private:
	bool& m_active;
};

} // namespace

static C_TerrorWeapon* ResolveModeCWeaponForLocalViewModel(
		C_BaseViewModel* viewModel) {
	if (!viewModel || !I::EngineClient || !I::ClientEntityList
			|| !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
		return nullptr;
	}
	auto* localEntity = I::ClientEntityList->GetClientEntity(
		I::EngineClient->GetLocalPlayer());
	C_TerrorPlayer* local = localEntity
		? localEntity->As<C_TerrorPlayer*>() : nullptr;
	auto* localViewModelEntity = local && !local->deadflag()
		? local->m_hViewModel().Get() : nullptr;
	C_BaseViewModel* localViewModel = localViewModelEntity
		? localViewModelEntity->As<C_BaseViewModel*>() : nullptr;
	if (localViewModel != viewModel) return nullptr;
	auto* activeEntity = local->GetActiveWeapon();
	auto* viewModelWeaponEntity = viewModel->m_hWeapon().Get();
	C_TerrorWeapon* active = activeEntity
		? activeEntity->As<C_TerrorWeapon*>() : nullptr;
	C_TerrorWeapon* viewModelWeapon = viewModelWeaponEntity
		? viewModelWeaponEntity->As<C_TerrorWeapon*>() : nullptr;
	return active && active == viewModelWeapon ? active : nullptr;
}


void __fastcall BaseAnimating::SetSequence::Detour(C_BaseAnimating* pThis, void* edx, int nSequence)
{
	if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
		if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
				if (viewModel && viewModel->entindex() == pThis->entindex()) {
					// ADS/MIXED激活时，将引擎写入的任何序列覆盖为ADS/MIXED对应的IDLE序列，
					// 确保骨骼缓存始终保持ADS/MIXED姿态，弹道粒子附件查询返回正确的ADS枪口坐标。
					int targetSeq = -1;
					if (F::AdsMgr.IsMixedActive()) {
						targetSeq = F::AdsMgr.GetMixedIdleSeq();
						if (targetSeq == -1) targetSeq = F::AdsMgr.GetAdsIdleSeq();
					} else {
						targetSeq = F::AdsMgr.GetAdsIdleSeq();
					}
					if (targetSeq != -1) {
						Func.Original<FN>()(pThis, edx, targetSeq);
						return;
					}
				}
			}
		}
	}
	Func.Original<FN>()(pThis, edx, nSequence);
}


int __cdecl BaseAnimating::RecvProxySequenceViewModel::Detour(CRecvProxyData* pDataConst, void* pStruct, void* pOut)
{
	CRecvProxyData* pData = const_cast<CRecvProxyData*>(pDataConst);

	// This direct ViewModel sequence proxy is separate from SequenceModify's
	// layer/parity proxies. Observe its original server activity for Mode C too,
	// while leaving the proxy value untouched.
	if (G::Vars.enableAdsSupport && F::AdsMgr.IsModeCSession()
			&& I::EngineClient && I::ClientEntityList
			&& I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
		auto* viewModel = reinterpret_cast<C_BaseViewModel*>(pStruct);
		auto* localEntity = I::ClientEntityList->GetClientEntity(
			I::EngineClient->GetLocalPlayer());
		C_TerrorPlayer* local = localEntity
			? localEntity->As<C_TerrorPlayer*>() : nullptr;
		auto* localViewModelEntity = local && !local->deadflag()
			? local->m_hViewModel().Get() : nullptr;
		C_BaseViewModel* localViewModel = localViewModelEntity
			? localViewModelEntity->As<C_BaseViewModel*>() : nullptr;
		if (viewModel && viewModel == localViewModel) {
			C_BaseAnimating* anim = viewModel->GetBaseAnimating();
			const int activity = anim
				? anim->GetSequenceActivityOffset(pData->m_Value.m_Int) : -1;
			C_TerrorWeapon* weapon = ResolveModeCWeaponForLocalViewModel(viewModel);
			if (weapon && activity != -1)
				F::AdsMgr.ObserveModeCWeaponActivity(weapon, activity);
		}
	}

	// ADS/MIXED: 武器entindex校验——若当前武器与ADS缓存的武器不匹配，静默退出ADS/MIXED
	// 同时检测手枪单持/双持状态变化（共享同一entindex/ClassID）
	if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
		if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if (pWeapon) {
					if (pWeapon->entindex() != F::AdsMgr.GetCachedWeaponEntIdx()) {
						if (G::Vars.adsLog) spdlog::info("[ADS] RecvProxySeqVM: weapon mismatch (active={} cached={}), SilentExitADS", pWeapon->entindex(), F::AdsMgr.GetCachedWeaponEntIdx());
						F::AdsMgr.SavePreservedAdsForCachedWeapon();
						F::AdsMgr.SilentExitADS();
					} else if (pWeapon->GetWeaponID() == WEAPON_PISTOL && pWeapon->IsDualWielding() != F::AdsMgr.GetCachedIsDualPistol()) {
						if (G::Vars.adsLog) spdlog::info("[ADS] RecvProxySeqVM: pistol dual state changed, SilentExitADS");
						F::AdsMgr.SavePreservedAdsForCachedWeapon();
						F::AdsMgr.SilentExitADS();
					}
					// ADS/MIXED激活时，服务端下发的viewModel序列覆盖为ADS/MIXED对应的IDLE序列，
					// 防止服务端fire_seq写入viewModel->m_nSequence后触发骨骼缓存失效到非ADS姿态。
					if (F::AdsMgr.NeedsRemapping()) {
						int targetSeq = -1;
						if (F::AdsMgr.IsMixedActive()) {
							targetSeq = F::AdsMgr.GetMixedIdleSeq();
							if (targetSeq == -1) targetSeq = F::AdsMgr.GetAdsIdleSeq();
						} else {
							targetSeq = F::AdsMgr.GetAdsIdleSeq();
						}
						if (targetSeq != -1) {
							CRecvProxyData modifiedData = *pData;
							modifiedData.m_Value.m_Int = targetSeq;
							return Func.Original<FN>()(&modifiedData, pStruct, pOut);
						}
					}
				}
			}
		}
	}
	return Func.Original<FN>()(pDataConst, pStruct, pOut);
}

int __cdecl BaseAnimating::RecvProxySequence::Detour(CRecvProxyData* pDataConst, void* pStruct, void* pOut)
{
	CRecvProxyData* pData = const_cast<CRecvProxyData*>(pDataConst);
	return Func.Original<FN>()(pData, pStruct, pOut);
}

int __cdecl BaseAnimating::RecvProxySequenceChanged::Detour(CRecvProxyData* pDataConst, void* pStruct, void* pOut)
{
	CRecvProxyData* pData = const_cast<CRecvProxyData*>(pDataConst);

	// spdlog::info("CBaseAnimating RecvProxySequenceChanged-> sequence[{}] ", pData->m_Value.m_Int);
	return Func.Original<FN>()(pData, pStruct, pOut);
}

int __fastcall BaseAnimating::SelectWeightedSequence::Detour(C_BaseAnimating* pThis, void* edx, int activity) {
	// SelectRandomSequence may fall back to the engine entry point when the raw
	// studio header cannot enumerate the requested activity. That entry point is
	// this hook target. Nested calls must use the MinHook trampoline directly or
	// the fallback recursively re-enters this detour until the thread stack is
	// exhausted.
	if (g_insideSelectWeightedSequenceDetour) {
		return Func.Original<FN>()(pThis, edx, activity);
	}
	ScopedSelectWeightedSequenceDetour detourGuard(
		g_insideSelectWeightedSequenceDetour);

	bool polyModelReady = true;
	bool isLocalViewModel = false;
	C_BaseViewModel* localViewModel = nullptr;
	ClientClass* pClass = pThis ? pThis->GetClientClass() : nullptr;
	if (pClass && pClass->m_ClassID == CTerrorViewModel) {
		C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
		C_BaseViewModel* pLocalVM = pLocal ? pLocal->m_hViewModel()->As<C_BaseViewModel*>() : nullptr;
		isLocalViewModel = pLocalVM && pLocalVM->entindex() == pThis->entindex();
		if (pLocalVM && pLocalVM->GetBaseAnimating() == pThis)
			localViewModel = pLocalVM;
	}
	if (G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()
		&& isLocalViewModel) {
		// ADS sequence lookup must use the model selected by ModPoly.  During a
		// weapon-switch model race, defer to the original path instead of selecting
		// an index from the previous model's sequence table.
		polyModelReady = F::Polymorphism.SyncViewModelToActiveWeapon();
	}
	if (G::Vars.enableAdsSupport && isLocalViewModel
			&& F::AdsMgr.IsModeCSession()) {
		C_TerrorWeapon* weapon = ResolveModeCWeaponForLocalViewModel(localViewModel);
		if (weapon) F::AdsMgr.ObserveModeCWeaponActivity(weapon, activity);
	}

	C_TerrorWeapon* emptyReloadWeapon = isLocalViewModel
		? ResolveModeCWeaponForLocalViewModel(localViewModel) : nullptr;
	if (emptyReloadWeapon) {
		F::EmptyReloadMgr.ObserveActivity(emptyReloadWeapon, activity);
		if (polyModelReady) {
			F::EmptyReloadChoice emptyReloadChoice;
			if (F::EmptyReloadMgr.TryResolve(localViewModel,
					emptyReloadWeapon, activity, emptyReloadChoice)) {
				if (F::SModify.insideSetIdealActivity) {
					F::SModify.insideSetIdealActivityPickedAct =
						emptyReloadChoice.sourceActivity;
					F::SModify.insideSetIdealActivityPickedSeq =
						emptyReloadChoice.selectedSequence;
					F::SModify.insideSetIdealActivityPickedByNecola = true;
				} else if (G::Vars.animSequenceModify && I::GlobalVars) {
					F::SModify.RecordLocalChoice(
						emptyReloadChoice.selectedSequence,
						emptyReloadChoice.sourceActivity,
						emptyReloadWeapon->entindex(),
						I::GlobalVars->curtime);
				}
				return emptyReloadChoice.selectedSequence;
			}
		}
	}

	// ADS: Activity重定向（捕获引擎直接调用SWS的场景，如近战推击）
	if (G::Vars.enableAdsSupport && F::AdsMgr.IsAdsActive()
		&& !F::AdsMgr.IsModeCSession()
		&& pThis->GetClientClass()->m_ClassID == CTerrorViewModel && polyModelReady) {
		int adsActivity = F::AdsMgr.GetAdsRemappedActivity(activity);
		if (adsActivity != -1) {
			// For Necola custom activities (>= 2001), the engine's SelectWeightedSequence
			// cannot resolve them — use LookupRandomSequenceForActivity instead.
			int adsSeq = -1;
			if (adsActivity >= ACT_PRIMARY_VM_MELEE) {
				adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pThis, adsActivity);
			} else {
				adsSeq = Func.Original<FN>()(pThis, edx, adsActivity);
			}
			if (adsSeq != -1) {
				if (G::Vars.adsLog) spdlog::info("[ADS] SWS remap: {} -> {} -> seq={}", activity, adsActivity, adsSeq);
				// Anti-flicker: pre-record the chosen ADS sequence so that
				// HookedLayerSequence/AnimationParity/NewSequenceParity can use
				// LOCAL-REUSE instead of picking a fresh random when the server
				// confirms the action.  Without this, each proxy independently picks
				// a new random ADS variant that may differ from what the engine started
				// playing, causing an animation restart (visible flicker).
				if (F::SModify.insideSetIdealActivity) {
					// Inside SetIdealActivity: capture so ApplyIdealActivityPick
					// can use this exact sequence via the seqToUse parameter
					// (avoids a second independent SelectRandomSequence call).
					F::SModify.insideSetIdealActivityPickedAct = activity;
					F::SModify.insideSetIdealActivityPickedSeq = adsSeq;
				} else if (G::Vars.animSequenceModify && activity != ACT_VM_IDLE) {
					// Direct SWS path (not inside SetIdealActivity): record directly.
					C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if (pLocal && !pLocal->deadflag()) {
						C_BaseViewModel* pLocalVM = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
						if (pLocalVM && pLocalVM->entindex() == pThis->entindex()) {
							C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
							if (pWeapon) {
								float currentTime = I::GlobalVars->curtime;
								F::SModify.RecordLocalChoice(adsSeq, activity, pWeapon->entindex(), currentTime);
								if (G::Vars.adsLog) spdlog::info("[ADS] SWS RECORD-LOCAL: activity={} -> adsSeq={}", activity, adsSeq);
							}
						}
					}
				}
				return adsSeq;
			}
			// MIXED fallback: if MIXED is active and MIXED remap failed (Mode 2 MIXED has
			// no MIXED ACT sequences), try the non-MIXED ADS version before exiting ADS.
			if (F::AdsMgr.IsMixedActive()) {
				int nonMixedAct = F::AdsMgr.GetNonMixedAdsRemappedActivity(activity);
				if (nonMixedAct != -1 && nonMixedAct != adsActivity) {
					int fallbackSeq = -1;
					if (nonMixedAct >= ACT_PRIMARY_VM_MELEE) {
						fallbackSeq = F::AdsSupport::LookupRandomSequenceForActivity(pThis, nonMixedAct);
					} else {
						fallbackSeq = Func.Original<FN>()(pThis, edx, nonMixedAct);
					}
					if (fallbackSeq != -1) {
						if (G::Vars.adsLog) spdlog::info("[ADS] SWS remap: MIXED fallback {} -> {} -> seq={}", activity, nonMixedAct, fallbackSeq);
						// Same anti-flicker recording for the MIXED fallback path.
						if (F::SModify.insideSetIdealActivity) {
							F::SModify.insideSetIdealActivityPickedAct = activity;
							F::SModify.insideSetIdealActivityPickedSeq = fallbackSeq;
						} else if (G::Vars.animSequenceModify && activity != ACT_VM_IDLE) {
							C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
							if (pLocal && !pLocal->deadflag()) {
								C_BaseViewModel* pLocalVM = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
								if (pLocalVM && pLocalVM->entindex() == pThis->entindex()) {
									C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
									if (pWeapon) {
										float currentTime = I::GlobalVars->curtime;
										F::SModify.RecordLocalChoice(fallbackSeq, activity, pWeapon->entindex(), currentTime);
										if (G::Vars.adsLog) spdlog::info("[ADS] SWS RECORD-LOCAL (MIXED fallback): activity={} -> seq={}", activity, fallbackSeq);
									}
								}
							}
						}
						return fallbackSeq;
					}
				}
			}
			// ADS activity在当前武器模型上不存在，静默退出机瞄
			if (G::Vars.adsLog) spdlog::info("[ADS] SWS remap failed: adsActivity={} not found, exiting ADS", adsActivity);
			F::AdsMgr.SilentExitADS();
		}
	}

	
	if(pThis->IsBaseCombatWeapon() && activity >= ACT_PRIMARY_VM_MELEE) {
		return -1;
		// seq = pThis->LookupRandomSequenceByActivityName();
		// spdlog::info("[SelectWeightedSequence] activity {}  seq {}", activity, seq);
		// spdlog::info("[SelectWeightedSequence] m_ClassID is CTerrorViewModel {}  ", pThis->GetClientClass()->m_ClassID == CTerrorViewModel);
	}

	int seq = Func.Original<FN>()(pThis, edx, activity);
	/*
	if (pThis->GetClientClass()->m_ClassID == CTerrorViewModel && activity != ACT_VM_IDLE && G::Vars.sequenceLog) {
		spdlog::info("[SeqMod] SelectWeightedSequence: classID={} activity={} -> seq={}", pThis->GetClientClass()->m_ClassID, activity, seq);
	}
	*/
	// For actions that bypass SetIdealActivity / SendWeaponAnim (e.g. melee weapon
	// pushes using ACT_VM_SECONDARYATTACK_LAYER), the engine calls
	// SelectWeightedSequence directly on the viewmodel.  The engine's natural
	// prediction-seeded randomization can repeatedly return the first sequence
	// even when multiple candidates have equal weight.
	//
	// Problem: when the server's network update arrives later, HookedLayerSequence
	// enters FRESH-PICK (because no locallyChosenSeq was set — SetIdealActivity
	// never ran) and calls SelectRandomSequence independently, which can disagree
	// with the sequence already started locally and restart the animation.
	//
	// Fix: choose with Necola's independent RNG once per action and record that
	// exact value so HookedLayerSequence enters LOCAL-REUSE instead of FRESH-PICK.
	//
	// IMPORTANT: skip recording when insideSetIdealActivity is true — in that case,
	// SetIdealActivity has its own sequence-picking + ForceApply logic.
	// EXCEPTION: when the activity IS a Necola layer activity but the SetIdealActivity
	// a2 was NOT (e.g. ACT_VM_RELOAD=193 → ACT_VM_RELOAD_LAYER=1264), capture the
	// pick in insideSetIdealActivityPickedAct/Seq so SetIdealActivity::Detour can
	// handle it after the original call returns.
	if (G::Vars.animSequenceModify && polyModelReady && seq != -1
		&& pThis->GetClientClass()->m_ClassID == CTerrorViewModel
		&& activity != ACT_VM_IDLE
		&& G::Util.isNecolaActivity(activity)) {
		if (F::SModify.insideSetIdealActivity) {
			// The engine's weighted selector is prediction-seeded and can repeatedly
			// return the first equal-weight sequence.  Select once with Necola's RNG
			// at the action boundary, then return the cached result for repeated SIA
			// calls inside the 0.15 s burst.  Returning our pick here lets the original
			// SetIdealActivity start the same sequence that the network proxies reuse,
			// so fairness does not reintroduce a one-frame correction/flicker.
			bool pickedByNecola = false;
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_BaseViewModel* pLocalVM = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
				if (pLocalVM && pLocalVM->entindex() == pThis->entindex()) {
					C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					if (pWeapon) {
						int weaponID = pWeapon->GetWeaponID();
						if (weaponID == NECOLA_WEAPON_MELEE) {
							const model_t* model = I::ModelInfo->GetModel(pWeapon->m_iViewModelIndex());
							if (model) {
								weaponID = G::Util.getWeaponIDWithViewModelSubtype(I::ModelInfo->GetModelName(model));
							}
						}
						if (weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
							weaponID = NECOLA_WEAPON_PISTOL_DUAL;
						}
						if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID)
								&& !F::SequenceModify::ShouldSkipActivity(weaponID, activity)
								&& F::SequenceModify::IsMeleeRandomActivity(activity)
								&& pThis->CanEnumerateLocalSequences()) {
							const float currentTime = I::GlobalVars->curtime;
							int selectedSeq = -1;
							if (F::SModify.CanReuseLocalChoice(activity, pWeapon->entindex(), currentTime)) {
								selectedSeq = F::SModify.locallyChosenSeq;
							} else {
								selectedSeq = pThis->SelectRandomSequence(activity);
							}
							if (selectedSeq != -1) {
								seq = selectedSeq;
								pickedByNecola = true;
							}
						}
					}
				}
			}
			F::SModify.insideSetIdealActivityPickedAct = activity;
			F::SModify.insideSetIdealActivityPickedSeq = seq;
			F::SModify.insideSetIdealActivityPickedByNecola = pickedByNecola;
			return seq;
		}

		C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
		if (pLocal && !pLocal->deadflag()) {
			C_BaseViewModel* pLocalVM = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
			if (pLocalVM && pLocalVM->entindex() == pThis->entindex()) {
				C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if (pWeapon) {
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
					if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID)
						&& !F::SequenceModify::ShouldSkipActivity(weaponID, activity)) {

						// Repeated calls in one action must return the already-playing
						// local choice.  At the next action boundary, use Necola's RNG
						// instead of the prediction-seeded engine result.
						float currentTime = I::GlobalVars->curtime;
						int selectedSeq = -1;
						const bool meleeRandomActivity =
							F::SequenceModify::IsMeleeRandomActivity(activity);
						if (meleeRandomActivity && pThis->CanEnumerateLocalSequences()) {
							if (F::SModify.CanReuseLocalChoice(activity, pWeapon->entindex(), currentTime)) {
								F::SModify.TraceMeleeRngDebounce(pThis, pWeapon->entindex(), weaponID,
									activity, seq, F::SModify.locallyChosenSeq, "SWS_NECOLA_SELECT");
								return F::SModify.locallyChosenSeq;
							}
							selectedSeq = pThis->SelectRandomSequence(activity);
							if (selectedSeq != -1) {
								seq = selectedSeq;
							}
						} else if (!meleeRandomActivity
								&& F::SModify.locallyChosenAct == activity
								&& F::SModify.locallyChosenSeq != -1
								&& (currentTime - F::SModify.lastPickTime) < F::SequenceModify::kDebounceWindow) {
							return seq;
						}

						// Record the action-scoped pick so HookedLayerSequence
						// uses LOCAL-REUSE instead of FRESH-PICK.
						F::SModify.ResetAdsParityCoordination();
						F::SModify.locallyChosenSeq = seq;
						F::SModify.locallyChosenAct = activity;
						F::SModify.locallyChosenWeaponEntIdx = pWeapon->entindex();
						F::SModify.lastPickTime     = currentTime;
						F::SModify.locallyApplied   = true;
						// Invalidate the serverSeq cache: when the server re-uses the
						// same m_nLayerSequence value across consecutive same-action
						// pushes (delta compression), HookedLayerSequence's CACHED path
						// would return the previous push's sequence instead of LOCAL-REUSE
						// using the engine's fresh pick for this new push.  Clearing the
						// cache forces HookedLayerSequence to check LOCAL-REUSE first.
						F::SModify.lastLayerPickServerSeq = -1;
						F::SModify.lastLayerPickAct       = -1;
						F::SModify.lastLayerPickSeq       = -1;
						// Also invalidate the parity cache: the old cached sequence
						// belongs to the previous action and must not overwrite the
						// engine's new pick via CACHED-PARITY in HookedAnimationParity.
						F::SModify.lastProcessedAnimParity = -1;
						F::SModify.animParityChosenSeq = -1;
						F::SModify.TraceMeleeRngDraw(pThis, pWeapon->entindex(), weaponID,
							activity, seq, selectedSeq != -1 ? "SWS_NECOLA_SELECT" : "SWS_ENGINE_FALLBACK");
						if (G::Vars.sequenceLog) spdlog::info("[SeqMod] SelectWeightedSequence: RECORD-LOCAL activity={} seq={} weaponID={}", activity, seq, weaponID);
					}
				}
			}
		}
	}

	return seq;
}


int __fastcall BaseAnimating::FireEvent::Detour(C_BaseAnimating* pThis, void* edx, int a2, int a3, int a4, const char* options) {
	
	// AE_CL_BODYGROUP_SET_VALUE (37): intercept on ViewModel to fix engine bug.
	// The engine's native handler for this event doesn't work in L4D2, so we cache the
	// groupName + groupValue and apply via SetBodygroup in BodygroupFix::FrameUpdate.
	// This is always-on (no G::Vars switch) to fix the engine bug for all weapons.
	if (a4 == 37 && options && options[0] != '\0'
		&& pThis->GetClientClass()->m_ClassID == CTerrorViewModel
		&& pThis->IsViewModel()) {
		if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				// Parse options: "groupName groupValue" (e.g. "knife 1")
				char buf[80];
				snprintf(buf, sizeof(buf), "%s", options);
				char* space = strchr(buf, ' ');
				if (space) {
					*space = '\0';
					const char* groupName = buf;
					char* endPtr = nullptr;
					long groupValue = strtol(space + 1, &endPtr, 10);
					if (endPtr != space + 1) {  // strtol parsed at least one digit
						F::BodygroupFix.OnBodygroupEvent(groupName, static_cast<int>(groupValue));
						if (G::Vars.adsLog) spdlog::info("[BodygroupFix] FireEvent: AE_CL_BODYGROUP_SET_VALUE intercepted '{}' value={}", groupName, groupValue);
					}
				}
			}
		}
		
	}

	// AE_CL_BODYGROUP_SET_VALUE_CMODEL_WPN (38): custom Necola event for QC-driven client commands.
	// Unused by the engine natively, so Necola repurposes it.
	// options format: "varName value"
	//   value == "init"      → ClientCmd("setinfo varName 0")
	//   value is +N or -N   → ClientCmd("incrementvar varName 0 10000 value")
	//   value is positive int → ClientCmd("setinfo varName value")
	// Requires the local player to be alive.
	if (a4 == 38 && options && options[0] != '\0'
		&& pThis->GetClientClass()->m_ClassID == CTerrorViewModel
		&& pThis->IsViewModel()) {
		if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				char buf[80];
				snprintf(buf, sizeof(buf), "%s", options);
				char* space = strchr(buf, ' ');
				if (space) {
					*space = '\0';
					const char* str1 = buf;
					const char* str2 = space + 1;
					char cmd[80];
					char cmdTime[128];
					snprintf(cmdTime, sizeof(cmdTime), "%s %f", G::Util.STATU_TIME, I::GlobalVars->curtime);
					if (strcmp(str2, "init") == 0) {
						snprintf(cmd, sizeof(cmd), "%s 0", str1);
						I::EngineClient->ClientCmd(cmd);
					} else if (str2[0] == '+' || str2[0] == '-') {
						// +N or -N: incrementvar; validate digits but pass str2 as-is
						char* endPtr = nullptr;
						long signedVal = strtol(str2 + 1, &endPtr, 10);
						(void)signedVal;
						if (endPtr != str2 + 1 && *endPtr == '\0') {
							snprintf(cmd, sizeof(cmd), "incrementvar %s 0 10000 %s", str1, str2);
							G::Util.setConvar(cmd);
							I::EngineClient->ClientCmd(cmdTime);
						}
					} else {	
						// positive integer
						char* endPtr = nullptr;
						long val = strtol(str2, &endPtr, 10);
						if (endPtr != str2 && *endPtr == '\0' && val > 0) {
							snprintf(cmd, sizeof(cmd), "%s %ld", str1, val);
							I::EngineClient->ClientCmd(cmd);
							I::EngineClient->ClientCmd(cmdTime);
						}
					}
					
				}
			}
		}
	}

	if (G::Vars.enableAdsSupport && F::AdsMgr.IsAdsActive()) {
		if( a4 == 15 && options && options[0] != '\0' && pThis->GetClientClass()->m_ClassID == CTerrorViewModel && pThis->IsViewModel()) {
			char buf[80];
			snprintf(buf, sizeof(buf), "%s", options);
			char* space = strchr(buf, ' ');
			//spdlog::debug("[Sound] FireEvent-> AE_CL_PLAYSOUND options:[{}]", options);
			if ( I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if (pLocal && !pLocal->deadflag()) {
					C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
					if (pWeapon) {
						int weaponID = pWeapon->GetWeaponID();
						// SMG, Shotgun, Rifle, Sniper, MG — grenade launcher excluded
						bool isSupportedWeapon = (
							weaponID == NECOLA_WEAPON_UZI || weaponID == NECOLA_WEAPON_MAC10 || weaponID == NECOLA_WEAPON_MP5 ||
							weaponID == NECOLA_WEAPON_PUMP_SHOTGUN || weaponID == NECOLA_WEAPON_AUTO_SHOTGUN ||
							weaponID == NECOLA_WEAPON_CHROME_SHOTGUN || weaponID == NECOLA_WEAPON_SPAS ||
							weaponID == NECOLA_WEAPON_M16A1 || weaponID == NECOLA_WEAPON_SCAR ||
							weaponID == NECOLA_WEAPON_AK47 || weaponID == NECOLA_WEAPON_SSG552 ||
							weaponID == NECOLA_WEAPON_HUNTING_RIFLE || weaponID == NECOLA_WEAPON_MILITARY_SNIPER ||
							weaponID == NECOLA_WEAPON_AWP || weaponID == NECOLA_WEAPON_SCOUT ||
							weaponID == NECOLA_WEAPON_M60
						);
						//spdlog::info("BaseCombatWeapon FireBullet m_flNextPrimaryAttack[{}] m_flNextSecondaryAttack[{}] curtime[{}]", pWeapon->m_flNextPrimaryAttack(), pWeapon->m_flNextSecondaryAttack(), I::GlobalVars->curtime);
						if(isSupportedWeapon) {
							bool flag1 = pWeapon->m_flNextPrimaryAttack() - pWeapon->m_flNextSecondaryAttack() > 0.01 &&
							(pWeapon->m_flNextSecondaryAttack() > (I::GlobalVars->curtime + 0.7f));
							bool flag2 = pWeapon->m_flNextPrimaryAttack() - pWeapon->m_flNextSecondaryAttack() > 0.1 &&
							(pWeapon->m_flNextSecondaryAttack() < (I::GlobalVars->curtime + 0.1f));

							if(pWeapon->CanSecondaryAttack() || flag1 || flag2) {
								if (pWeapon->m_upgradeBitVec() == 1) {
									if(!strstr(options, "Incendiary")) {
										char newOptions[80];
										snprintf(newOptions, sizeof(newOptions), "%sIncendiary", options);
										//spdlog::debug("[Sound] FireEvent-> AE_CL_PLAYSOUND newOptions:[{}]", newOptions);
										return Func.Original<FN>()(pThis, edx, a2, a3, a4, newOptions);
									}
								}
							} else {
								return 0;
							}
						}
						
						
					}
				}
			}
		}
	}
	
	if(G::Vars.shootingParticlesFXChange) {
		if(pThis->GetClientClass()->m_ClassID == CTerrorViewModel) {
			if(pThis->IsViewModel()) {
				if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
					C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if( pLocal && !pLocal->deadflag()) {
						C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
						if(pWeapon) {
							int weaponID = pWeapon->GetWeaponID();
							int sequence = pThis->As<C_BaseViewModel*>()->m_nLayerSequence();
							int activity = pThis->GetSequenceActivityOffset(sequence);
							if( activity == ACT_VM_PRIMARYATTACK_LAYER || activity == ACT_VM_SECONDARYATTACK_LAYER || activity == ACT_VM_SHOOT_SNIPER_LAYER ) {
								if(G::Util.isTracerChangerSupportWeaponID(weaponID)) {
									// spdlog::info("CBaseAnimating FireEvent-> entindex[{}] weaponID[{}] a4[{}]", pThis->entindex(), weaponID, a4);
									if(weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
										weaponID = NECOLA_WEAPON_PISTOL_DUAL;
									}
									if(!G::Particle.isEmptyCustomQcMuzzle(pWeapon->m_iViewModelIndex()) || G::Particle.hasMuzzleConfig(weaponID) || (G::Particle.hasMuzzleConfig(NECOLA_WEAPON_PISTOL) && weaponID == NECOLA_WEAPON_PISTOL_DUAL)) {
										
										// int iAttachment = -1;
										// iAttachment = pThis->LookupAttachment("muzzle_flash");

										// AE_MUZZLEFLASH 21
										if( a4 == 21) {
											if(weaponID != NECOLA_WEAPON_AUTO_SHOTGUN && weaponID != NECOLA_WEAPON_SPAS && weaponID != NECOLA_WEAPON_CHROME_SHOTGUN && weaponID != NECOLA_WEAPON_PUMP_SHOTGUN ) {
												// spdlog::debug("[ParticlesFXChange]CBaseAnimating FireEvent-> Block AE_MUZZLEFLASH"  );
												return 0;
											}
										}
										// AE_CL_CREATE_PARTICLE 32
										else if( a4 == 32 ) {
											if(strstr(options, "follow_attachment muzzle_flash") && !strstr(options, "smoke")) {
												// spdlog::debug("[ParticlesFXChange]CBaseAnimating FireEvent-> BLOCK AE_CL_CREATE_PARTICLE options:[{}]", options);
												return 0;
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
	
	
	return Func.Original<FN>()(pThis, edx, a2, a3, a4, options);
}


int __fastcall BaseAnimating::DoAnimationEvent::Detour(C_BaseAnimating* pThis, void* edx, CStudioHdr* pStudio) {
	if(pThis->IsViewModel()) {
		if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			auto* pLocalEnt = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
			C_TerrorPlayer* pLocal = pLocalEnt ? pLocalEnt->As<C_TerrorPlayer*>() : nullptr;
			/*
			if( pLocal && !pLocal->deadflag()) {
				spdlog::info("CBaseAnimating DoAnimationEvent-> Class[{}]",  pThis->GetClientClass()->m_pNetworkName);
			}
			*/
		}
	}

	return Func.Original<FN>()(pThis, edx, pStudio);
}
	
int __fastcall BaseAnimating::ParticlePropCreate::Detour(void* pThis, void* edx, const char* pszParticleName, int iAttachType, int iAttachmentPoint, int a5, int a6, int a7, int vecOffsetMatrix) {
	// std::cout << "ParticlePropCreate: " << pThis << std::endl;
	// spdlog::info("CBaseAnimating ParticlePropCreate->pThis [index:{}]  pszParticleName[{}] iAttachType[{}] iAttachmentPoint[{}]", pThis->entindex(), pszParticleName, iAttachType, iAttachmentPoint);
	return Func.Original<FN>()(pThis, edx, pszParticleName, iAttachType, iAttachmentPoint, a5, a6, a7, vecOffsetMatrix);
}

// int __fastcall BaseAnimating::FireEvent2::Detour(C_BaseAnimating* pThis, void* edx, int a2, int a3, int a4, const char* options) {

// 	spdlog::info("CBaseAnimating FireEvent2-> Class[{}] a4[{}] option[{}]",  pThis->GetClientClass()->m_pNetworkName, a4, options);
// 	return Func.Original<FN>()(pThis, edx, a2, a3, a4, options);
// }


int __fastcall BaseAnimating::FindTransitionSequence::Detour(C_BaseAnimating* pThis, void* edx, int a2, int a3, int a4) {
	// std::cout << "ParticlePropCreate: " << pThis << std::endl;

	
	int ret = Func.Original<FN>()(pThis, edx, a2, a3, a4);
	/*;
	if(pThis->IsBaseCombatWeapon()) {
		spdlog::info("BaseAnimating FindTransitionSequence->pThis a2:[{}]  a3:[{}]  ret:[{}] ", a2, a3, ret);
	}
	*/
	return ret;
}


void BaseAnimating::Init()
{
	{
		using namespace SetSequence;
		const FN pfSetSequence = reinterpret_cast<FN>(U::Offsets.m_dwSetSequence);
		if( pfSetSequence ) {
			Func.Init(pfSetSequence, &Detour);
		}
	}

	{
		using namespace RecvProxySequenceViewModel;
		const FN pfRecvProxySequenceViewModel = reinterpret_cast<FN>(U::Offsets.m_dwRecvProxySequenceViewModel);
		if( pfRecvProxySequenceViewModel ) {
			Func.Init(pfRecvProxySequenceViewModel, &Detour);
		}
	}

	{
		using namespace RecvProxySequence;
		const FN pfRecvProxySequence = reinterpret_cast<FN>(U::Offsets.m_dwRecvProxySequence);
		if( pfRecvProxySequence ) {
			// ADS logic moved to RecvProxySequenceViewModel; RecvProxySequence not needed
			// Func.Init(pfRecvProxySequence, &Detour);
		}
	}

	{
		using namespace RecvProxySequenceChanged;
		const FN pfRecvProxySequenceChanged = reinterpret_cast<FN>(U::Offsets.m_dwRecvProxySequenceChanged);
		if( pfRecvProxySequenceChanged ) {
			// Func.Init(pfRecvProxySequenceChanged, &Detour);
		}
	}

	{
		using namespace SelectWeightedSequence;
		const FN pfSelectWeightedSequence = reinterpret_cast<FN>(U::Offsets.m_dwSelectWeightedSequence);
		if( pfSelectWeightedSequence ) {
			Func.Init(pfSelectWeightedSequence, &Detour);
		}
	}

	{
		using namespace FireEvent;
		const FN pfFireEvent = reinterpret_cast<FN>(U::Offsets.m_dwFireEvent);
		if( pfFireEvent ) {
			Func.Init(pfFireEvent, &Detour);
		}
	}




	{
		using namespace DoAnimationEvent;
		const FN pfDoAnimationEvent = reinterpret_cast<FN>(U::Offsets.m_dwDoAnimationEvent);
		if( pfDoAnimationEvent ) {
			// Func.Init(pfDoAnimationEvent, &Detour);
		}
	}

	{
		using namespace ParticlePropCreate;
		const FN pfParticlePropCreate = reinterpret_cast<FN>(U::Offsets.m_dwParticlePropCreate);
		if( pfParticlePropCreate ) {
			
			// Func.Init(pfParticlePropCreate, &Detour);
		}
	}

	{
		using namespace FindTransitionSequence;
		const FN pfFindTransitionSequence = reinterpret_cast<FN>(U::Offsets.m_dwFindTransitionSequence);
		if( pfFindTransitionSequence ) {
			// Func.Init(pfFindTransitionSequence, &Detour);
		}
	}
}
