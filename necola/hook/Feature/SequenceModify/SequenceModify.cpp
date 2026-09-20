#include "SequenceModify.h"
#include "../AdsSupport/EmptyReloadController.h"
#include "../../Vars.h"
#include "../AdsSupport/AdsSupport.h"
#include "../ModPolymorphism/ModPolymorphism.h"
#include <spdlog/spdlog.h>
#include <sstream>

namespace F {

	RecvVarProxyFn g_origLayerSequenceProxy;
	RecvVarProxyFn g_origNewSequenceParityProxy;
	RecvVarProxyFn g_origAnimationParityProxy;

	// Saved so we can build a well-formed CRecvProxyData when calling
	// g_origLayerSequenceProxy from within HookedNewSequenceParity.
	static RecvProp* g_layerSequenceProp = nullptr;
	static RecvProp* g_animationParityProp = nullptr;
	static RecvProp* g_newSequenceParityProp = nullptr;

	static bool IsPreserveRestoreHandledForCurrentSequence(int rawServerSequence) {
		return F::SModify.preserveRestoreInThisUpdate
			&& I::GlobalVars
			&& F::SModify.preserveRestoreFrame == I::GlobalVars->framecount
			&& F::SModify.preserveRestoreServerSequence == rawServerSequence
			&& F::SModify.preserveRestoreSequence != -1;
	}

	// ADS helper: resolve server sequence to ADS-remapped sequence.
	// Used in ADS-BLOCK sections when the server sends a new action during ADS
	// state — the server doesn't know about ADS and sends normal action sequences,
	// so we remap to the ADS version.
	// Returns the ADS-remapped sequence index, or -1 if no remap is available.
	// The caller is responsible for applying the sequence (e.g. modifying proxy
	// data or writing m_nLayerSequence directly).
	static int AdsResolveRemappedSequence(C_BaseViewModel* pViewModel, int serverSequence) {
		if (serverSequence < 0 || !pViewModel) return -1;

		C_BaseAnimating* pAnim = pViewModel->GetBaseAnimating();
		if (!pAnim) return -1;

		int serverAct = pAnim->GetSequenceActivityOffset(serverSequence);
		if (serverAct == -1) return -1;

		int adsAct = F::AdsMgr.GetAdsRemappedActivity(serverAct);
		if (adsAct == -1) return -1;

		// Use LookupRandomSequenceForActivity: for engine-native activities it uses
		// SelectRandomSequence; for Necola custom activities (>= 2001) it uses activity
		// name string matching with random multi-sequence selection.
		int adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, adsAct);
		if (adsSeq != -1) {
			if (G::Vars.adsLog) spdlog::info("[ADS] AdsResolveRemap: serverSeq={} serverAct={} -> adsAct={} adsSeq={}", serverSequence, serverAct, adsAct, adsSeq);
			return adsSeq;
		}

		// Sequence not found for the remapped activity. If MIXED is active, the returned
		// activity may be a MIXED variant with no model sequence (Mode 2 MIXED: only
		// MIXED_ON/OFF exist, no other MIXED activities). Try non-MIXED ADS fallback.
		if (F::AdsMgr.IsMixedActive() && F::AdsMgr.IsAdsActive()) {
			int nonMixedAct = F::AdsMgr.GetNonMixedAdsRemappedActivity(serverAct);
			if (nonMixedAct != -1 && nonMixedAct != adsAct) {
				adsSeq = F::AdsSupport::LookupRandomSequenceForActivity(pAnim, nonMixedAct);
				if (adsSeq != -1) {
					if (G::Vars.adsLog) spdlog::info("[ADS] AdsResolveRemap: MIXED fallback serverAct={} mixedAct={} -> nonMixedAct={} seq={}", serverAct, adsAct, nonMixedAct, adsSeq);
					return adsSeq;
				}
			}
		}

		return -1;
	}

	// Resolve one ADS parity restart from state that belongs to the local
	// viewmodel. Parity can arrive without m_nLayerSequence when the server
	// delta-compresses the new action, so the last confirmed raw sequence may
	// still describe the preceding action. In that window a fresh, weapon-bound
	// local push/reload choice is more authoritative than the stale raw value.
	static int ResolveLocalAdsParitySequence(C_BaseViewModel* viewModel,
			int activeWeaponEntIdx, int localRawSequence,
			const char* hookName, int parity) {
		if(!viewModel) return -1;
		C_BaseAnimating* anim = viewModel->GetBaseAnimating();
		if(!anim) return -1;

		const int rawActivity = localRawSequence >= 0
			? anim->GetSequenceActivityOffset(localRawSequence) : -1;
		int selectedSequence = -1;
		const char* source = "NONE";

		if(rawActivity != -1
				&& F::SModify.locallyChosenAct == rawActivity
				&& F::SModify.locallyChosenSeq != -1
				&& F::SModify.locallyChosenWeaponEntIdx == activeWeaponEntIdx
				&& !(G::Util.IsDeployActivity(rawActivity) && F::AdsMgr.IsAdsActive())) {
			selectedSequence = F::SModify.locallyChosenSeq;
			source = "LOCAL_MATCH";
		} else if(activeWeaponEntIdx != -1 && I::GlobalVars
				&& G::Util.IsReloadOrMeleeActivity(F::SModify.locallyChosenAct)
				&& F::SModify.lastLayerPickAct != F::SModify.locallyChosenAct
				&& F::SModify.CanReuseLocalChoice(F::SModify.locallyChosenAct,
					activeWeaponEntIdx, I::GlobalVars->curtime)) {
			selectedSequence = F::SModify.locallyChosenSeq;
			source = "LOCAL_UNCONFIRMED";
		} else if(localRawSequence >= 0) {
			selectedSequence = AdsResolveRemappedSequence(viewModel, localRawSequence);
			source = selectedSequence != -1 ? "LOCAL_RAW_REMAP" : "RAW_REMAP_FAILED";
		}

		if(G::Vars.adsLog) {
			spdlog::info("[ADS] {}: PARITY-RESOLVE source={} parity={} localRawSeq={} localRawAct={} globalRawSeq={} localAct={} localSeq={} localWeaponEnt={} activeWeaponEnt={} selectedSeq={}",
				hookName ? hookName : "UnknownParity", source, parity,
				localRawSequence, rawActivity, F::SModify.lastRawServerLayerSeq,
				F::SModify.locallyChosenAct, F::SModify.locallyChosenSeq,
				F::SModify.locallyChosenWeaponEntIdx, activeWeaponEntIdx,
				selectedSequence);
		}
		return selectedSequence;
	}

	// Returns true if a weapon change was detected and ADS was silently exited.
	// Used in ADS-BLOCK sections of all RecvProxy hooks to handle server-driven weapon
	// changes (e.g. pickups) where SendWeaponAnim might not fire.
	// Also checks for pistol single/dual state change (same entindex, different wielding state).
	static bool CheckAndExitAdsOnWeaponChange(C_TerrorPlayer* pLocal, const char* hookName) {
		C_TerrorWeapon* pActiveWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
		if (!pActiveWeapon) return false;
		if (pActiveWeapon->entindex() != F::AdsMgr.GetCachedWeaponEntIdx()) {
			if (G::Vars.adsLog) spdlog::info("[ADS] {}: weapon changed (active={} cached={}), SilentExitADS", hookName, pActiveWeapon->entindex(), F::AdsMgr.GetCachedWeaponEntIdx());
			F::AdsMgr.SavePreservedAdsForCachedWeapon();
			F::AdsMgr.SilentExitADS();
			return true;
		}
		// Pistol single/dual state change: same entindex but different wielding state
		if (pActiveWeapon->GetWeaponID() == WEAPON_PISTOL) {
			bool isDual = pActiveWeapon->IsDualWielding();
			if (isDual != F::AdsMgr.GetCachedIsDualPistol()) {
				if (G::Vars.adsLog) spdlog::info("[ADS] {}: pistol dual state changed, SilentExitADS", hookName);
				F::AdsMgr.SavePreservedAdsForCachedWeapon();
				F::AdsMgr.SilentExitADS();
				return true;
			}
		}
		return false;
	}

	// Check if a server activity is a reload or melee/push type.
	// Used to silently exit ADS when the ADS version of a reload/push action doesn't exist.
	

	// FrameStageNotify is not the only place where the engine writes the local
	// viewmodel model.  During a network update the model-index proxy can restore
	// the server/base index immediately before one of the sequence proxies runs.
	// Return false for the local viewmodel while its recv fields are inconsistent.
	// Callers may only reuse a fresh local deploy choice that was already selected
	// after a successful Raw-layer sync; all other model-dependent lookups remain
	// fail-closed and pass the network value through unchanged.
	static bool IsLocalViewModel(C_BaseViewModel* pVM) {
		if (!pVM || !I::EngineClient || !I::ClientEntityList
				|| !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
			return false;
		}
		auto* localEntity = I::ClientEntityList->GetClientEntity(
			I::EngineClient->GetLocalPlayer());
		C_TerrorPlayer* local = localEntity
			? localEntity->As<C_TerrorPlayer*>() : nullptr;
		if (!local || local->deadflag()) return false;
		C_BaseEntity* localViewModelEntity = local->m_hViewModel().Get();
		C_BaseViewModel* localViewModel = localViewModelEntity
			? localViewModelEntity->As<C_BaseViewModel*>() : nullptr;
		return localViewModel && localViewModel == pVM
			&& localViewModel->entindex() == pVM->entindex();
	}

	static void RecordLocalRawServerLayerSequence(C_BaseViewModel* pVM,
			int serverSequence) {
		if (!IsLocalViewModel(pVM)) return;
		const CBaseHandle& handle = pVM->GetRefEHandle();
		if (!handle.IsValid()) return;
		F::SModify.lastLocalRawServerLayerSeq = serverSequence;
		F::SModify.lastLocalRawServerLayerViewModelEntIdx = pVM->entindex();
		F::SModify.lastLocalRawServerLayerViewModelHandle = handle;
	}

	static int GetLocalRawServerLayerSequence(C_BaseViewModel* pVM) {
		if (!pVM || F::SModify.lastLocalRawServerLayerSeq < 0
				|| F::SModify.lastLocalRawServerLayerViewModelEntIdx != pVM->entindex()) {
			return -1;
		}
		const CBaseHandle& handle = pVM->GetRefEHandle();
		if (!handle.IsValid()
				|| !F::SModify.lastLocalRawServerLayerViewModelHandle.IsValid()
				|| handle != F::SModify.lastLocalRawServerLayerViewModelHandle) {
			return -1;
		}
		return F::SModify.lastLocalRawServerLayerSeq;
	}

	static void MarkLocalAdsLayerHandled(C_BaseViewModel* viewModel) {
		if(!viewModel || !I::GlobalVars) return;
		const CBaseHandle& handle = viewModel->GetRefEHandle();
		if(!handle.IsValid()) return;
		F::SModify.adsLayerHandledFrame = I::GlobalVars->framecount;
		F::SModify.adsLayerHandledViewModelEntIdx = viewModel->entindex();
		F::SModify.adsLayerHandledViewModelHandle = handle;
	}

	static bool WasLocalAdsLayerHandledThisFrame(C_BaseViewModel* viewModel) {
		if(!viewModel || !I::GlobalVars
				|| F::SModify.adsLayerHandledFrame != I::GlobalVars->framecount
				|| F::SModify.adsLayerHandledViewModelEntIdx != viewModel->entindex()) {
			return false;
		}
		const CBaseHandle& handle = viewModel->GetRefEHandle();
		return handle.IsValid()
			&& F::SModify.adsLayerHandledViewModelHandle.IsValid()
			&& handle == F::SModify.adsLayerHandledViewModelHandle;
	}

	static bool SyncLocalViewModelForPoly(C_BaseViewModel* pVM,
			const char* caller, int preserveServerSequence,
			bool authoritativeRestoreSequence) {
		if (!G::Vars.enableModelPolymorphism || !F::Polymorphism.IsEnabled()) return true;
		if (!pVM) {
			if (G::Vars.adsLog) {
				spdlog::info("[ADS] PreserveRestoreGate: proxy={} reason=viewmodel_missing rawServerSeq={}",
					caller ? caller : "unknown", F::SModify.lastRawServerLayerSeq);
			}
			return false;
		}
		ClientClass* pClass = pVM->GetClientClass();
		if (!pClass || pClass->m_ClassID != CTerrorViewModel) return true;

		C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
		if (!pLocal || pLocal->deadflag()) return true;
		C_BaseViewModel* pLocalVM = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
		if (!pLocalVM || pLocalVM->entindex() != pVM->entindex()) return true;

		C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
		const bool ready = pWeapon && F::Polymorphism.SyncViewModelToActiveWeapon();
		if (!ready) {
			if (G::Vars.adsLog) {
				C_BaseEntity* pViewModelWeapon = pVM->m_hWeapon().Get();
				spdlog::info("[ADS] PreserveRestoreGate: proxy={} reason=modpoly_not_ready rawServerSeq={} viewModelEnt={} activeWeaponEnt={} viewModelWeaponEnt={} viewModelModelIndex={} activeWeaponViewModelIndex={}",
					caller ? caller : "unknown",
					F::SModify.lastRawServerLayerSeq,
					pVM->entindex(),
					pWeapon ? pWeapon->entindex() : -1,
					pViewModelWeapon ? pViewModelWeapon->entindex() : -1,
					pVM->m_nModelIndex(),
					pWeapon ? pWeapon->m_iViewModelIndex() : -1);
			}
			F::AdsMgr.QueuePendingPreservedAdsRestore(pVM,
				preserveServerSequence, caller,
				authoritativeRestoreSequence);
		}
		return ready;
	}

	struct FreshLocalDeployChoice {
		int sequence = -1;
		int activity = -1;
		int weaponEntityIndex = -1;
	};

	// SetIdealActivity/SelectWeightedSequence synchronize ModPoly before choosing
	// and bind the result to the active weapon entity.  During the following recv
	// packet, m_hWeapon/model fields can temporarily diverge again.  Reusing this
	// short-lived deploy choice is safe without reading the inconsistent sequence
	// table; selecting or validating any new sequence is not.
	static bool GetFreshLocalDeployChoice(C_BaseViewModel* viewModel,
			FreshLocalDeployChoice& choice) {
		choice = FreshLocalDeployChoice{};
		if (!IsLocalViewModel(viewModel) || !I::GlobalVars) return false;

		auto* localEntity = I::ClientEntityList->GetClientEntity(
			I::EngineClient->GetLocalPlayer());
		C_TerrorPlayer* local = localEntity
			? localEntity->As<C_TerrorPlayer*>() : nullptr;
		C_BaseEntity* activeWeaponEntity = local && !local->deadflag()
			? local->GetActiveWeapon() : nullptr;
		C_TerrorWeapon* activeWeapon = activeWeaponEntity
			? activeWeaponEntity->As<C_TerrorWeapon*>() : nullptr;
		if (!activeWeapon) return false;

		const int activity = F::SModify.locallyChosenAct;
		if (!G::Util.IsDeployActivity(activity) && activity != ACT_VM_DRAW) {
			return false;
		}
		const int weaponEntityIndex = activeWeapon->entindex();
		if (!F::SModify.CanReuseLocalChoice(
				activity, weaponEntityIndex, I::GlobalVars->curtime)) {
			return false;
		}

		choice.sequence = F::SModify.locallyChosenSeq;
		choice.activity = activity;
		choice.weaponEntityIndex = weaponEntityIndex;
		return choice.sequence >= 0;
	}

	static void SeedFreshLocalDeployChoice(const FreshLocalDeployChoice& choice,
			int serverSequence) {
		const bool weaponChanged = F::SModify.weaponEntIndex != -1
			&& F::SModify.weaponEntIndex != choice.weaponEntityIndex;
		F::SModify.weaponEntIndex = choice.weaponEntityIndex;
		if (weaponChanged) {
			F::SModify.weaponChangedFrame = I::GlobalVars->framecount;
		}
		F::SModify.lastLayerPickServerSeq = serverSequence;
		F::SModify.lastLayerPickAct = choice.activity;
		F::SModify.lastLayerPickSeq = choice.sequence;
		F::SModify.layerSeqChangedInThisUpdate = true;
		F::SModify.layerSeqChangedFrame = I::GlobalVars->framecount;
	}

	static void LogPreserveRestoreProbe(const char* proxy,
			int serverSequence, int serverAct, bool isDeployAct) {
		if (!G::Vars.adsLog) return;
		spdlog::info("[ADS] PreserveRestoreProbe: proxy={} serverSeq={} serverAct={} isDeploy={}",
			proxy ? proxy : "unknown", serverSequence, serverAct, isDeployAct);
	}

	static void ObserveModeCServerSequence(C_BaseViewModel* viewModel,
			int serverSequence) {
		if (!G::Vars.enableAdsSupport || !F::AdsMgr.IsModeCSession()
				|| serverSequence < 0 || !viewModel
				|| !I::EngineClient || !I::ClientEntityList
				|| !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
			return;
		}
		ClientClass* clientClass = viewModel->GetClientClass();
		if (!clientClass || clientClass->m_ClassID != CTerrorViewModel) return;
		auto* localEntity = I::ClientEntityList->GetClientEntity(
			I::EngineClient->GetLocalPlayer());
		C_TerrorPlayer* local = localEntity
			? localEntity->As<C_TerrorPlayer*>() : nullptr;
		auto* localViewModelEntity = local && !local->deadflag()
			? local->m_hViewModel().Get() : nullptr;
		C_BaseViewModel* localViewModel = localViewModelEntity
			? localViewModelEntity->As<C_BaseViewModel*>() : nullptr;
		if (localViewModel != viewModel) return;
		auto* activeEntity = local->GetActiveWeapon();
		auto* viewModelWeaponEntity = viewModel->m_hWeapon().Get();
		C_TerrorWeapon* active = activeEntity
			? activeEntity->As<C_TerrorWeapon*>() : nullptr;
		C_TerrorWeapon* viewModelWeapon = viewModelWeaponEntity
			? viewModelWeaponEntity->As<C_TerrorWeapon*>() : nullptr;
		if (!active || active != viewModelWeapon) return;
		C_BaseAnimating* anim = viewModel->GetBaseAnimating();
		const int activity = anim
			? anim->GetSequenceActivityOffset(serverSequence) : -1;
		if (activity != -1)
			F::AdsMgr.ObserveModeCWeaponActivity(active, activity);
	}

	struct EmptyReloadNetworkResult {
		bool handled = false;
		bool layerAppliedThisFrame = false;
		int sourceActivity = -1;
		int selectedSequence = -1;
		C_TerrorWeapon* weapon = nullptr;
	};

	static C_TerrorWeapon* ResolveLocalEmptyReloadWeapon(
			C_BaseViewModel* viewModel) {
		if (!IsLocalViewModel(viewModel) || !I::EngineClient
				|| !I::ClientEntityList) return nullptr;
		auto* localEntity = I::ClientEntityList->GetClientEntity(
			I::EngineClient->GetLocalPlayer());
		C_TerrorPlayer* local = localEntity
			? localEntity->As<C_TerrorPlayer*>() : nullptr;
		C_BaseEntity* activeEntity = local && !local->deadflag()
			? local->GetActiveWeapon() : nullptr;
		C_BaseEntity* viewModelWeaponEntity = viewModel->m_hWeapon().Get();
		C_TerrorWeapon* active = activeEntity
			? activeEntity->As<C_TerrorWeapon*>() : nullptr;
		C_TerrorWeapon* viewModelWeapon = viewModelWeaponEntity
			? viewModelWeaponEntity->As<C_TerrorWeapon*>() : nullptr;
		return active && active == viewModelWeapon ? active : nullptr;
	}

	static EmptyReloadNetworkResult ResolveEmptyReloadNetwork(
			C_BaseViewModel* viewModel, int rawServerSequence,
			bool allowUnappliedParityReuse) {
		EmptyReloadNetworkResult result;
		if (!G::Vars.adsEmptyReload || !viewModel) return result;
		C_TerrorWeapon* weapon = ResolveLocalEmptyReloadWeapon(viewModel);
		C_BaseAnimating* animating = viewModel->GetBaseAnimating();
		if (!weapon || !animating) return result;

		const int rawActivity = rawServerSequence >= 0
			? animating->GetSequenceActivityOffset(rawServerSequence) : -1;
		F::EmptyReloadChoice choice;
		bool resolved = rawActivity != -1
			&& F::EmptyReloadMgr.TryResolve(
				viewModel, weapon, rawActivity, choice);
		if (!resolved) {
			resolved = F::EmptyReloadMgr.TryReuseDecision(
				viewModel, weapon, rawActivity,
				allowUnappliedParityReuse, choice);
		}
		if (!resolved) return result;

		result.handled = true;
		result.layerAppliedThisFrame =
			F::EmptyReloadMgr.WasLayerAppliedThisFrame(
				viewModel, weapon, choice.sourceActivity);
		result.sourceActivity = choice.sourceActivity;
		result.selectedSequence = choice.selectedSequence;
		result.weapon = weapon;
		return result;
	}

	static void SeedEmptyReloadNetworkChoice(C_BaseViewModel* viewModel,
			const EmptyReloadNetworkResult& result, int rawServerSequence) {
		if (!viewModel || !result.handled || !result.weapon
				|| result.selectedSequence < 0 || !I::GlobalVars) return;
		F::SModify.RecordLocalChoice(result.selectedSequence,
			result.sourceActivity, result.weapon->entindex(),
			I::GlobalVars->curtime);
		F::SModify.lastLayerPickServerSeq = rawServerSequence;
		F::SModify.lastLayerPickAct = result.sourceActivity;
		F::SModify.lastLayerPickSeq = result.selectedSequence;
		F::SModify.layerSeqChangedInThisUpdate = true;
		F::SModify.layerSeqChangedFrame = I::GlobalVars->framecount;
	}

	static const char* GetMeleeRngModelName(C_BaseAnimating* anim) {
		if (!anim || !I::ModelInfo) return "<unavailable>";
		const model_t* model = anim->GetModel();
		if (!model) return "<no-model>";
		const char* name = I::ModelInfo->GetModelName(model);
		return name ? name : "<unnamed-model>";
	}

	// Read-only MDL inspection used only while SequenceLog is enabled.  The field
	// offsets match mstudioseqdesc_t: label index at 0x04 and actweight at 0x14.
	// Bounds checks keep malformed or unexpected studio headers out of the log path.
	static std::string BuildMeleeRngCandidateList(C_BaseAnimating* anim, int activity) {
		if (!anim || !I::ModelInfo) return "unavailable";
		const model_t* model = anim->GetModel();
		if (!model) return "no-model";
		const studiohdr_t* hdr = I::ModelInfo->GetStudiomodel(model);
		if (!hdr || hdr->numlocalseq <= 0 || hdr->numlocalseq > 4096
				|| hdr->length <= 0 || hdr->localseqindex < 0
				|| hdr->localseqindex >= hdr->length) {
			return "invalid-studiohdr";
		}

		const byte* hdrBase = reinterpret_cast<const byte*>(hdr);
		const byte* seqBase = hdrBase + hdr->localseqindex;
		int stride = 0;
		if (hdr->numlocalseq > 1) {
			if (static_cast<long long>(hdr->localseqindex) + 516 > hdr->length) {
				return "stride-bounds-unavailable";
			}
			stride = C_BaseAnimating::ComputeSeqdescStride(seqBase, hdr->numlocalseq);
			if (stride <= 0) return "stride-unavailable";
		}

		std::ostringstream candidates;
		bool found = false;
		for (int sequence = 0; sequence < hdr->numlocalseq; ++sequence) {
			if (anim->GetSequenceActivityOffset(sequence) != activity) continue;

			const long long entryOffset = static_cast<long long>(hdr->localseqindex)
				+ static_cast<long long>(sequence) * stride;
			if (entryOffset < 0 || entryOffset + 0x18 > hdr->length) continue;
			const byte* entry = hdrBase + entryOffset;
			const int labelOffset = *reinterpret_cast<const int*>(entry + 0x04);
			const int actweight = *reinterpret_cast<const int*>(entry + 0x14);

			std::string label = "?";
			const long long labelAbsolute = entryOffset + labelOffset;
			if (labelOffset > 0 && labelAbsolute >= 0 && labelAbsolute < hdr->length) {
				const char* labelStart = reinterpret_cast<const char*>(hdrBase + labelAbsolute);
				const size_t available = static_cast<size_t>(hdr->length - labelAbsolute);
				size_t labelLength = 0;
				while (labelLength < available && labelLength < 96 && labelStart[labelLength] != '\0') {
					++labelLength;
				}
				if (labelLength > 0 && labelLength < available) {
					label.assign(labelStart, labelLength);
				}
			}

			if (found) candidates << ',';
			candidates << sequence << ':' << label << ":w" << actweight;
			found = true;
		}
		return found ? candidates.str() : "none";
	}

	void SequenceModify::TraceMeleeRngDraw(C_BaseAnimating* anim, int weaponEntIdx, int weaponID,
		int activity, int selectedSeq, const char* source, int serverSeq, int parity) {
		if (!G::Vars.sequenceLog || !IsMeleeRandomActivity(activity)) return;
		const float currentTime = I::GlobalVars ? I::GlobalVars->curtime : 0.0f;
		const int frame = I::GlobalVars ? I::GlobalVars->framecount : -1;
		const char* modelName = GetMeleeRngModelName(anim);
		++meleeRngDrawId;
		meleeRngLastWeaponEntIdx = weaponEntIdx;
		meleeRngLastActivity = activity;
		meleeRngLastSequence = selectedSeq;
		meleeRngLastDrawTime = currentTime;
		spdlog::info("[SeqRng] DRAW drawId={} source={} weaponEnt={} weaponID={} activity={} selectedSeq={} serverSeq={} parity={} model=\"{}\" ncl={} candidates=\"{}\" time={:.3f} frame={}",
			meleeRngDrawId, source, weaponEntIdx, weaponID, activity, selectedSeq, serverSeq, parity,
			modelName, strstr(modelName, "_ncl") != nullptr, BuildMeleeRngCandidateList(anim, activity), currentTime, frame);
	}

	void SequenceModify::TraceMeleeRngReuse(C_BaseAnimating* anim, int weaponEntIdx, int weaponID,
		int activity, int selectedSeq, const char* source, int serverSeq, int parity) {
		if (!G::Vars.sequenceLog || !IsMeleeRandomActivity(activity)) return;
		const float currentTime = I::GlobalVars ? I::GlobalVars->curtime : 0.0f;
		const int frame = I::GlobalVars ? I::GlobalVars->framecount : -1;
		const bool matchesDraw = meleeRngDrawId > 0
			&& meleeRngLastWeaponEntIdx == weaponEntIdx
			&& meleeRngLastActivity == activity
			&& meleeRngLastSequence == selectedSeq;
		spdlog::info("[SeqRng] REUSE drawId={} matchesDraw={} source={} weaponEnt={} weaponID={} activity={} selectedSeq={} serverSeq={} parity={} model=\"{}\" age={:.3f} time={:.3f} frame={}",
			meleeRngDrawId, matchesDraw, source, weaponEntIdx, weaponID, activity, selectedSeq, serverSeq, parity,
			GetMeleeRngModelName(anim), currentTime - meleeRngLastDrawTime, currentTime, frame);
	}

	void SequenceModify::TraceMeleeRngDebounce(C_BaseAnimating* anim, int weaponEntIdx, int weaponID,
		int activity, int incomingSeq, int cachedSeq, const char* source) {
		if (!G::Vars.sequenceLog || !IsMeleeRandomActivity(activity)) return;
		if (meleeRngLastDebounceDrawId == meleeRngDrawId
				&& meleeRngLastDebounceIncomingSeq == incomingSeq
				&& meleeRngLastDebounceCachedSeq == cachedSeq
				&& meleeRngLastDebounceSource && source
				&& strcmp(meleeRngLastDebounceSource, source) == 0) {
			return;
		}
		meleeRngLastDebounceDrawId = meleeRngDrawId;
		meleeRngLastDebounceIncomingSeq = incomingSeq;
		meleeRngLastDebounceCachedSeq = cachedSeq;
		meleeRngLastDebounceSource = source;
		const float currentTime = I::GlobalVars ? I::GlobalVars->curtime : 0.0f;
		const int frame = I::GlobalVars ? I::GlobalVars->framecount : -1;
		const bool matchesDraw = meleeRngDrawId > 0
			&& meleeRngLastWeaponEntIdx == weaponEntIdx
			&& meleeRngLastActivity == activity
			&& meleeRngLastSequence == cachedSeq;
		const char* modelName = GetMeleeRngModelName(anim);
		spdlog::info("[SeqRng] DEBOUNCE drawId={} matchesDraw={} source={} weaponEnt={} weaponID={} activity={} incomingSeq={} cachedSeq={} changed={} model=\"{}\" ncl={} candidates=\"{}\" age={:.3f} time={:.3f} frame={}",
			meleeRngDrawId, matchesDraw, source, weaponEntIdx, weaponID, activity, incomingSeq, cachedSeq,
			incomingSeq != cachedSeq, modelName, strstr(modelName, "_ncl") != nullptr,
			BuildMeleeRngCandidateList(anim, activity), currentTime - meleeRngLastDrawTime, currentTime, frame);
	}

	// SequenceModify::RecordLocalChoice —————————————————————————————————————
	// Record a locally pre-chosen ADS or SequenceModify sequence so that the
	// RecvProxy hooks (HookedLayerSequence / AnimationParity / NewSequenceParity)
	// can use LOCAL-REUSE instead of picking a fresh random variant when the
	// server confirms the action.  All stale caches are invalidated to prevent
	// an entry from a previous action from overriding the new pick.
	// No-op when the same act was recorded within kDebounceWindow seconds
	// (suppresses duplicate calls within a single action burst).
	void SequenceModify::RecordLocalChoice(int seq, int act, int weaponEntIdx, float currentTime) {
		if (locallyChosenWeaponEntIdx == weaponEntIdx
				&& locallyChosenAct == act && locallyChosenSeq != -1
				&& (currentTime - lastPickTime) < kDebounceWindow) {
			return;
		}
		ResetAdsParityCoordination();
		locallyChosenSeq         = seq;
		locallyChosenAct         = act;
		locallyChosenWeaponEntIdx = weaponEntIdx;
		lastPickTime             = currentTime;
		locallyApplied           = true;
		lastLayerPickServerSeq   = -1;
		lastLayerPickAct         = -1;
		lastLayerPickSeq         = -1;
		lastProcessedAnimParity  = -1;
		animParityChosenSeq      = -1;
	}

	void SequenceModify::ResetAdsParityCoordination() {
		adsLayerHandledFrame = -1;
		adsLayerHandledViewModelEntIdx = -1;
		adsLayerHandledViewModelHandle.Term();
	}

	void SequenceModify::InvalidateModelCaches() {
		locallyChosenSeq = -1;
		locallyChosenAct = -1;
		locallyChosenWeaponEntIdx = -1;
		locallyApplied = false;
		lastProcessedAnimParity = -1;
		animParityChosenSeq = -1;
		lastLayerPickServerSeq = -1;
		lastLayerPickAct = -1;
		lastLayerPickSeq = -1;
		// lastRawServerLayerSeq intentionally survives a poly-only model change.
		// The server sends official-model sequence indices, and every supported
		// client base/_ncl model preserves that official sequence prefix verbatim.
	}

	// When AdsResolveRemappedSequence fails in ADS/MIXED-BLOCK, check the server activity.
	// If it's a reload or melee/push action, silently exit ADS/MIXED (the weapon model
	// doesn't have ADS/MIXED animations for this action, so normal animations must play).
	// Exception: for normal MIXED (ADS_NONE), don't exit MIXED — the server's normal
	// sequence plays as-is (MIXED is a visual-only state for Mode 2 bodygroups).
	// Returns true if caller should fall through to normal processing.
	static bool CheckAndExitAdsOnMissingAction(C_BaseViewModel* pViewModel, int serverSequence, const char* hookName) {
		if (serverSequence < 0 || !pViewModel) return false;

		C_BaseAnimating* pAnim = pViewModel->GetBaseAnimating();
		if (!pAnim) return false;

		int serverAct = pAnim->GetSequenceActivityOffset(serverSequence);
		if (serverAct == -1) return false;

		if (G::Util.IsReloadOrMeleeActivity(serverAct)) {
			// In ADS state: AdsResolveRemappedSequence already tried MIXED → non-MIXED ADS
			// fallback. Failure here means no ADS version exists at all. Exit ADS (and MIXED).
			if (F::AdsMgr.IsAdsActive()) {
				if (F::AdsMgr.IsModeBAsset() && F::AdsMgr.IsMixedActive()) {
					// Mode B asset: drop to MIXED0 instead of exiting everything —
					// MIXED persists, bodygroup keeps its MIXED value.
					if (G::Vars.adsLog) spdlog::info("[ADS] {}: no remap for reload/melee act={}, mode B downgrade to MIXED0 (keep MIXED)", hookName, serverAct);
					F::AdsMgr.SilentExitAdsKeepMixed();
					return true;
				}
				if (G::Vars.adsLog) spdlog::info("[ADS] {}: no remap for reload/melee act={}, SilentExitADS", hookName, serverAct);
				F::AdsMgr.SilentExitADS();
				return true;
			}
			// Normal MIXED (ADS_NONE): don't exit MIXED. The server's normal sequence will
			// play as-is. MIXED is visual-only (Mode 2 bodygroups), doesn't affect gameplay ACTs.
			if (F::AdsMgr.IsMixedActive()) {
				if (G::Vars.adsLog) spdlog::info("[ADS] {}: MIXED-only, no remap for act={}, passthrough (keep MIXED)", hookName, serverAct);
				return true;
			}
			return true;
		}
		return false;
	}


	// Shared helper: get weaponID for the local player's active weapon, handling melee subtype
	// and pistol single/dual-wield state.  Single and dual pistols share WEAPON_PISTOL as the
	// engine weapon ID but use different V-models, so they may have different animation
	// sequences.  Mirror the same detection pattern used in WeaponTracersChange and FireBullet.
	static int GetLocalWeaponID(C_TerrorWeapon* pWeapon) {
		int weaponID = pWeapon->GetWeaponID();
		if (weaponID == NECOLA_WEAPON_MELEE) {
			int sourceIViewModelIndex = pWeapon->m_iViewModelIndex();
			const model_t* model = I::ModelInfo->GetModel(sourceIViewModelIndex);
			if (model) {
				weaponID = G::Util.getWeaponIDWithViewModelSubtype(I::ModelInfo->GetModelName(model));
			}
		}
		if (weaponID == NECOLA_WEAPON_PISTOL && pWeapon->IsDualWielding()) {
			weaponID = NECOLA_WEAPON_PISTOL_DUAL;
		}
		return weaponID;
	}

	// Defined here; declared in SequenceModify.h so BaseAnimating.cpp can also call it.
	bool SequenceModify::ShouldSkipActivity(int weaponID, int act) {
		if (G::Vars.ignoreShotgunSequence
			&& (weaponID == NECOLA_WEAPON_PUMP_SHOTGUN || weaponID == NECOLA_WEAPON_CHROME_SHOTGUN)
			&& (act == ACT_VM_PRIMARYATTACK_LAYER || act == ACT_VM_MELEE_LAYER)) {
			return true;
		}
		if((weaponID == NECOLA_WEAPON_PUMP_SHOTGUN || weaponID == NECOLA_WEAPON_CHROME_SHOTGUN 
			|| weaponID == NECOLA_WEAPON_AUTO_SHOTGUN || weaponID == NECOLA_WEAPON_SPAS) 
			&& (act == ACT_VM_RELOAD_LAYER || act == ACT_VM_RELOAD_LOOP_LAYER || act == ACT_VM_RELOAD_END_LAYER) ) {
			return true;
		}
		return false;
	}

	// RecvProxy for m_nLayerSequence on CBaseViewModel.
	// Fires when the server transmits a NEW m_nLayerSequence value.
	//
	// Anti-flicker: SetIdealActivity::Detour (in BaseCombatWeapon.cpp) pre-picks a random
	// sequence locally *before* the network packet arrives and stores it in SModify.locallyChosenSeq /
	// locallyChosenAct. When this proxy fires, if the server's activity matches what was locally
	// pre-chosen, we reuse the same sequence instead of picking a new one — ensuring the locally
	// started animation and the server-confirmed animation are the same.
	//
	// Prop ordering in DT_BaseViewModel (confirmed by disassembly of the L4D2 binary):
	//   m_nLayerSequence    is at array index  5 → this proxy fires FIRST in a packet.
	//   m_nAnimationParity  is at array index 10 → HookedAnimationParity fires SECOND.
	//   m_nNewSequenceParity is at array index 13 → HookedNewSequenceParity fires THIRD.
	// Therefore, when multiple props change in the same packet, THIS hook runs first.

	void HookedLayerSequence(const CRecvProxyData* pData, void* pStruct, void* pOut) {
		int serverSequence = pData->m_Value.m_Int;
		C_BaseViewModel* proxyViewModel =
			reinterpret_cast<C_BaseViewModel*>(pStruct);

		// Track the raw server value BEFORE any local modification.  Used as
		// a fallback by HookedAnimationParity when delta compression prevents
		// HLS from firing on a weapon change (see lastRawServerLayerSeq doc).
		F::SModify.lastRawServerLayerSeq = serverSequence;
		RecordLocalRawServerLayerSequence(proxyViewModel, serverSequence);
		if (!SyncLocalViewModelForPoly(
				proxyViewModel, "HookedLayerSequence",
				serverSequence, true)) {
			FreshLocalDeployChoice choice{};
			if (GetFreshLocalDeployChoice(proxyViewModel, choice)) {
				SeedFreshLocalDeployChoice(choice, serverSequence);
				CRecvProxyData modifiedData = *pData;
				modifiedData.m_Value.m_Int = choice.sequence;
				if (G::Vars.sequenceLog) {
					spdlog::info("[SeqMod] HookedLayerSequence: MODEL-PENDING-LOCAL serverSeq={} localAct={} -> localSeq={} weaponEnt={}",
						serverSequence, choice.activity, choice.sequence,
						choice.weaponEntityIndex);
				}
				if (g_origLayerSequenceProxy) {
					g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
				} else {
					*(int*)pOut = choice.sequence;
				}
				return;
			}
			F::SModify.InvalidateModelCaches();
			if (g_origLayerSequenceProxy) g_origLayerSequenceProxy(pData, pStruct, pOut);
			else *(int*)pOut = serverSequence;
			return;
		}
		ObserveModeCServerSequence(
			proxyViewModel, serverSequence);

		const EmptyReloadNetworkResult emptyReload =
			ResolveEmptyReloadNetwork(proxyViewModel, serverSequence, false);
		if (emptyReload.handled) {
			CRecvProxyData modifiedData = *pData;
			modifiedData.m_Value.m_Int = emptyReload.selectedSequence;
			SeedEmptyReloadNetworkChoice(
				proxyViewModel, emptyReload, serverSequence);
			F::EmptyReloadMgr.MarkLayerApplied(proxyViewModel,
				emptyReload.weapon, emptyReload.sourceActivity);
			if (g_origLayerSequenceProxy) {
				g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
			} else {
				*(int*)pOut = emptyReload.selectedSequence;
			}
			return;
		}

		// Preserve ADS on weapon switch: when a deploy/draw activity arrives and ADS is
		// not active (or the weapon just changed), restore the stored ADS state for the
		// current weapon and remap the deploy to its ADS draw sequence.
		if (G::Vars.enableAdsSupport) {
			C_BaseViewModel* pVMDeploy = reinterpret_cast<C_BaseViewModel*>(pStruct);
			if (pVMDeploy && pVMDeploy->GetClientClass()->m_ClassID == CTerrorViewModel) {
				C_BaseAnimating* pAnimDeploy = pVMDeploy->GetBaseAnimating();
				int deployAct = pAnimDeploy ? pAnimDeploy->GetSequenceActivityOffset(serverSequence) : -1;
				bool isDeployAct = (G::Util.IsDeployActivity(deployAct) || deployAct == ACT_VM_DRAW);
				LogPreserveRestoreProbe("HookedLayerSequence",
					serverSequence, deployAct, isDeployAct);
				if (isDeployAct && F::AdsMgr.NeedsRemapping()) {
					// ADS still active: if the weapon changed, exit ADS first so the new
					// weapon's preserved state can be restored below.
					C_TerrorPlayer* pLocalDeploy = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if (pLocalDeploy && !pLocalDeploy->deadflag()) {
						CheckAndExitAdsOnWeaponChange(pLocalDeploy, "HookedLayerSequence:PRESERVE");
					}
				}
				if (isDeployAct) {
					int restoreSeq = F::AdsMgr.TryRestorePreservedAdsOnDeploy(pVMDeploy, serverSequence, deployAct);
					if (restoreSeq != -1) {
						if (G::Vars.adsLog) spdlog::info("[ADS] HookedLayerSequence: preserve-restore applied seq={} act={}", restoreSeq, deployAct);
						CRecvProxyData modifiedData = *pData;
						modifiedData.m_Value.m_Int = restoreSeq;
						if (g_origLayerSequenceProxy) {
							g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
						} else {
							*(int*)pOut = restoreSeq;
						}
						return;
					}
				}
			}
		}

		// The preserve path may have already handled this deploy in an earlier
		// invocation of this proxy during the same packet.  Re-apply the selected
		// sequence and bypass generic ADS cleanup instead of exiting the restored ADS.
		if (IsPreserveRestoreHandledForCurrentSequence(serverSequence)) {
			CRecvProxyData modifiedData = *pData;
			modifiedData.m_Value.m_Int = F::SModify.preserveRestoreSequence;
			if (g_origLayerSequenceProxy) {
				g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
			} else {
				*(int*)pOut = F::SModify.preserveRestoreSequence;
			}
			return;
		}

		if (G::Vars.sequenceLog) {
			C_BaseViewModel* pViewModelLog = reinterpret_cast<C_BaseViewModel*>(pStruct);
			int serverAct = -1;
			int vmSeq = -1;
			int vmAct = -1;
			int cacheAct = -1;
			if (pViewModelLog && pViewModelLog->GetClientClass()->m_ClassID == CTerrorViewModel) {
				serverAct = pViewModelLog->GetSequenceActivityOffset(serverSequence);
				vmSeq = pViewModelLog->m_nLayerSequence();
				vmAct = (vmSeq >= 0) ? pViewModelLog->GetSequenceActivityOffset(vmSeq) : -1;
				cacheAct = (F::SModify.animParityChosenSeq >= 0)
					? pViewModelLog->GetSequenceActivityOffset(F::SModify.animParityChosenSeq) : -1;
			}
			spdlog::info("[SeqMod] HookedLayerSequence: ENTRY serverSeq={} serverAct={} vmSeq={} vmAct={} lastParity={}",
				serverSequence, serverAct, vmSeq, vmAct, F::SModify.lastProcessedAnimParity);
			spdlog::info("[SeqMod] HookedLayerSequence: CACHE cacheSeq={} cacheAct={} localSeq={} localAct={}",
				F::SModify.animParityChosenSeq, cacheAct, F::SModify.locallyChosenSeq, F::SModify.locallyChosenAct);
		}

		// Reset per-update flag so HookedNewSequenceParity (which fires AFTER us in the
		// same packet) can correctly observe whether we handled this update.
		F::SModify.layerSeqChangedInThisUpdate = false;

		// ADS/MIXED protection: when ADS or MIXED is active, remap server-sent layer sequences
		// to their ADS/MIXED versions.  The server doesn't know about ADS/MIXED and sends
		// normal activities (e.g. normal fire/push/reload) — we change the sequence in the
		// proxy data to the corresponding ADS/MIXED version before calling the original proxy.
		if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
			C_TerrorPlayer* pLocalAds = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocalAds && !pLocalAds->deadflag()) {
				if (CheckAndExitAdsOnWeaponChange(pLocalAds, "HookedLayerSequence")) {
					// Weapon changed — ADS exited, fall through to normal processing
				} else {
					C_BaseViewModel* pVMAds = reinterpret_cast<C_BaseViewModel*>(pStruct);
					if (pVMAds && pVMAds->GetClientClass()->m_ClassID == CTerrorViewModel) {
						C_BaseViewModel* pLocalVMAds = pLocalAds->m_hViewModel()->As<C_BaseViewModel*>();
						if (pLocalVMAds && pLocalVMAds->entindex() == pVMAds->entindex()) {
							C_TerrorWeapon* pActiveWeaponAds = pLocalAds->GetActiveWeapon()->As<C_TerrorWeapon*>();
							int activeWeaponEntIdx = pActiveWeaponAds ? pActiveWeaponAds->entindex() : -1;
							// ADS-BLOCK LOCAL-REUSE: if SetIdealActivity/SendWeaponAnim/SWS already
							// pre-chose an ADS sequence for the same activity, reuse it to avoid
							// restarting the animation from frame 0 with a different random variant.
							// Without this, AdsResolveRemappedSequence picks a fresh random each time
							// the server confirms the action, causing a visible flicker.
							int adsSeq = -1;
							{
								C_BaseAnimating* pAnim = pLocalVMAds->GetBaseAnimating();
								if (pAnim) {
									int serverAct = pAnim->GetSequenceActivityOffset(serverSequence);
									if (serverAct != -1
										&& F::SModify.locallyChosenAct == serverAct
										&& F::SModify.locallyChosenSeq != -1
										&& F::SModify.locallyChosenWeaponEntIdx == activeWeaponEntIdx
										&& !(G::Util.IsDeployActivity(serverAct) && F::AdsMgr.IsAdsActive())) {
										adsSeq = F::SModify.locallyChosenSeq;
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedLayerSequence: LOCAL-REUSE serverSeq={} act={} -> localSeq={}",
											serverSequence, serverAct, adsSeq);
									}
								}
							}
							if (adsSeq == -1) {
								adsSeq = AdsResolveRemappedSequence(pLocalVMAds, serverSequence);
							}
							if (adsSeq != -1) {
								// Modify the proxy data with the ADS-remapped sequence
								// and call the original proxy — same pattern used by
								// WEAPON-CHANGE-PICK and other SequenceModify paths.
								CRecvProxyData modifiedData = *pData;
								modifiedData.m_Value.m_Int = adsSeq;
								if (g_origLayerSequenceProxy) {
									g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
								} else {
									*(int*)pOut = adsSeq;
								}
								C_BaseAnimating* confirmedAnim = pLocalVMAds->GetBaseAnimating();
								F::SModify.lastLayerPickServerSeq = serverSequence;
								F::SModify.lastLayerPickAct = confirmedAnim
									? confirmedAnim->GetSequenceActivityOffset(serverSequence) : -1;
								F::SModify.lastLayerPickSeq = adsSeq;
								F::SModify.layerSeqChangedInThisUpdate = true;
								F::SModify.layerSeqChangedFrame = I::GlobalVars
									? I::GlobalVars->framecount : -1;
								MarkLocalAdsLayerHandled(pLocalVMAds);
								return;
							} else {
								// ADS remap failed: if it's a reload/melee action, exit ADS
								// and fall through to normal processing.
								if (CheckAndExitAdsOnMissingAction(pLocalVMAds, serverSequence, "HookedLayerSequence")) {
									// ADS exited — fall through to normal processing
								} else {
									// Deploy activity while ADS is active (e.g. exiting a ladder
									// re-equips the weapon with a deploy sequence, but ADS has no
									// deploy variant). Silently exit ADS so the normal deploy plays
									// and the viewmodel returns to non-ADS pose.
									C_BaseAnimating* pAnimDeploy = pLocalVMAds->GetBaseAnimating();
									int deployAct = pAnimDeploy ? pAnimDeploy->GetSequenceActivityOffset(serverSequence) : -1;
									if (G::Util.IsDeployActivity(deployAct) && F::AdsMgr.IsAdsActive()) {
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedLayerSequence: deploy act={} while ADS active, SilentExitADS", deployAct);
										F::AdsMgr.SilentExitADS();
									} else {
										// Non-remappable activity (e.g. DRAW during weapon pickup,
										// or action without ADS version). Pass through to the original
										// proxy instead of blocking — during weapon pickup,
										// GetActiveWeapon() may not have updated yet so weapon-change
										// detection fails. Blocking would prevent the new weapon's
										// draw/deploy sequence from ever being applied.
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedLayerSequence: ADS-BLOCK serverSeq={} no remap, passthrough", serverSequence);
									}
									// Fall through to normal processing
								}
							}
						}
					}
				}
			}
		}

		if (G::Vars.animSequenceModify) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
				int currentEntIndex = pWeapon ? pWeapon->entindex() : -1;
				int currentWeaponID = pWeapon ? GetLocalWeaponID(pWeapon) : -1;
				if(G::Util.IsSequenceModifyEnabledForWeapon(currentWeaponID)) {
					bool weaponChanged = (F::SModify.weaponEntIndex != -1 && currentEntIndex != F::SModify.weaponEntIndex);
					F::SModify.weaponEntIndex = currentEntIndex;

					// On weapon change, clear stale locallyChosen* from the previous weapon
					// (e.g., push sequence from old melee weapon should not persist into the
					// new weapon's deploy/pickup animations).
					if (weaponChanged) {
						// Save locally-applied state before clearing — SetIdealActivity may
						// have already run for the new weapon's deploy action BEFORE this
						// RecvProxy fires (e.g. a stale fire RecvProxy still in the queue).
						// If so, the saved values let us detect the stale update and avoid
						// overwriting the correct deploy sequence with a fire sequence.
						int  savedLocallyChosenSeq = F::SModify.locallyChosenSeq;
						int  savedLocallyChosenAct = F::SModify.locallyChosenAct;
						bool savedLocallyApplied   = F::SModify.locallyApplied;
						int  savedLocallyChosenWeaponEntIdx = F::SModify.locallyChosenWeaponEntIdx;
						F::SModify.locallyChosenSeq = -1;
						F::SModify.locallyChosenAct = -1;
						F::SModify.locallyApplied   = false;
						F::SModify.locallyChosenWeaponEntIdx = -1;
						// Invalidate the parity cache — cached sequences from the old
						// weapon's model must not be reused on the new weapon where the
						// same sequence number may correspond to a different animation.
						F::SModify.lastProcessedAnimParity = -1;
						F::SModify.animParityChosenSeq = -1;
						// Signal HookedAnimationParity (which fires AFTER us in the
						// same packet) that a weapon change happened this frame.
						F::SModify.weaponChangedFrame = I::GlobalVars->framecount;
						if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedLayerSequence: WEAPON-CHANGE newEntIdx={} serverSeq={} weaponID={}", currentEntIndex, serverSequence, currentWeaponID);

						// Randomize the deploy animation for the new weapon on the
						// weapon-change frame itself, and seed the cache with the
						// randomized pick.  Previous approach passed through the
						// server's original deploy sequence unmodified — this prevented
						// flickering but also prevented Necola from ever randomizing
						// deploy animations on weapon switch.
						C_BaseAnimating* pAnimSwitch = reinterpret_cast<C_BaseAnimating*>(pStruct);
						if (pAnimSwitch && pWeapon) {
							int weaponID = GetLocalWeaponID(pWeapon);
							// ModPoly may have swapped the weapon viewmodel index to an _ncl
							// variant, but the server always sends the base model index via
							// m_nModelIndex RecvProxy.  That proxy fires before us and overwrites
							// the client-side _ncl index without updating GetModel() (that happens
							// later in PostDataUpdate).  Without the sync, GetSequenceActivityOffset
							// runs on the stale model — misidentifying a deploy sequence (e.g.
							// ACT_VM_DRAW=181 on katana) as IDLE (183) on the previous weapon model.
							int switchAct = pAnimSwitch->GetSequenceActivityOffset(serverSequence);

							// WEAPON-CHANGE-STALE guard: if SetIdealActivity already ran for
							// the new weapon (savedLocallyApplied=true) and the server's
							// sequence maps to a DIFFERENT activity than what was locally
							// committed (e.g. deploy=181 vs stale fire=182), this RecvProxy
							// is stale data that arrived after the correct animation was
							// already force-applied.  Applying WEAPON-CHANGE-PICK here would
							// overwrite the deploy sequence with a fire sequence for 1 frame.
							// Fix: restore the locally-committed deploy state and write it
							// again (visual no-op for the deploy, prevents fire flicker).
							//
							// CRITICAL: only restore if savedLocally* belongs to the NEW
							// weapon (savedLocallyChosenWeaponEntIdx == currentEntIndex).
							// If they differ, the saved values are from the OLD weapon
							// (e.g. fire-while-pickup scenario) and restoring them would
							// cause the new weapon to incorrectly play the old fire anim.
							if (savedLocallyApplied
									&& savedLocallyChosenSeq != -1
									&& savedLocallyChosenAct != -1
									&& savedLocallyChosenAct != switchAct
									&& !G::Util.IsDeployActivity(switchAct)
									&& savedLocallyChosenWeaponEntIdx == currentEntIndex) {
								// Restore locally-committed state and seed the stale entry
								// into the cache so subsequent WEAPON-CHANGE RecvProxy calls
								// with the same stale (serverSeq, act) hit CACHED.
								F::SModify.locallyChosenSeq = savedLocallyChosenSeq;
								F::SModify.locallyChosenAct = savedLocallyChosenAct;
								F::SModify.locallyApplied   = true;
								F::SModify.lastPickTime     = I::GlobalVars->curtime;
								F::SModify.locallyChosenWeaponEntIdx = savedLocallyChosenWeaponEntIdx;
								F::SModify.lastLayerPickServerSeq = serverSequence;
								F::SModify.lastLayerPickAct = switchAct;
								F::SModify.lastLayerPickSeq = savedLocallyChosenSeq;
								F::SModify.layerSeqChangedInThisUpdate = true;
								F::SModify.layerSeqChangedFrame = I::GlobalVars->framecount;
								if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedLayerSequence: WEAPON-CHANGE-STALE serverSeq={} staleAct={} localAct={} -> preserveSeq={} weaponID={}", serverSequence, switchAct, savedLocallyChosenAct, savedLocallyChosenSeq, currentWeaponID);
								CRecvProxyData modifiedData = *pData;
								modifiedData.m_Value.m_Int = savedLocallyChosenSeq;
								if (g_origLayerSequenceProxy) {
									g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
								} else {
									*(int*)pOut = savedLocallyChosenSeq;
								}
								return;
							}

							// Preserve SetIdealActivity's random pick when the saved values
							// belong to the NEW weapon and the server is sending the SAME
							// activity (e.g. both are deploy=181).  SetIdealActivity already
							// chose a random variant using the correct model (game code runs
							// after model update); re-randomizing in WEAPON-CHANGE-PICK risks
							// using the viewmodel's potentially stale OLD model (RecvProxy
							// fires during CL_ParseSnapshot, before PostDataUpdate).
							if (savedLocallyApplied
									&& savedLocallyChosenSeq != -1
									&& savedLocallyChosenAct != -1
									&& savedLocallyChosenAct == switchAct
									&& savedLocallyChosenWeaponEntIdx == currentEntIndex) {
								F::SModify.locallyChosenSeq = savedLocallyChosenSeq;
								F::SModify.locallyChosenAct = savedLocallyChosenAct;
								F::SModify.locallyApplied   = true;
								F::SModify.lastPickTime     = I::GlobalVars->curtime;
								F::SModify.locallyChosenWeaponEntIdx = savedLocallyChosenWeaponEntIdx;
								F::SModify.lastLayerPickServerSeq = serverSequence;
								F::SModify.lastLayerPickAct = switchAct;
								F::SModify.lastLayerPickSeq = savedLocallyChosenSeq;
								F::SModify.layerSeqChangedInThisUpdate = true;
								F::SModify.layerSeqChangedFrame = I::GlobalVars->framecount;
								if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedLayerSequence: WEAPON-CHANGE-PRESERVE serverSeq={} act={} -> preserveSeq={} weaponID={}", serverSequence, switchAct, savedLocallyChosenSeq, currentWeaponID);
								CRecvProxyData modifiedData = *pData;
								modifiedData.m_Value.m_Int = savedLocallyChosenSeq;
								if (g_origLayerSequenceProxy) {
									g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
								} else {
									*(int*)pOut = savedLocallyChosenSeq;
								}
								return;
							}

							if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID)
								&& switchAct != -1 && G::Util.isNecolaActivity(switchAct)
								&& G::Util.IsDeployActivity(switchAct)
								&& !SequenceModify::ShouldSkipActivity(weaponID, switchAct)) {
								// Use the server's original deploy sequence directly.
								// SelectRandomSequence would run on the viewmodel's CURRENT
								// model, which during RecvProxy processing may still be the
								// OLD weapon's model (model update happens in PostDataUpdate,
								// after RecvProxy).  A randomized sequence from the old model
								// can be invalid (wrong activity or non-existent) on the new
								// weapon's model, causing IDLE to play instead of deploy.
								// The server's sequence is always correct for the new weapon.
								//
								// IMPORTANT: only seed locallyChosenSeq/Act for deploy activities.
								// A stale fire/push packet from the old weapon arriving during a
								// weapon-change frame would otherwise seed locallyChosen* with the
								// old weapon's fire sequence.  Subsequent LOCAL-REUSE then applies
								// that old-weapon sequence when the new weapon fires the same
								// activity, causing the new weapon to play the old weapon's Seq.
								int newSeq = serverSequence;
								if (newSeq != -1) {
									// Seed the cache with the randomized pick so subsequent
									// RecvProxy calls for the same serverSeq reuse this choice
									// instead of re-randomizing (which causes flickering).
									F::SModify.lastLayerPickServerSeq = serverSequence;
									F::SModify.lastLayerPickAct = switchAct;
									F::SModify.lastLayerPickSeq = newSeq;
									F::SModify.layerSeqChangedInThisUpdate = true;
									F::SModify.layerSeqChangedFrame = I::GlobalVars->framecount;
									CRecvProxyData modifiedData = *pData;
									modifiedData.m_Value.m_Int = newSeq;
									// Restore locallyChosen* so the STALE-SKIP guard in the main
									// (non-weaponChanged) path can protect against subsequent stale
									// RecvProxy calls carrying a different activity (e.g. a fire
									// sequence from a previous use of this weapon still in the
									// server's network queue).  Without this, locallyApplied stays
									// false after the weaponChanged block's clear (line 108-110),
									// STALE-SKIP never fires, and FRESH-PICK randomizes a fire
									// variant for 1 frame — visible as a muzzle flash on switch.
									F::SModify.locallyChosenSeq = newSeq;
									F::SModify.locallyChosenAct = switchAct;
									F::SModify.locallyApplied   = true;
									F::SModify.lastPickTime     = I::GlobalVars->curtime;
									F::SModify.locallyChosenWeaponEntIdx = currentEntIndex;
									if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedLayerSequence: WEAPON-CHANGE-PICK serverSeq={} act={} -> seq={} weaponID={} (calling orig proxy)", serverSequence, switchAct, newSeq, currentWeaponID);
									if (g_origLayerSequenceProxy) {
										g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
									} else {
										*(int*)pOut = newSeq;
									}
									return;
								}
							}
							// Non-Necola activity or no valid random pick — seed cache
							// with the server's original sequence to prevent flickering.
							F::SModify.lastLayerPickServerSeq = serverSequence;
							F::SModify.lastLayerPickAct = switchAct;
							F::SModify.lastLayerPickSeq = serverSequence;
							// If SetIdealActivity already committed a deploy sequence for
							// the new weapon, restore locallyChosen* so the STALE-SKIP
							// guard can block subsequent stale RecvProxy calls from the
							// old weapon's activity (same reasoning as WEAPON-CHANGE-PICK).
							// CRITICAL: only restore if savedLocally* belongs to the NEW
							// weapon — if they belong to the old weapon (pickup scenario),
							// restoring would cause the new weapon to play old fire anims.
							if (savedLocallyApplied && savedLocallyChosenSeq != -1 && savedLocallyChosenAct != -1
									&& savedLocallyChosenWeaponEntIdx == currentEntIndex) {
								F::SModify.locallyChosenSeq = savedLocallyChosenSeq;
								F::SModify.locallyChosenAct = savedLocallyChosenAct;
								F::SModify.locallyApplied   = true;
								F::SModify.locallyChosenWeaponEntIdx = savedLocallyChosenWeaponEntIdx;
							}
						}
					}

					// Compute tracked activity for logging (filter ACT_VM_IDLE)
					int trackedAct = -1;
					C_BaseAnimating* pAnimForLog = reinterpret_cast<C_BaseAnimating*>(pStruct);
					if (pAnimForLog) {
						trackedAct = pAnimForLog->GetSequenceActivityOffset(serverSequence);
					}

					if (pWeapon) {
						int weaponID = GetLocalWeaponID(pWeapon);
						if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID) && !weaponChanged) {
							C_BaseAnimating* pAnim = reinterpret_cast<C_BaseAnimating*>(pStruct);
							int act = pAnim->GetSequenceActivityOffset(serverSequence);
							if (act != -1 && G::Util.isNecolaActivity(act) && !SequenceModify::ShouldSkipActivity(weaponID, act)) {
								int newSeq;
								if (F::SModify.locallyChosenAct == act && F::SModify.locallyChosenSeq != -1) {
									// Reuse the sequence that SetIdealActivity already started
									// playing locally.  This keeps local and network animations in sync,
									// eliminating the 1-frame flicker.
									newSeq = F::SModify.locallyChosenSeq;
									// Cache for subsequent calls with the same server sequence.
									F::SModify.lastLayerPickServerSeq = serverSequence;
									F::SModify.lastLayerPickAct = act;
									F::SModify.lastLayerPickSeq = newSeq;
									F::SModify.TraceMeleeRngReuse(pAnim, currentEntIndex, currentWeaponID,
										act, newSeq, "HLS_LOCAL", serverSequence);
									if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
										spdlog::info("[SeqMod] HookedLayerSequence: LOCAL-REUSE serverSeq={} act={} -> reuseSeq={} weaponID={} (calling orig proxy)", serverSequence, act, newSeq, currentWeaponID);
									}
								} else if (F::SModify.locallyApplied
											&& F::SModify.locallyChosenSeq != -1
											&& F::SModify.locallyChosenAct != -1
											&& F::SModify.locallyChosenAct != act
											&& !G::Util.IsDeployActivity(act)) {
										// STALE-SKIP with time-based expiry: only preserve stale seq
										// if locallyApplied data was set recently (< kDebounceWindow).
										float curTime = I::GlobalVars->curtime;
										if ((curTime - F::SModify.lastPickTime) >= F::SequenceModify::kDebounceWindow) {
											if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
												spdlog::info("[SeqMod] HookedLayerSequence: STALE-EXPIRED serverSeq={} act={} localAct={} age={:.3f}s weaponID={}", serverSequence, act, F::SModify.locallyChosenAct, curTime - F::SModify.lastPickTime, currentWeaponID);
											}
											F::SModify.locallyApplied = false;
											newSeq = serverSequence;
											// Seed cache with servers original seq so CACHED matches and
											// FRESH-PICK (which would cause flicker) is skipped.
											F::SModify.lastLayerPickServerSeq = serverSequence;
											F::SModify.lastLayerPickAct = act;
											F::SModify.lastLayerPickSeq = serverSequence;
										} else {
									newSeq = F::SModify.locallyChosenSeq;
										// Cache the stale entry so that subsequent RecvProxy calls with
										// the same stale (serverSeq, act) hit CACHED instead of
										// re-randomising (once STALE-SKIP is no longer active, e.g.
										// after a new action starts).
										F::SModify.lastLayerPickServerSeq = serverSequence;
										F::SModify.lastLayerPickAct       = act;
										F::SModify.lastLayerPickSeq       = newSeq;
										F::SModify.TraceMeleeRngReuse(pAnim, currentEntIndex, currentWeaponID,
											act, newSeq, "HLS_STALE", serverSequence);
										if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
											spdlog::info("[SeqMod] HookedLayerSequence: STALE-SKIP serverSeq={} staleAct={} localAct={} -> preserveSeq={} weaponID={}", serverSequence, act, F::SModify.locallyChosenAct, newSeq, currentWeaponID);
										}
								}
								} else if (F::SModify.lastLayerPickServerSeq == serverSequence
									&& F::SModify.lastLayerPickAct == act
									&& F::SModify.lastLayerPickSeq != -1) {
									// The RecvProxy fires multiple times across frames for the
									// same server sequence value.  Reuse the sequence we already
									// picked for this server sequence to avoid flickering.
									newSeq = F::SModify.lastLayerPickSeq;
									F::SModify.TraceMeleeRngReuse(pAnim, currentEntIndex, currentWeaponID,
										act, newSeq, "HLS_CACHE", serverSequence);
									if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
										spdlog::info("[SeqMod] HookedLayerSequence: CACHED serverSeq={} act={} -> cachedSeq={} weaponID={} (calling orig proxy)", serverSequence, act, newSeq, currentWeaponID);
									}
								} else {
									// Ensure viewmodel has _ncl model before selecting from its sequence pool.
									const bool canEnumerateLocalSequences =
										pAnim->CanEnumerateLocalSequences();
									newSeq = canEnumerateLocalSequences
										? pAnim->SelectRandomSequence(act)
										: serverSequence;
									// Cache this pick for subsequent calls with the same server sequence.
									F::SModify.lastLayerPickServerSeq = serverSequence;
									F::SModify.lastLayerPickAct = act;
									F::SModify.lastLayerPickSeq = newSeq;
									F::SModify.TraceMeleeRngDraw(pAnim, currentEntIndex, currentWeaponID,
										act, newSeq, canEnumerateLocalSequences
											? "HLS_UNIFORM_SELECT" : "HLS_ENGINE_SEQUENCE",
										serverSequence);
									if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
										spdlog::info("[SeqMod] HookedLayerSequence: FRESH-PICK serverSeq={} act={} -> freshSeq={} weaponID={} (calling orig proxy)", serverSequence, act, newSeq, currentWeaponID);
									}
								}
									if (newSeq != -1) {
									// Signal later hooks (which fire AFTER us in the same packet
									// per the confirmed prop ordering) to skip their own
									// randomization — this update is already handled.
									F::SModify.layerSeqChangedInThisUpdate = true;
									F::SModify.layerSeqChangedFrame = I::GlobalVars->framecount;
									// Sync viewmodel to _ncl model before writing the sequence.
									// Without this, the engine interprets the _ncl-picked sequence
									// on the original (server-reset) model where it may map to a
									// different activity — causing wrong animation for 1 frame.
									CRecvProxyData modifiedData = *pData;
									modifiedData.m_Value.m_Int = newSeq;
									if (g_origLayerSequenceProxy) {
										g_origLayerSequenceProxy(&modifiedData, pStruct, pOut);
									} else {
										*(int*)pOut = newSeq;
									}
									return;
								}
							} 
						} 
					} else  {
						if (trackedAct != ACT_VM_IDLE && G::Vars.sequenceLog) {
							spdlog::info("[SeqMod] HookedLayerSequence: NO-WEAPON serverSeq={} (direct write)", serverSequence);
						}
						*(int*)pOut = serverSequence;
						return;
					}
				}
				

			}
		}

		if (g_origLayerSequenceProxy) {
			g_origLayerSequenceProxy(pData, pStruct, pOut);
		}
	}

	// RecvProxy for m_nAnimationParity on CBaseViewModel.
	//
	// m_nAnimationParity is the layer-animation restart signal.  The server increments it
	// every time a new layer animation starts — even for consecutive same-action operations
	// where m_nLayerSequence is delta-compressed and NOT retransmitted.
	//
	// Prop ordering (confirmed by disassembly):
	//   m_nLayerSequence    fires at array index  5 → HookedLayerSequence runs FIRST.
	//   m_nAnimationParity  fires at array index 10 → this proxy runs SECOND.
	//   m_nNewSequenceParity fires at array index 13 → HookedNewSequenceParity runs THIRD.
	//
	// Critical path — consecutive same-action layer operations (e.g. melee push → push):
	// m_nLayerSequence does NOT change (delta compressed), so HookedLayerSequence does not
	// fire.  m_nAnimationParity changes (server always increments on a new action), so THIS
	// proxy handles the update: picks a new random local sequence and writes it to
	// m_nLayerSequence before the engine's PostDataUpdate restarts the animation layer.
	void HookedAnimationParity(const CRecvProxyData* pData, void* pStruct, void* pOut) {
		int newParity = pData->m_Value.m_Int;
		C_BaseViewModel* proxyViewModel =
			reinterpret_cast<C_BaseViewModel*>(pStruct);
		const int preserveServerSequence =
			GetLocalRawServerLayerSequence(proxyViewModel);
		if (!SyncLocalViewModelForPoly(
				proxyViewModel, "HookedAnimationParity",
				preserveServerSequence, false)) {
			FreshLocalDeployChoice choice{};
			if (GetFreshLocalDeployChoice(proxyViewModel, choice)) {
				SeedFreshLocalDeployChoice(choice, preserveServerSequence);
				proxyViewModel->m_nLayerSequence() = choice.sequence;
				F::SModify.lastProcessedAnimParity = newParity;
				F::SModify.animParityChosenSeq = choice.sequence;
				if (G::Vars.sequenceLog) {
					spdlog::info("[SeqMod] HookedAnimationParity: MODEL-PENDING-LOCAL parity={} localAct={} -> localSeq={} weaponEnt={}",
						newParity, choice.activity, choice.sequence,
						choice.weaponEntityIndex);
				}
				if (g_origAnimationParityProxy) {
					g_origAnimationParityProxy(pData, pStruct, pOut);
				} else {
					*(int*)pOut = newParity;
				}
				return;
			}
			F::SModify.InvalidateModelCaches();
			if (g_origAnimationParityProxy) g_origAnimationParityProxy(pData, pStruct, pOut);
			else *(int*)pOut = newParity;
			return;
		}
		ObserveModeCServerSequence(
			proxyViewModel,
			preserveServerSequence);

		const EmptyReloadNetworkResult emptyReload =
			ResolveEmptyReloadNetwork(
				proxyViewModel, preserveServerSequence, true);
		if (emptyReload.handled) {
			if (!emptyReload.layerAppliedThisFrame) {
				proxyViewModel->m_nLayerSequence() =
					emptyReload.selectedSequence;
				SeedEmptyReloadNetworkChoice(proxyViewModel,
					emptyReload, preserveServerSequence);
				F::EmptyReloadMgr.MarkLayerApplied(proxyViewModel,
					emptyReload.weapon, emptyReload.sourceActivity);
			}
			if (g_origAnimationParityProxy) {
				g_origAnimationParityProxy(pData, pStruct, pOut);
			} else {
				*(int*)pOut = newParity;
			}
			return;
		}

		// Preserve ADS on weapon switch (parity path): fires even when m_nLayerSequence
		// is delta-compressed (same sequence index across weapon models).  When a
		// deploy/draw activity is detected and ADS is not active (or the weapon just
		// changed), restore the stored ADS state and write its ADS draw sequence.
		if (G::Vars.enableAdsSupport) {
			C_BaseViewModel* pVMDeploy = reinterpret_cast<C_BaseViewModel*>(pStruct);
			if (pVMDeploy && pVMDeploy->GetClientClass()->m_ClassID == CTerrorViewModel && preserveServerSequence >= 0) {
				C_BaseAnimating* pAnimDeploy = pVMDeploy->GetBaseAnimating();
				int deployAct = pAnimDeploy ? pAnimDeploy->GetSequenceActivityOffset(preserveServerSequence) : -1;
				bool isDeployAct = (G::Util.IsDeployActivity(deployAct) || deployAct == ACT_VM_DRAW);
				LogPreserveRestoreProbe("HookedAnimationParity",
					preserveServerSequence, deployAct, isDeployAct);
				if (isDeployAct && F::AdsMgr.NeedsRemapping()) {
					C_TerrorPlayer* pLocalDeploy = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if (pLocalDeploy && !pLocalDeploy->deadflag()) {
						CheckAndExitAdsOnWeaponChange(pLocalDeploy, "HookedAnimationParity:PRESERVE");
					}
				}
				if (isDeployAct) {
					int restoreSeq = F::AdsMgr.TryRestorePreservedAdsOnDeploy(pVMDeploy, preserveServerSequence, deployAct);
					if (restoreSeq != -1) {
						if (G::Vars.adsLog) spdlog::info("[ADS] HookedAnimationParity: preserve-restore applied seq={} act={}", restoreSeq, deployAct);
						pVMDeploy->m_nLayerSequence() = restoreSeq;
						if (g_origAnimationParityProxy) {
							g_origAnimationParityProxy(pData, pStruct, pOut);
						}
						return;
					}
				}
			}
		}

		if (IsPreserveRestoreHandledForCurrentSequence(preserveServerSequence)) {
			C_BaseViewModel* pVMRestored = reinterpret_cast<C_BaseViewModel*>(pStruct);
			pVMRestored->m_nLayerSequence() = F::SModify.preserveRestoreSequence;
			if (g_origAnimationParityProxy) {
				g_origAnimationParityProxy(pData, pStruct, pOut);
			}
			return;
		}

		// ADS/MIXED protection: when ADS or MIXED is active, pass through parity signal (engine needs it
		// for animation restart) but skip all SequenceModify logic. Server sequences are
		// completely ignored during ADS/MIXED — animations come from client-side remapping.
		if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
			C_TerrorPlayer* pLocalAds = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocalAds && !pLocalAds->deadflag()) {
				if (CheckAndExitAdsOnWeaponChange(pLocalAds, "HookedAnimationParity")) {
					// Weapon changed — ADS exited, fall through to normal processing
				} else {
					C_BaseViewModel* pVMAds = reinterpret_cast<C_BaseViewModel*>(pStruct);
					if (pVMAds && pVMAds->GetClientClass()->m_ClassID == CTerrorViewModel) {
						C_BaseViewModel* pLocalVMAds = pLocalAds->m_hViewModel()->As<C_BaseViewModel*>();
						if (pLocalVMAds && pLocalVMAds->entindex() == pVMAds->entindex()) {
							C_TerrorWeapon* pActiveWeaponAds = pLocalAds->GetActiveWeapon()->As<C_TerrorWeapon*>();
							int activeWeaponEntIdx = pActiveWeaponAds ? pActiveWeaponAds->entindex() : -1;
							if (G::Vars.adsLog) spdlog::info("[ADS] HookedAnimationParity: ADS-BLOCK parity={}", newParity);
							const bool layerHandledThisFrame =
								WasLocalAdsLayerHandledThisFrame(pLocalVMAds);
							if(layerHandledThisFrame) {
								F::SModify.lastProcessedAnimParity = newParity;
								F::SModify.animParityChosenSeq = pLocalVMAds->m_nLayerSequence();
								if(G::Vars.adsLog) spdlog::info("[ADS] HookedAnimationParity: ADS-SKIP-LAYER-HANDLED parity={} seq={}",
									newParity, F::SModify.animParityChosenSeq);
								if(g_origAnimationParityProxy) {
									g_origAnimationParityProxy(pData, pStruct, pOut);
								}
								return;
							}
							// Write ADS-remapped layer sequence before passing through parity.
							// Parity change signals the engine to restart the animation layer —
							// we must ensure m_nLayerSequence holds the ADS version (not a
							// residual sequence from a previous action).
							// LOCAL-REUSE: prefer the pre-chosen local sequence over a fresh
							// random pick to avoid restarting with a different variant.
							int adsSeq = ResolveLocalAdsParitySequence(pLocalVMAds,
								activeWeaponEntIdx, preserveServerSequence,
								"HookedAnimationParity", newParity);
							if (adsSeq != -1) {
								// Write ADS sequence directly to m_nLayerSequence before the
								// parity proxy fires — the engine will restart the animation
								// layer using whatever sequence is in m_nLayerSequence.
								pLocalVMAds->m_nLayerSequence() = adsSeq;
								F::SModify.layerSeqChangedInThisUpdate = true;
								F::SModify.layerSeqChangedFrame = I::GlobalVars
									? I::GlobalVars->framecount : -1;
								F::SModify.lastProcessedAnimParity = newParity;
								F::SModify.animParityChosenSeq = adsSeq;
								MarkLocalAdsLayerHandled(pLocalVMAds);
								// Pass through parity to original proxy (engine needs the restart signal)
								if (g_origAnimationParityProxy) {
									g_origAnimationParityProxy(pData, pStruct, pOut);
								}
								return;
							} else {
								// ADS remap failed: if it's a reload/melee action, exit ADS
								// and fall through to normal processing.
								if (CheckAndExitAdsOnMissingAction(pLocalVMAds, preserveServerSequence, "HookedAnimationParity")) {
									// ADS exited — fall through to normal processing
								} else {
									// Deploy activity while ADS is active (e.g. ladder exit
									// re-equips the weapon — only reachable here if
									// HookedLayerSequence didn't fire due to delta compression).
									// Silently exit ADS so the normal deploy plays.
									C_BaseAnimating* pAnimDeploy = pLocalVMAds->GetBaseAnimating();
									int deployAct = (pAnimDeploy && preserveServerSequence >= 0)
										? pAnimDeploy->GetSequenceActivityOffset(preserveServerSequence)
										: -1;
									if (G::Util.IsDeployActivity(deployAct) && F::AdsMgr.IsAdsActive()) {
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedAnimationParity: deploy act={} while ADS active, SilentExitADS", deployAct);
										F::AdsMgr.SilentExitADS();
									} else {
										// Non-remappable activity — fall through to normal processing.
										// The original parity proxy is called at the end of the function.
										// This avoids blocking legitimate sequences (e.g. weapon
										// pickup DRAW) when weapon-change detection hasn't caught up yet.
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedAnimationParity: ADS-BLOCK parity={} no remap, passthrough (localServerLayerSeq={})", newParity, preserveServerSequence);
									}
								}
							}
						}
					}
				}
			}
		}

		// ADS residual sequence cleanup: after exiting ADS/MIXED, m_nLayerSequence may still
		// hold an ADS-remapped sequence from the previous state. When the server sends the same
		// action again (e.g. consecutive fire), m_nLayerSequence doesn't change (delta compression)
		// so HookedLayerSequence doesn't fire. But parity always changes, so we get here.
		// Restore m_nLayerSequence to the server's raw value to ensure normal animations play.
		//
		// Guard: skip when HookedLayerSequence already handled this frame (layerSeqChangedInThisUpdate).
		// In that case, HLS intentionally randomized m_nLayerSequence — overwriting it here would undo
		// the randomization and cause the server's original sequence to play instead of the local pick.
		if (G::Vars.enableAdsSupport && !F::AdsMgr.NeedsRemapping()
				&& !(F::SModify.layerSeqChangedInThisUpdate && F::SModify.layerSeqChangedFrame == I::GlobalVars->framecount)) {
			int rawServerSeq = preserveServerSequence;
			if (rawServerSeq >= 0) {
				C_BaseViewModel* pVMCheck = reinterpret_cast<C_BaseViewModel*>(pStruct);
				if (pVMCheck && pVMCheck->GetClientClass()->m_ClassID == CTerrorViewModel) {
					C_TerrorPlayer* pLocalCheck = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if (pLocalCheck && !pLocalCheck->deadflag()) {
						C_BaseViewModel* pLocalVMCheck = pLocalCheck->m_hViewModel()->As<C_BaseViewModel*>();
						if (pLocalVMCheck && pLocalVMCheck->entindex() == pVMCheck->entindex()) {
							int currentLayerSeq = pVMCheck->m_nLayerSequence();
							if (currentLayerSeq != rawServerSeq) {
								if (G::Vars.adsLog) spdlog::info("[ADS] HookedAnimationParity: ADS-CLEANUP restoring m_nLayerSequence from {} to rawServer={}", currentLayerSeq, rawServerSeq);
								pVMCheck->m_nLayerSequence() = rawServerSeq;
							}
						}
					}
				}
			}
		}

		if (G::Vars.animSequenceModify) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_BaseViewModel* pViewModel = reinterpret_cast<C_BaseViewModel*>(pStruct);
				if (pViewModel && pViewModel->GetClientClass()->m_ClassID == CTerrorViewModel) {
					C_BaseViewModel* pLocalVM = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
					if (pLocalVM && pLocalVM->entindex() == pViewModel->entindex()) {
						int currentFrame = I::GlobalVars->framecount;

						// Detect weapon change directly (HookedLayerSequence might not
						// have fired if m_nLayerSequence was delta-compressed).
						C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
						int currentEntIndex = pWeapon ? pWeapon->entindex() : -1;
						int currentWeaponID = pWeapon ? GetLocalWeaponID(pWeapon) : -1;
						if(G::Util.IsSequenceModifyEnabledForWeapon(currentWeaponID)) {
							if (G::Vars.sequenceLog) {
								int rawServerSequence = preserveServerSequence;
								int rawServerAct = (rawServerSequence >= 0) ? pViewModel->GetSequenceActivityOffset(rawServerSequence) : -1;
								int vmSeq = pViewModel->m_nLayerSequence();
								int vmAct = (vmSeq >= 0) ? pViewModel->GetSequenceActivityOffset(vmSeq) : -1;
								int cacheAct = (F::SModify.animParityChosenSeq >= 0)
									? pViewModel->GetSequenceActivityOffset(F::SModify.animParityChosenSeq) : -1;
								spdlog::info("[SeqMod] HookedAnimationParity: DIAG parity={} serverSeq={} serverAct={} vmSeq={} vmAct={} weaponID={} entIdx={}",
									newParity, rawServerSequence, rawServerAct, vmSeq, vmAct, currentWeaponID, currentEntIndex);
								spdlog::info("[SeqMod] HookedAnimationParity: DIAG-CACHE parity={} cacheSeq={} cacheAct={} localSeq={} localAct={} lastParity={}",
									newParity, F::SModify.animParityChosenSeq, cacheAct, F::SModify.locallyChosenSeq, F::SModify.locallyChosenAct, F::SModify.lastProcessedAnimParity);
							}
							if (F::SModify.weaponEntIndex != -1 && currentEntIndex != F::SModify.weaponEntIndex) {
								F::SModify.weaponEntIndex = currentEntIndex;
								F::SModify.weaponChangedFrame = currentFrame;
								// Clear all caches — sequences from the old weapon are invalid.
								F::SModify.lastProcessedAnimParity = -1;
								F::SModify.animParityChosenSeq = -1;
								// Only clear locallyChosen* if they DON'T belong to the new
								// weapon.  SetIdealActivity may have already fired for the new
								// weapon's deploy action BEFORE this RecvProxy detected the
								// weapon change.  In that case, locallyChosen* holds the
								// correct deploy sequence/activity for the new weapon and must
								// be preserved — clearing them creates a dead-lock where
								// WEAPON-CHANGE-STALE-SKIP waits for a FORCE-APPLY that
								// already happened.
								if (F::SModify.locallyChosenWeaponEntIdx != currentEntIndex) {
									F::SModify.locallyChosenSeq = -1;
									F::SModify.locallyChosenAct = -1;
									F::SModify.locallyApplied = false;
									F::SModify.locallyChosenWeaponEntIdx = -1;
								}
								F::SModify.lastLayerPickServerSeq = -1;
								F::SModify.lastLayerPickSeq = -1;
								if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: WEAPON-CHANGE newEntIdx={} parity={} locallyPreserved={} weaponID={}", currentEntIndex, newParity, (F::SModify.locallyChosenWeaponEntIdx == currentEntIndex), currentWeaponID);
							}

							// If a weapon change happened this frame (detected by us or by
							// HookedLayerSequence), skip modification entirely — the stale
							// m_nLayerSequence from the old weapon maps to a different activity
							// on the new weapon's model, so GetSequenceActivityOffset and
							// SelectRandomSequence would produce wrong results.
							bool weaponChangedThisFrame = (F::SModify.weaponChangedFrame == currentFrame);
							if (weaponChangedThisFrame) {
								// Always seed lastProcessedAnimParity so that subsequent
								// frames with the same parity don't fall through to
								// FRESH-PICK (which would interpret the stale
								// m_nLayerSequence on the new weapon's model).
								F::SModify.lastProcessedAnimParity = newParity;
								// Priority 1: If SetIdealActivity already ran for the new
								// weapon (locallyApplied && weapon matches), it FORCE-APPLYed
								// the correct sequence to m_nLayerSequence.  Seed the parity
								// cache with locallyChosenSeq so CACHED-PARITY replays it.
								// Priority 2: If HookedLayerSequence already ran
								// (lastLayerPickServerSeq != -1), m_nLayerSequence holds
								// the new weapon's deploy sequence — cache it.
								// Fallback: neither ran — m_nLayerSequence is stale from
								// the old weapon.  Set animParityChosenSeq = -1 so
								// CACHED-PARITY is skipped; the parity-already-processed
								// guard prevents FRESH-PICK from running with stale data.
								if (F::SModify.locallyApplied
										&& F::SModify.locallyChosenWeaponEntIdx == currentEntIndex
										&& F::SModify.locallyChosenSeq != -1) {
									F::SModify.animParityChosenSeq = F::SModify.locallyChosenSeq;
									if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: SKIP-WEAPON-CHANGED parity={} locallySeeded seq={} act={} weaponID={} (calling orig proxy)", newParity, F::SModify.locallyChosenSeq, F::SModify.locallyChosenAct, currentWeaponID);
								} else if (F::SModify.lastLayerPickServerSeq != -1) {
									F::SModify.animParityChosenSeq = pViewModel->m_nLayerSequence();
									if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: SKIP-WEAPON-CHANGED parity={} layerSeeded seq={} weaponID={} (calling orig proxy)", newParity, F::SModify.animParityChosenSeq, currentWeaponID);
								} else {
									F::SModify.animParityChosenSeq = -1;
									if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: SKIP-WEAPON-CHANGED parity={} noCache weaponID={} (calling orig proxy)", newParity, currentWeaponID);
								}
							} else {
								// If HookedLayerSequence already handled this update in the same
								// packet (same frame), skip — it picked a sequence and wrote
								// m_nLayerSequence.  Use framecount to distinguish same-packet
								// flags from stale flags left over from a previous packet where
								// HookedNewSequenceParity did not fire to reset the flag.
								bool layerHandledThisFrame = F::SModify.layerSeqChangedInThisUpdate
									&& (F::SModify.layerSeqChangedFrame == currentFrame);
								if (!layerHandledThisFrame) {
									// The RecvProxy fires on every received server tick snapshot
									// that contains the updated parity, meaning multiple calls with
									// the SAME parity value arrive across consecutive frames.  If we
									// already picked a sequence for this parity, reuse it — picking
									// a new random sequence each frame causes visible flickering
									// (e.g. push anim 1 first few frames → switch to push anim 2).
									if (newParity == F::SModify.lastProcessedAnimParity && F::SModify.animParityChosenSeq != -1) {
										// Skip-option safety: when current server action is configured
										// to bypass SequenceModify (e.g. single-shotgun fire/melee),
										// never replay parity cache. Otherwise parity wrap-around
										// (0..3 cycle) can hit stale cache on the 4th action and
										// overwrite shove with unrelated cached sequences.
										int rawServerSequence = preserveServerSequence;
										int rawServerActivity = (rawServerSequence >= 0) ? pViewModel->GetSequenceActivityOffset(rawServerSequence) : -1;
										if (currentWeaponID != -1 && rawServerActivity != -1
												&& SequenceModify::ShouldSkipActivity(currentWeaponID, rawServerActivity)) {
											F::SModify.lastProcessedAnimParity = newParity;
											F::SModify.animParityChosenSeq = -1;
										} else {
										// STALE guard: if locallyApplied is true and the cached
										// sequence's activity differs from the locally-chosen
										// activity, the parity cache is stale (from a previous
										// action, e.g. fire cached while reload was FORCE-APPLYed).
										// Use the locally-chosen sequence instead and update cache.
										int cachedAct = pViewModel->GetSequenceActivityOffset(F::SModify.animParityChosenSeq);
										if (F::SModify.locallyApplied
												&& F::SModify.locallyChosenAct != -1
												&& F::SModify.locallyChosenSeq != -1
												&& cachedAct != F::SModify.locallyChosenAct
												&& !G::Util.IsDeployActivity(cachedAct)) {
											pViewModel->m_nLayerSequence() = F::SModify.locallyChosenSeq;
											F::SModify.animParityChosenSeq = F::SModify.locallyChosenSeq;
											F::SModify.layerSeqChangedInThisUpdate = true;
											F::SModify.layerSeqChangedFrame = currentFrame;
											F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), currentEntIndex, currentWeaponID,
												F::SModify.locallyChosenAct, F::SModify.locallyChosenSeq, "HAP_STALE_PARITY", -1, newParity);
											if (cachedAct != ACT_VM_IDLE && G::Vars.sequenceLog) {
												spdlog::info("[SeqMod] HookedAnimationParity: STALE-PARITY-SKIP parity={} staleCachedAct={} localAct={} -> preserveSeq={} weaponID={}", newParity, cachedAct, F::SModify.locallyChosenAct, F::SModify.locallyChosenSeq, currentWeaponID);
											}
										} else {
											pViewModel->m_nLayerSequence() = F::SModify.animParityChosenSeq;
											F::SModify.layerSeqChangedInThisUpdate = true;
											F::SModify.layerSeqChangedFrame = currentFrame;
											F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), currentEntIndex, currentWeaponID,
												cachedAct, F::SModify.animParityChosenSeq, "HAP_CACHE", -1, newParity);
											if (cachedAct != ACT_VM_IDLE && G::Vars.sequenceLog) {
												spdlog::info("[SeqMod] HookedAnimationParity: CACHED-PARITY parity={} -> seq={} act={} weaponID={}", newParity, F::SModify.animParityChosenSeq, cachedAct, currentWeaponID);
											}
										}
										}
									} else {
										// Guard: if lastProcessedAnimParity already matches
										// newParity but animParityChosenSeq is -1, this parity
										// was handled by SKIP-WEAPON-CHANGED without a valid
										// cached sequence (HLS didn't fire, m_nLayerSequence is
										// stale from old weapon).
										//
										// Recovery priority 1: SetIdealActivity may have picked
										// the correct deploy sequence AFTER the initial noCache.
										// Re-check locallyApplied: if the current weapon now
										// owns a valid sequence, seed the cache and write it to
										// m_nLayerSequence.
										//
										// Recovery priority 2: SetIdealActivity may never run
										// for this deploy (e.g. rapid melee weapon pickup where
										// the deploy is entirely server-initiated).  In that case,
										// try FRESH-PICK from the current m_nLayerSequence.
										// Even though the value might be stale from the old weapon,
										// GetSequenceActivityOffset runs on the new weapon's model
										// and the isNecolaActivity filter prevents wrong-activity
										// picks.  For melee-to-melee switches the stale sequence
										// typically maps to the same deploy activity.
										//
										// Without recovery, rapidly switching melee weapons (where
										// parity stays the same due to delta compression) causes
										// STALE-SKIP to block indefinitely, showing IDLE instead
										// of the deploy animation.
										if (newParity == F::SModify.lastProcessedAnimParity) {
											int recoveryServerSeq = preserveServerSequence;
											int recoveryServerAct = (pViewModel && recoveryServerSeq >= 0)
												? pViewModel->GetSequenceActivityOffset(recoveryServerSeq) : -1;
											if (currentWeaponID != -1 && recoveryServerAct != -1
													&& SequenceModify::ShouldSkipActivity(currentWeaponID, recoveryServerAct)) {
												// Skip-option safety: once parity cache is cleared for
												// skipped actions, never run stale recovery/deploy
												// fallback in the same parity cycle.
												F::SModify.lastProcessedAnimParity = newParity;
												F::SModify.animParityChosenSeq = -1;
												if (G::Vars.sequenceLog) {
													spdlog::info("[SeqMod] HookedAnimationParity: STALE-SKIP-BLOCK parity={} seq={} act={} weaponID={}",
														newParity, recoveryServerSeq, recoveryServerAct, currentWeaponID);
												}
											} else if (F::SModify.locallyApplied
													&& F::SModify.locallyChosenWeaponEntIdx == currentEntIndex
													&& F::SModify.locallyChosenSeq != -1) {
												// Priority 1: SetIdealActivity FORCE-APPLYed
												F::SModify.animParityChosenSeq = F::SModify.locallyChosenSeq;
												pViewModel->m_nLayerSequence() = F::SModify.locallyChosenSeq;
												F::SModify.layerSeqChangedInThisUpdate = true;
												F::SModify.layerSeqChangedFrame = currentFrame;
												if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: STALE-SKIP-RECOVER parity={} -> localSeq={} localAct={} weaponID={}", newParity, F::SModify.locallyChosenSeq, F::SModify.locallyChosenAct, currentWeaponID);
											} else if (pWeapon) {
												// Priority 2: FRESH-PICK from the handle-bound
												// local raw server sequence
												// server value, not m_nLayerSequence which may hold
												// a previously randomized sequence)
												int weaponID = GetLocalWeaponID(pWeapon);
												if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID)) {
													int currentLayerSeq = preserveServerSequence;
													int staleAct = (currentLayerSeq >= 0) ? pViewModel->GetSequenceActivityOffset(currentLayerSeq) : -1;
													// Deploy-activity fallback: if the local raw sequence
													// maps to a non-Necola activity (e.g.
													// switching between different weapon types
													// where the value is from the old weapon),
													// try all known deploy activities since weapon
													// changes always start with a deploy animation.
													// Different weapon types use different deploy
													// activities: ACT_VM_DEPLOY_LAYER (primary/pistol),
													// ACT_VM_DEPLOY_SNIPER_LAYER (snipers),
													// ACT_VM_DRAW (melee), etc.
													if (!(staleAct != -1 && G::Util.isNecolaActivity(staleAct) && !SequenceModify::ShouldSkipActivity(weaponID, staleAct))) {
														static const int deployActivities[] = {
															ACT_VM_DEPLOY_LAYER, ACT_VM_DEPLOY_SNIPER_LAYER,
															ACT_VM_DRAW, ACT_VM_DEPLOY_GASCAN,
															ACT_VM_DEPLOY_MOLOTOV_LAYER, ACT_VM_DEPLOY_PAINPILLS_LAYER,
															ACT_VM_DEPLOY_PIPEBOMB_LAYER
														};
														for (int da : deployActivities) {
															if (G::Util.isNecolaActivity(da) && !SequenceModify::ShouldSkipActivity(weaponID, da)
																	&& pViewModel->SelectRandomSequence(da) != -1) {
																staleAct = da;
																break;
															}
														}
														if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: STALE-SKIP-DEPLOY-FALLBACK parity={} act={} weaponID={}", newParity, staleAct, currentWeaponID);
													}
													if (staleAct != -1 && G::Util.isNecolaActivity(staleAct) && !SequenceModify::ShouldSkipActivity(weaponID, staleAct)) {
														// Prefer the server's raw sequence when it
														// maps to the correct activity on the current
														// model.  Delta compression guarantees that
														// when HLS doesn't fire, the handle-bound raw value
														// == the server's intended deploy sequence.
														// SelectRandomSequence may run on a stale
														// viewmodel model (old weapon) if PostDataUpdate
														// hasn't updated yet.  A sequence valid on the
														// old model may map to a different activity
														// (e.g. attack) on the new weapon's model.
															int freshSeq = -1;
															if (preserveServerSequence != -1) {
																int rawAct = pViewModel->GetSequenceActivityOffset(preserveServerSequence);
																if (rawAct == staleAct) {
																	freshSeq = preserveServerSequence;
																}
															}
															if (freshSeq == -1) {
																freshSeq = pViewModel->SelectRandomSequence(staleAct);
															}
															if (freshSeq != -1) {
															F::SModify.animParityChosenSeq = freshSeq;
															pViewModel->m_nLayerSequence() = freshSeq;
															F::SModify.locallyChosenSeq = freshSeq;
															F::SModify.locallyChosenAct = staleAct;
															F::SModify.locallyApplied = true;
															F::SModify.lastPickTime = I::GlobalVars->curtime;
															F::SModify.locallyChosenWeaponEntIdx = currentEntIndex;
															F::SModify.layerSeqChangedInThisUpdate = true;
															F::SModify.layerSeqChangedFrame = currentFrame;
															if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: STALE-SKIP-FRESH-PICK parity={} act={} -> freshSeq={} weaponID={}", newParity, staleAct, freshSeq, currentWeaponID);
														} else {
															if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: WEAPON-CHANGE-STALE-SKIP parity={} (no valid fresh pick) weaponID={}", newParity, currentWeaponID);
														}
													} else {
														if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: WEAPON-CHANGE-STALE-SKIP parity={} (non-Necola stale act={}) weaponID={}", newParity, staleAct, currentWeaponID);
													}
												} else {
													if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: WEAPON-CHANGE-STALE-SKIP parity={} (waiting for deploy) weaponID={}", newParity, currentWeaponID);
												}
											} else {
												if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: WEAPON-CHANGE-STALE-SKIP parity={} (waiting for deploy) weaponID={}", newParity, currentWeaponID);
											}
										} else if (pWeapon) {
											int weaponID = GetLocalWeaponID(pWeapon);
											if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID)) {
												// Use the handle-bound local raw server value as input,
												// consistent with ADS-BLOCK logic. m_nLayerSequence may
												// hold a previously randomized value from HookedLayerSequence.
												int currentLayerSeq = preserveServerSequence;
												int act = (currentLayerSeq >= 0) ? pViewModel->GetSequenceActivityOffset(currentLayerSeq) : -1;
												// Deploy-activity fallback: if the local raw sequence
												// maps to a non-Necola activity on the current
												// weapon's model (e.g. switching between
												// different weapon types where both values
												// are from the old weapon), try all known
												// deploy activities since weapon changes
												// always start with deploy.  Different weapon
												// types use different deploy activities:
												// ACT_VM_DEPLOY_LAYER (primary/pistol),
												// ACT_VM_DEPLOY_SNIPER_LAYER (snipers),
												// ACT_VM_DRAW (melee), etc.
												if (!(act != -1 && G::Util.isNecolaActivity(act) && !SequenceModify::ShouldSkipActivity(weaponID, act))
														&& F::SModify.weaponChangedFrame > 0
														&& (currentFrame - F::SModify.weaponChangedFrame) < 100) {
													static const int deployActivities[] = {
														ACT_VM_DEPLOY_LAYER, ACT_VM_DEPLOY_SNIPER_LAYER,
														ACT_VM_DRAW, ACT_VM_DEPLOY_GASCAN,
														ACT_VM_DEPLOY_MOLOTOV_LAYER, ACT_VM_DEPLOY_PAINPILLS_LAYER,
														ACT_VM_DEPLOY_PIPEBOMB_LAYER
													};
													for (int da : deployActivities) {
														if (G::Util.isNecolaActivity(da) && !SequenceModify::ShouldSkipActivity(weaponID, da)
																&& pViewModel->SelectRandomSequence(da) != -1) {
															act = da;
															break;
														}
													}
													if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedAnimationParity: PARITY-DEPLOY-FALLBACK parity={} act={} weaponID={}", newParity, act, currentWeaponID);
												}
												if (act != -1 && G::Util.isNecolaActivity(act) && !SequenceModify::ShouldSkipActivity(weaponID, act)) {
													int newSeq;
													const bool canReuseLocal = SequenceModify::IsMeleeRandomActivity(act)
														? F::SModify.CanReuseLocalChoice(act, currentEntIndex, I::GlobalVars->curtime)
														: (F::SModify.locallyChosenAct == act && F::SModify.locallyChosenSeq != -1);
													if (canReuseLocal) {
														newSeq = F::SModify.locallyChosenSeq;
														F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), currentEntIndex, currentWeaponID,
															act, newSeq, "HAP_LOCAL", -1, newParity);
														if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
															spdlog::info("[SeqMod] HookedAnimationParity: LOCAL-REUSE parity={} act={} -> reuseSeq={} weaponID={}", newParity, act, newSeq, currentWeaponID);
														}
													} else if (F::SModify.locallyApplied
															&& F::SModify.locallyChosenSeq != -1
															&& F::SModify.locallyChosenAct != -1
															&& F::SModify.locallyChosenAct != act
															&& !G::Util.IsDeployActivity(act)) {
														// STALE-SKIP: m_nLayerSequence contains a stale
														// sequence from a previous action (e.g. fire) while
														// a new action (e.g. reload) was already FORCE-APPLYed.
														// Reuse the locally-applied sequence (visual no-op).
														// EXCEPTION: deploy activities bypass STALE-SKIP —
														// they represent a fresh weapon-equip (e.g. ladder
														// exit) and must always play via FRESH-PICK.
														// STALE-SKIP with time-based expiry (same as HookedLayerSequence)
														float curTime = I::GlobalVars->curtime;
														if ((curTime - F::SModify.lastPickTime) >= F::SequenceModify::kDebounceWindow) {
															if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
																spdlog::info("[SeqMod] HookedAnimationParity: STALE-EXPIRED parity={} act={} localAct={} age={:.3f}s weaponID={}", newParity, act, F::SModify.locallyChosenAct, curTime - F::SModify.lastPickTime, currentWeaponID);
															}
															F::SModify.locallyApplied = false;
															newSeq = preserveServerSequence;
														} else {
															newSeq = F::SModify.locallyChosenSeq;
															F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), currentEntIndex, currentWeaponID,
																act, newSeq, "HAP_STALE", -1, newParity);
															if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
																spdlog::info("[SeqMod] HookedAnimationParity: STALE-SKIP parity={} staleAct={} localAct={} -> preserveSeq={} weaponID={}", newParity, act, F::SModify.locallyChosenAct, newSeq, currentWeaponID);
															}
														}
													} else {
														bool selectedFromServer = false;
														// For recent weapon changes, prefer the
														// server's raw sequence (same reasoning as
														// STALE-SKIP-FRESH-PICK: SelectRandomSequence
														// may run on a stale viewmodel model where
														// the picked seq maps to a different activity
														// on the new weapon's model).
														if (preserveServerSequence != -1
																&& F::SModify.weaponChangedFrame > 0
																&& (currentFrame - F::SModify.weaponChangedFrame) < 100) {
															int rawAct = pViewModel->GetSequenceActivityOffset(preserveServerSequence);
															if (rawAct == act) {
																newSeq = preserveServerSequence;
																selectedFromServer = true;
															} else {
																newSeq = pViewModel->SelectRandomSequence(act);
															}
														} else {
															newSeq = pViewModel->SelectRandomSequence(act);
														}
														if (selectedFromServer) {
															F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), currentEntIndex, currentWeaponID,
																act, newSeq, "HAP_SERVER_SEQUENCE", preserveServerSequence, newParity);
														} else {
															F::SModify.TraceMeleeRngDraw(pViewModel->GetBaseAnimating(), currentEntIndex, currentWeaponID,
																act, newSeq, "HAP_UNIFORM_SELECT", -1, newParity);
														}
														if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
															spdlog::info("[SeqMod] HookedAnimationParity: FRESH-PICK parity={} act={} -> freshSeq={} weaponID={}", newParity, act, newSeq, currentWeaponID);
														}
													}
													if (newSeq != -1) {
														pViewModel->m_nLayerSequence() = newSeq;
														F::SModify.layerSeqChangedInThisUpdate = true;
														F::SModify.layerSeqChangedFrame = currentFrame;
														// Cache this pick so subsequent calls with the same
														// parity (across frames) reuse the same sequence.
														F::SModify.lastProcessedAnimParity = newParity;
														F::SModify.animParityChosenSeq = newSeq;
													}
												}
											}
										}
									}
								} else {
									// HookedLayerSequence already handled this frame.  Cache
									// the sequence it wrote so that subsequent frames with the
									// same parity reuse it instead of picking fresh.
									int currentLayerSeq = pViewModel->m_nLayerSequence();
									F::SModify.lastProcessedAnimParity = newParity;
									F::SModify.animParityChosenSeq = currentLayerSeq;
									int trackedAct = pViewModel->GetSequenceActivityOffset(currentLayerSeq);
									
									if (trackedAct != ACT_VM_IDLE && G::Vars.sequenceLog) {
										spdlog::info("[SeqMod] HookedAnimationParity: SKIP-LAYER-HANDLED parity={} layerSeq={} act={} weaponID={}", newParity, currentLayerSeq, trackedAct, currentWeaponID);
									}
									
								}
							}
						}
						
					}
				}
			}
		}

		if (g_origAnimationParityProxy) {
			g_origAnimationParityProxy(pData, pStruct, pOut);
		}
	}

	// RecvProxy for m_nNewSequenceParity on CBaseViewModel.
	//
	// Following the SourceSDK 2013 approach: the server flips this parity counter every time it
	// wants to restart a weapon animation, even if the sequence index is unchanged (delta
	// compression suppresses resends of identical m_nLayerSequence values). This makes
	// m_nNewSequenceParity the universal per-action-start signal — it fires for ALL weapon
	// actions: fire, push (weapon melee), melee weapon attacks, reload, draw, etc.
	//
	// Key mechanism: we pick a new random variant, then invoke g_origLayerSequenceProxy to
	// write the chosen sequence to m_nLayerSequence.  The engine's PostDataUpdate() will then
	// detect the m_nLayerSequence change and trigger the animation restart.
	// The parity original proxy is called afterwards to keep engine parity state consistent.
	//
	// Prop ordering (confirmed by disassembly):
	//   m_nLayerSequence    fires at array index  5 → HookedLayerSequence runs FIRST.
	//   m_nAnimationParity  fires at array index 10 → HookedAnimationParity runs SECOND.
	//   m_nNewSequenceParity fires at array index 13 → this proxy runs THIRD.
	// When m_nLayerSequence or m_nAnimationParity already handled the update in this packet,
	// layerSeqChangedInThisUpdate is true and we skip to avoid double-randomization.
	//
	// Critical path — consecutive same-action operations:
	// When the server performs the same action twice (e.g., fire → fire), m_nLayerSequence
	// does NOT change (delta compression suppresses the retransmit).  Only m_nNewSequenceParity
	// changes (server always flips it on a new action).  In this case layerSeqChangedInThisUpdate
	// is false, so this proxy handles the update: it picks a new random sequence and writes it
	// to m_nLayerSequence via g_origLayerSequenceProxy.
	void HookedNewSequenceParity(const CRecvProxyData* pData, void* pStruct, void* pOut) {
		int newParity = pData->m_Value.m_Int;
		C_BaseViewModel* proxyViewModel =
			reinterpret_cast<C_BaseViewModel*>(pStruct);
		const int preserveServerSequence =
			GetLocalRawServerLayerSequence(proxyViewModel);
		if (!SyncLocalViewModelForPoly(
				proxyViewModel, "HookedNewSequenceParity",
				preserveServerSequence, false)) {
			FreshLocalDeployChoice choice{};
			if (GetFreshLocalDeployChoice(proxyViewModel, choice)) {
				SeedFreshLocalDeployChoice(choice, preserveServerSequence);
				proxyViewModel->m_nLayerSequence() = choice.sequence;
				F::SModify.animParityChosenSeq = choice.sequence;
				if (G::Vars.sequenceLog) {
					spdlog::info("[SeqMod] HookedNewSequenceParity: MODEL-PENDING-LOCAL parity={} localAct={} -> localSeq={} weaponEnt={}",
						newParity, choice.activity, choice.sequence,
						choice.weaponEntityIndex);
				}
				if (g_origNewSequenceParityProxy) {
					g_origNewSequenceParityProxy(pData, pStruct, pOut);
				} else {
					*(int*)pOut = newParity;
				}
				return;
			}
			F::SModify.InvalidateModelCaches();
			if (g_origNewSequenceParityProxy) g_origNewSequenceParityProxy(pData, pStruct, pOut);
			else *(int*)pOut = newParity;
			return;
		}
		ObserveModeCServerSequence(
			proxyViewModel,
			preserveServerSequence);

		const EmptyReloadNetworkResult emptyReload =
			ResolveEmptyReloadNetwork(
				proxyViewModel, preserveServerSequence, true);
		if (emptyReload.handled) {
			if (!emptyReload.layerAppliedThisFrame) {
				proxyViewModel->m_nLayerSequence() =
					emptyReload.selectedSequence;
				SeedEmptyReloadNetworkChoice(proxyViewModel,
					emptyReload, preserveServerSequence);
				F::EmptyReloadMgr.MarkLayerApplied(proxyViewModel,
					emptyReload.weapon, emptyReload.sourceActivity);
			}
			if (g_origNewSequenceParityProxy) {
				g_origNewSequenceParityProxy(pData, pStruct, pOut);
			} else {
				*(int*)pOut = newParity;
			}
			return;
		}

		// Preserve ADS on weapon switch (parity path): fires even when m_nLayerSequence
		// is delta-compressed (same sequence index across weapon models).  When a
		// deploy/draw activity is detected and ADS is not active (or the weapon just
		// changed), restore the stored ADS state and write its ADS draw sequence.
		if (G::Vars.enableAdsSupport) {
			C_BaseViewModel* pVMDeploy = reinterpret_cast<C_BaseViewModel*>(pStruct);
			if (pVMDeploy && pVMDeploy->GetClientClass()->m_ClassID == CTerrorViewModel && preserveServerSequence >= 0) {
				C_BaseAnimating* pAnimDeploy = pVMDeploy->GetBaseAnimating();
				int deployAct = pAnimDeploy ? pAnimDeploy->GetSequenceActivityOffset(preserveServerSequence) : -1;
				bool isDeployAct = (G::Util.IsDeployActivity(deployAct) || deployAct == ACT_VM_DRAW);
				LogPreserveRestoreProbe("HookedNewSequenceParity",
					preserveServerSequence, deployAct, isDeployAct);
				if (isDeployAct && F::AdsMgr.NeedsRemapping()) {
					C_TerrorPlayer* pLocalDeploy = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if (pLocalDeploy && !pLocalDeploy->deadflag()) {
						CheckAndExitAdsOnWeaponChange(pLocalDeploy, "HookedNewSequenceParity:PRESERVE");
					}
				}
				if (isDeployAct) {
					int restoreSeq = F::AdsMgr.TryRestorePreservedAdsOnDeploy(pVMDeploy, preserveServerSequence, deployAct);
					if (restoreSeq != -1) {
						if (G::Vars.adsLog) spdlog::info("[ADS] HookedNewSequenceParity: preserve-restore applied seq={} act={}", restoreSeq, deployAct);
						pVMDeploy->m_nLayerSequence() = restoreSeq;
						if (g_origNewSequenceParityProxy) {
							g_origNewSequenceParityProxy(pData, pStruct, pOut);
						}
						return;
					}
				}
			}
		}

		if (IsPreserveRestoreHandledForCurrentSequence(preserveServerSequence)) {
			C_BaseViewModel* pVMRestored = reinterpret_cast<C_BaseViewModel*>(pStruct);
			pVMRestored->m_nLayerSequence() = F::SModify.preserveRestoreSequence;
			if (g_origNewSequenceParityProxy) {
				g_origNewSequenceParityProxy(pData, pStruct, pOut);
			}
			return;
		}

		// ADS/MIXED protection: when ADS or MIXED is active, pass through parity signal.
		if (G::Vars.enableAdsSupport && F::AdsMgr.NeedsRemapping()) {
			C_TerrorPlayer* pLocalAds = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocalAds && !pLocalAds->deadflag()) {
				if (CheckAndExitAdsOnWeaponChange(pLocalAds, "HookedNewSequenceParity")) {
					// Weapon changed — ADS exited, fall through to normal processing
				} else {
					C_BaseViewModel* pVMAds = reinterpret_cast<C_BaseViewModel*>(pStruct);
					if (pVMAds && pVMAds->GetClientClass()->m_ClassID == CTerrorViewModel) {
						C_BaseViewModel* pLocalVMAds = pLocalAds->m_hViewModel()->As<C_BaseViewModel*>();
						if (pLocalVMAds && pLocalVMAds->entindex() == pVMAds->entindex()) {
							C_TerrorWeapon* pActiveWeaponAds = pLocalAds->GetActiveWeapon()->As<C_TerrorWeapon*>();
							int activeWeaponEntIdx = pActiveWeaponAds ? pActiveWeaponAds->entindex() : -1;
							if (G::Vars.adsLog) spdlog::info("[ADS] HookedNewSequenceParity: ADS-BLOCK parity={}", newParity);
							const bool layerHandledThisFrame =
								WasLocalAdsLayerHandledThisFrame(pLocalVMAds);
							if(layerHandledThisFrame) {
								if(G::Vars.adsLog) spdlog::info("[ADS] HookedNewSequenceParity: ADS-SKIP-LAYER-HANDLED parity={} seq={}",
									newParity, pLocalVMAds->m_nLayerSequence());
								if(g_origNewSequenceParityProxy) {
									g_origNewSequenceParityProxy(pData, pStruct, pOut);
								}
								return;
							}
							// Write ADS-remapped layer sequence before passing through parity.
							// LOCAL-REUSE: prefer the pre-chosen local sequence over a fresh
							// random pick to avoid restarting with a different variant.
							int adsSeq = ResolveLocalAdsParitySequence(pLocalVMAds,
								activeWeaponEntIdx, preserveServerSequence,
								"HookedNewSequenceParity", newParity);
							if (adsSeq != -1) {
								// Write ADS sequence directly to m_nLayerSequence before the
								// parity proxy fires.
								pLocalVMAds->m_nLayerSequence() = adsSeq;
								F::SModify.layerSeqChangedInThisUpdate = true;
								F::SModify.layerSeqChangedFrame = I::GlobalVars
									? I::GlobalVars->framecount : -1;
								MarkLocalAdsLayerHandled(pLocalVMAds);
								// Pass through parity to original proxy but skip SequenceModify logic
								if (g_origNewSequenceParityProxy) {
									g_origNewSequenceParityProxy(pData, pStruct, pOut);
								}
								return;
							} else {
								// ADS remap failed: if it's a reload/melee action, exit ADS
								// and fall through to normal processing.
								if (CheckAndExitAdsOnMissingAction(pLocalVMAds, preserveServerSequence, "HookedNewSequenceParity")) {
									// ADS exited — fall through to normal processing
								} else {
									// Deploy activity while ADS is active (e.g. ladder exit re-equips
									// the weapon). Silently exit ADS so the normal deploy plays.
									C_BaseAnimating* pAnimDeploy = pLocalVMAds->GetBaseAnimating();
									int deployAct = (pAnimDeploy && preserveServerSequence >= 0)
										? pAnimDeploy->GetSequenceActivityOffset(preserveServerSequence)
										: -1;
									if (G::Util.IsDeployActivity(deployAct) && F::AdsMgr.IsAdsActive()) {
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedNewSequenceParity: deploy act={} while ADS active, SilentExitADS", deployAct);
										F::AdsMgr.SilentExitADS();
									} else {
										if (G::Vars.adsLog) spdlog::info("[ADS] HookedNewSequenceParity: ADS-BLOCK parity={} (no remap, localServerLayerSeq={})", newParity, preserveServerSequence);
										// Pass through parity to original proxy but skip SequenceModify logic
										if (g_origNewSequenceParityProxy) {
											g_origNewSequenceParityProxy(pData, pStruct, pOut);
										}
										return;
									}
								}
							}
						}
					}
				}
			}
		}

		// ADS residual sequence cleanup: same as HookedAnimationParity — after exiting ADS/MIXED,
		// restore m_nLayerSequence to the server's raw value when parity changes but
		// HookedLayerSequence didn't fire (delta compression on consecutive same-action).
		//
		// Guard: skip when HookedLayerSequence already handled this frame (layerSeqChangedInThisUpdate).
		// In that case, HLS intentionally randomized m_nLayerSequence — overwriting it here would undo
		// the randomization and cause the server's original sequence to play instead of the local pick.
		if (G::Vars.enableAdsSupport && !F::AdsMgr.NeedsRemapping()
				&& !(F::SModify.layerSeqChangedInThisUpdate && F::SModify.layerSeqChangedFrame == I::GlobalVars->framecount)) {
			int rawServerSeq = preserveServerSequence;
			if (rawServerSeq >= 0) {
				C_BaseViewModel* pVMCheck = reinterpret_cast<C_BaseViewModel*>(pStruct);
				if (pVMCheck && pVMCheck->GetClientClass()->m_ClassID == CTerrorViewModel) {
					C_TerrorPlayer* pLocalCheck = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
					if (pLocalCheck && !pLocalCheck->deadflag()) {
						C_BaseViewModel* pLocalVMCheck = pLocalCheck->m_hViewModel()->As<C_BaseViewModel*>();
						if (pLocalVMCheck && pLocalVMCheck->entindex() == pVMCheck->entindex()) {
							int currentLayerSeq = pVMCheck->m_nLayerSequence();
							if (currentLayerSeq != rawServerSeq) {
								if (G::Vars.adsLog) spdlog::info("[ADS] HookedNewSequenceParity: ADS-CLEANUP restoring m_nLayerSequence from {} to rawServer={}", currentLayerSeq, rawServerSeq);
								pVMCheck->m_nLayerSequence() = rawServerSeq;
							}
						}
					}
				}
			}
		}

		if (G::Vars.animSequenceModify) {
			// Diagnostic: log every invocation (for ALL viewmodel entities) to confirm
			// the hook is actually being called at all.  Previous testing showed zero
			// log output from HookedNewSequenceParity despite the hook appearing to be
			// installed, so this log is intentionally placed before the local-player /
			// entity-class checks.  Remove or guard with a debug flag once confirmed.
			if (G::Vars.sequenceLog) spdlog::info("[SeqMod] HookedNewSequenceParity: CALLED parity={}", newParity);
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if (pLocal && !pLocal->deadflag()) {
				C_BaseViewModel* pViewModel = reinterpret_cast<C_BaseViewModel*>(pStruct);
				if (pViewModel && pViewModel->GetClientClass()->m_ClassID == CTerrorViewModel) {
					C_BaseViewModel* pLocalViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
					if (pLocalViewModel && pLocalViewModel->entindex() == pViewModel->entindex()) {
						// Use the handle-bound local raw server value as input.
						// m_nLayerSequence may
						// hold a previously randomized value from HookedLayerSequence.
						int currentLayerSeq = preserveServerSequence;
						int trackedAct = (currentLayerSeq >= 0) ? pViewModel->GetSequenceActivityOffset(currentLayerSeq) : -1;

						// Normal path — both parity and m_nLayerSequence (or m_nAnimationParity)
						// changed in this packet: an earlier hook already ran, handled the
						// randomization, and set layerSeqChangedInThisUpdate with the current
						// framecount.  We defer to its choice and skip our own pick.
						// Use framecount to avoid acting on stale flags from a previous packet.
						int currentFrame = I::GlobalVars->framecount;
						bool layerHandledThisFrame = F::SModify.layerSeqChangedInThisUpdate
							&& (F::SModify.layerSeqChangedFrame == currentFrame);
						if (layerHandledThisFrame) {
							// Do NOT reset layerSeqChangedInThisUpdate here: within the
							// same frame, the flag must stay set so that additional
							// HookedNewSequenceParity retransmit calls in the same frame
							// also enter SKIP-LAYER-HANDLED.  Across frames, the
							// layerSeqChangedFrame != currentFrame check already ensures
							// old flags from previous frames are ignored.
							//
							// Do NOT consume locallyChosenSeq here: between the original
							// packet (which already consumed it) and a retransmit, RECORD-LOCAL
							// in SelectWeightedSequence may have set locallyChosenSeq for the
							// NEXT action.  Consuming it here would cause the next action's
							// HookedAnimationParity to fall through to FRESH-PICK instead of
							// LOCAL-REUSE, picking a mismatched sequence variant and flickering.
							if (trackedAct != ACT_VM_IDLE && G::Vars.sequenceLog) {
								spdlog::info("[SeqMod] HookedNewSequenceParity: SKIP-LAYER-HANDLED parity={} layerSeq={} act={}", newParity, currentLayerSeq, trackedAct);
							}
							// Fall through to original proxy only.
						} else {
							C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
							if (pWeapon) {
								int weaponID = GetLocalWeaponID(pWeapon);
								if (weaponID != -1 && G::Util.IsSequenceModifyEnabledForWeapon(weaponID)) {
									int act = pViewModel->GetSequenceActivityOffset(currentLayerSeq);
									if (act != -1 && G::Util.isNecolaActivity(act) && !SequenceModify::ShouldSkipActivity(weaponID, act)) {
										int newSequence;
										const bool canReuseLocal = SequenceModify::IsMeleeRandomActivity(act)
											? F::SModify.CanReuseLocalChoice(act, pWeapon->entindex(), I::GlobalVars->curtime)
											: (F::SModify.locallyChosenAct == act && F::SModify.locallyChosenSeq != -1);
										// Reuse the locally pre-chosen sequence (picked by
										// SetIdealActivity before the network update) to keep
										// local and network animations in sync, preventing
										// the 1-frame flicker.
										if (canReuseLocal) {
											newSequence = F::SModify.locallyChosenSeq;
											F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), pWeapon->entindex(), weaponID,
												act, newSequence, "HNSP_LOCAL", -1, newParity);
											if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
												spdlog::info("[SeqMod] HookedNewSequenceParity: LOCAL-REUSE parity={} act={} -> reuseSeq={} weaponID={}", newParity, act, newSequence, weaponID);
											}
										} else if (F::SModify.locallyApplied
												&& F::SModify.locallyChosenSeq != -1
												&& F::SModify.locallyChosenAct != -1
												&& F::SModify.locallyChosenAct != act) {
											// STALE-SKIP: m_nLayerSequence holds a stale sequence
											// from a previous action while a new action was already
											// FORCE-APPLYed.  Reuse the locally-applied sequence.
											newSequence = F::SModify.locallyChosenSeq;
											F::SModify.TraceMeleeRngReuse(pViewModel->GetBaseAnimating(), pWeapon->entindex(), weaponID,
												act, newSequence, "HNSP_STALE", -1, newParity);
											if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
												spdlog::info("[SeqMod] HookedNewSequenceParity: STALE-SKIP parity={} staleAct={} localAct={} -> preserveSeq={} weaponID={}", newParity, act, F::SModify.locallyChosenAct, newSequence, weaponID);
											}
										} else {
											newSequence = pViewModel->SelectRandomSequence(act);
											F::SModify.TraceMeleeRngDraw(pViewModel->GetBaseAnimating(), pWeapon->entindex(), weaponID,
												act, newSequence, "HNSP_FRESH_SELECT", -1, newParity);
											if (act != ACT_VM_IDLE && G::Vars.sequenceLog) {
												spdlog::info("[SeqMod] HookedNewSequenceParity: FRESH-PICK parity={} act={} -> freshSeq={} weaponID={}", newParity, act, newSequence, weaponID);
											}
										}
										if (newSequence != -1) {
											// Invoke the original m_nLayerSequence proxy to trigger
											// animation-restart logic inside that proxy, ensuring
											// the engine plays our random choice.
											if (g_origLayerSequenceProxy) {
												// = {} zero-initializes all fields.
												CRecvProxyData fakeLayerData = {};
												fakeLayerData.m_pRecvProp     = g_layerSequenceProp;
												fakeLayerData.m_Value.m_Int   = newSequence;
												fakeLayerData.m_iElement      = 0;  // non-array prop
												fakeLayerData.m_ObjectID      = 0;
												int& layerSeqRef = pViewModel->m_nLayerSequence();
												g_origLayerSequenceProxy(&fakeLayerData, pStruct, &layerSeqRef);
											} else {
												pViewModel->m_nLayerSequence() = newSequence;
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
		if (g_origNewSequenceParityProxy) {
			g_origNewSequenceParityProxy(pData, pStruct, pOut);
		}
	}

	bool SequenceModify::RecvPropDataHook() {
		if (G::Vars.sequenceLog) spdlog::info("[SeqMod] RecvPropDataHook Start");
		ClientClass* pClass = I::BaseClient->GetAllClasses();
		while (pClass)
		{
			if (strcmp(pClass->m_pNetworkName, "CBaseViewModel") == 0) {
				RecvTable* pTable = pClass->m_pRecvTable;

				// All props (m_nLayerSequence, m_nAnimationParity,
				// m_nNewSequenceParity) are confirmed direct (flat) props of
				// DT_BaseViewModel by IDA disassembly.
				// m_nSequence is hooked separately via BaseAnimating::RecvProxySequence
				// using the RecvProxySequence signature address.
				for (int i = 0; i < pTable->m_nProps; i++)
				{
					RecvProp* pProp = &pTable->m_pProps[i];
					if (strcmp(pProp->m_pVarName, "m_nLayerSequence") == 0) {
						g_origLayerSequenceProxy = pProp->GetProxyFn();
						g_layerSequenceProp = pProp;  // saved for use in HookedNewSequenceParity
						pProp->SetProxyFn((RecvVarProxyFn)HookedLayerSequence);
						if (G::Vars.sequenceLog) spdlog::info("[SeqMod] RecvPropDataHook m_nLayerSequence hooked, origProxy={}", (void*)g_origLayerSequenceProxy);
					}

					if (strcmp(pProp->m_pVarName, "m_nAnimationParity") == 0) {
						g_origAnimationParityProxy = pProp->GetProxyFn();
						g_animationParityProp = pProp;
						pProp->SetProxyFn((RecvVarProxyFn)HookedAnimationParity);
						if (G::Vars.sequenceLog) spdlog::info("[SeqMod] RecvPropDataHook m_nAnimationParity hooked, origProxy={}", (void*)g_origAnimationParityProxy);
					}

					if (strcmp(pProp->m_pVarName, "m_nNewSequenceParity") == 0) {
						g_origNewSequenceParityProxy = pProp->GetProxyFn();
						g_newSequenceParityProp = pProp;
						pProp->SetProxyFn((RecvVarProxyFn)HookedNewSequenceParity);
						if (G::Vars.sequenceLog) spdlog::info("[SeqMod] RecvPropDataHook m_nNewSequenceParity hooked, origProxy={}", (void*)g_origNewSequenceParityProxy);
					}
				}

				if (G::Vars.sequenceLog) spdlog::info("[SeqMod] RecvPropDataHook End Success");
				return true;
			}
			pClass = pClass->m_pNext;
		}
		if (G::Vars.sequenceLog) spdlog::info("[SeqMod] RecvPropDataHook End Fail");
		return false;
	}

	void SequenceModify::RecvPropDataUnhook() {
		if (g_layerSequenceProp && g_origLayerSequenceProxy) {
			g_layerSequenceProp->SetProxyFn(g_origLayerSequenceProxy);
			g_layerSequenceProp = nullptr;
			g_origLayerSequenceProxy = nullptr;
		}
		if (g_animationParityProp && g_origAnimationParityProxy) {
			g_animationParityProp->SetProxyFn(g_origAnimationParityProxy);
			g_animationParityProp = nullptr;
			g_origAnimationParityProxy = nullptr;
		}
		if (g_newSequenceParityProp && g_origNewSequenceParityProxy) {
			g_newSequenceParityProp->SetProxyFn(g_origNewSequenceParityProxy);
			g_newSequenceParityProp = nullptr;
			g_origNewSequenceParityProxy = nullptr;
		}
	}


	void SequenceModify::init() {
		weaponEntIndex = -1;
		locallyChosenSeq = -1;
		locallyChosenAct = -1;
		locallyChosenWeaponEntIdx = -1;
		lastPickTime = 0.0f;
		locallyApplied = false;
		insideSetIdealActivity = false;
		insideSetIdealActivityPickedAct = -1;
		insideSetIdealActivityPickedSeq = -1;
		insideSetIdealActivityPickedByNecola = false;
		lastProcessedAnimParity = -1;
		animParityChosenSeq = -1;
		lastLayerPickServerSeq = -1;
		lastLayerPickAct = -1;
		lastLayerPickSeq = -1;
		lastRawServerLayerSeq = -1;
		lastLocalRawServerLayerSeq = -1;
		lastLocalRawServerLayerViewModelEntIdx = -1;
		lastLocalRawServerLayerViewModelHandle.Term();
		weaponChangedFrame = -1;
		layerSeqChangedInThisUpdate = false;
		layerSeqChangedFrame = -1;
		ResetAdsParityCoordination();
		preserveRestoreInThisUpdate = false;
		preserveRestoreFrame = -1;
		preserveRestoreServerSequence = -1;
		preserveRestoreSequence = -1;
		meleeRngDrawId = 0;
		meleeRngLastWeaponEntIdx = -1;
		meleeRngLastActivity = -1;
		meleeRngLastSequence = -1;
		meleeRngLastDrawTime = 0.0f;
		meleeRngLastDebounceDrawId = -1;
		meleeRngLastDebounceIncomingSeq = -1;
		meleeRngLastDebounceCachedSeq = -1;
		meleeRngLastDebounceSource = nullptr;
	}

	
}
