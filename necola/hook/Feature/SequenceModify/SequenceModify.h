#pragma once
#include "../../../sdk/SDK.h"

namespace F { 
	class SequenceModify {
	
	public:
		bool RecvPropDataHook();
		void RecvPropDataUnhook();

		// Entity index of the local player's currently active weapon.
		// Used to detect weapon switches between network updates.
		int weaponEntIndex = -1;

		// Sequence/activity chosen locally by SetIdealActivity (before the network
		// update arrives). The RecvProxy hooks reuse this to keep the locally-started
		// animation and the network-confirmed animation in sync, eliminating the 1-frame
		// flicker caused by two independent random selections disagreeing.
		int locallyChosenSeq = -1;
		int locallyChosenAct = -1;

		// Server time when the last local sequence pick was made (in SetIdealActivity).
		// Used as a time-based debounce expiry: if the network proxies fail to consume
		// locallyChosenSeq within the window, SetIdealActivity clears the debounce
		// automatically, preventing the debounce from getting permanently stuck.
		float lastPickTime = 0.0f;

		// True after a locally chosen sequence has been set for the current action.
		// Used by ApplyIdealActivityPick (SetIdealActivity path) together with the
		// time-based debounce window: when true, the same weapon entity, the cached
		// sequence maps to the expected activity, AND less than debounceWindow (0.15 s)
		// has elapsed since the last pick, SetIdealActivity returns immediately to
		// suppress re-picks during one action's burst of repeated calls (~30 ms).
		// Once the window expires (>0.15 s, i.e. a new action), a fresh random pick
		// is allowed — this is essential for consecutive same-activity operations
		// (e.g. melee push → push) to get different animation variants.
		// NOTE: the RECORD-LOCAL path in SelectWeightedSequence::Detour does NOT use
		// locallyApplied for debounce — actions that bypass SetIdealActivity call
		// SelectWeightedSequence once per new action, so only a time-based debounce
		// (0.15 s) is applied there.
		// Only reset by weapon-change detection (HookedLayerSequence/HookedAnimationParity)
		// and init().  RecvProxy hooks do NOT consume this value — removing the consume
		// ensures the STALE-SKIP guard in HookedLayerSequence remains active across
		// multiple RecvProxy calls, preventing stale fire-sequence data from reaching
		// FRESH-PICK and causing 1-frame muzzle flash glitches.
		bool locallyApplied = false;

		// Entity index of the weapon that locallyChosen* values belong to.
		// Set by SetIdealActivity and SelectWeightedSequence::RECORD-LOCAL alongside
		// locallyChosenSeq/Act.  On weapon change, only restore savedLocally* if
		// the saved weapon entindex matches the NEW weapon (meaning SetIdealActivity
		// already ran for it before the RecvProxy fired).  If they differ, the
		// savedLocally* values are from the OLD weapon (e.g. fire-while-pickup
		// scenario) and must NOT be restored — otherwise the new weapon would
		// incorrectly play the old weapon's fire animation.
		int locallyChosenWeaponEntIdx = -1;

		// Guard flag: true while SetIdealActivity::Detour is executing its original
		// function.  SelectWeightedSequence::Detour checks this to avoid recording
		// the engine's sequence pick when it is called *within* SetIdealActivity
		// (which handles its own sequence picking).  When false, the
		// SelectWeightedSequence detour records the engine's natural pick for actions
		// that bypass SetIdealActivity (e.g. melee weapon pushes).
		bool insideSetIdealActivity = false;

		// Temporary capture fields: when SelectWeightedSequence::Detour is called
		// from within a non-Necola SetIdealActivity (insideSetIdealActivity=true,
		// the SetIdealActivity a2 activity is NOT a Necola layer activity, e.g.
		// ACT_VM_RELOAD=193 which internally resolves to ACT_VM_RELOAD_LAYER=1264),
		// these fields capture the activity and sequence that SelectWeightedSequence
		// chose.  SetIdealActivity::Detour reads and clears them after the original
		// call returns, and uses them to update locallyChosenAct/Seq and force-apply
		// the correct sequence — preventing STALE-SKIP from blocking the new action.
		int insideSetIdealActivityPickedAct = -1;
		int insideSetIdealActivityPickedSeq = -1;
		bool insideSetIdealActivityPickedByNecola = false;

		// Track the last animation parity value that we processed and the
		// sequence we chose for it.  HookedAnimationParity fires multiple times
		// across frames for the same parity value (each server tick snapshot
		// containing the updated parity triggers the RecvProxy again).  After the
		// first pick, subsequent calls with the same parity reuse the cached
		// sequence — preventing visual flickering caused by independent random
		// picks returning different sequences on each call.
		int lastProcessedAnimParity = -1;
		int animParityChosenSeq = -1;

		// Cache the sequence picked by HookedLayerSequence per serverSeq+activity.
		// The m_nLayerSequence RecvProxy fires multiple times across frames for
		// the same server sequence value; without caching, each independent call
		// to SelectRandomSequence returns a different random sequence, causing
		// visible flickering and animation frame skipping.  The cache persists
		// across frames as long as the server keeps sending the same sequence
		// value — a new server sequence (different action) triggers a fresh pick.
		int lastLayerPickServerSeq = -1;
		int lastLayerPickAct = -1;
		int lastLayerPickSeq = -1;

		// Raw server m_nLayerSequence value from the most recent
		// HookedLayerSequence call, saved BEFORE any local modification.
		// Used as a recovery fallback by HookedAnimationParity when a weapon
		// change happens but HLS does NOT fire (delta compression):
		// m_nLayerSequence may hold our own modified value (from a previous
		// FRESH-PICK) that maps to a non-Necola activity on the new weapon's
		// model.  Delta compression guarantees the server's new value == the
		// last sent value == lastRawServerLayerSeq, making it the correct
		// deploy sequence for the new weapon.
		int lastRawServerLayerSeq = -1;

		// Preserve restore needs the same raw value but must not consume a value
		// written by another player's viewmodel. These fields bind the latest
		// local raw layer sequence to its serial-aware viewmodel identity.
		int lastLocalRawServerLayerSeq = -1;
		int lastLocalRawServerLayerViewModelEntIdx = -1;
		CBaseHandle lastLocalRawServerLayerViewModelHandle{};

		// Frame counter for weapon-change coordination between hooks.
		// Set by HookedLayerSequence (or HookedAnimationParity, whichever detects
		// the change first) when a weapon entity switch is detected.
		// HookedAnimationParity checks this to avoid modifying m_nLayerSequence
		// in the same frame as a weapon change — the stale m_nLayerSequence from
		// the old weapon maps to a different activity on the new weapon's model,
		// causing wrong animation playback.
		int weaponChangedFrame = -1;

		// Coordination flag between the three RecvProxy hooks.
		//
		// Prop ordering in DT_BaseViewModel (confirmed by L4D2 binary disassembly):
		//   m_nLayerSequence     is at array index  5 → HookedLayerSequence fires FIRST.
		//   m_nAnimationParity   is at array index 10 → HookedAnimationParity fires SECOND.
		//   m_nNewSequenceParity is at array index 13 → HookedNewSequenceParity fires THIRD.
		//
		// layerSeqChangedInThisUpdate: set by HookedLayerSequence or HookedAnimationParity
		//   after picking/applying a random sequence in the current packet.  Later hooks in
		//   the same packet check this flag and, if set, skip their own randomization to
		//   avoid double-randomizing the same action.
		//
		// layerSeqChangedFrame: the framecount when layerSeqChangedInThisUpdate was last set
		//   to true.  Hooks compare this against the current framecount to distinguish
		//   "flag set in this packet" (same frame) from stale flags left over from a
		//   previous packet where HookedNewSequenceParity did not fire to reset it.
		bool layerSeqChangedInThisUpdate = false;
		int  layerSeqChangedFrame = -1;

		// ADS parity coordination is identity-bound because RecvProxy hooks also run
		// for other players' viewmodels. A process-global frame flag can otherwise
		// make the local HAP/HNSP consume a layer choice written by a remote entity.
		int adsLayerHandledFrame = -1;
		int adsLayerHandledViewModelEntIdx = -1;
		CBaseHandle adsLayerHandledViewModelHandle{};

		// Preserve-ADS restore coordination.  A weapon-switch deploy can be seen by
		// all three viewmodel recv proxies.  Once the preserve path has selected a
		// sequence, later parity proxies must not treat the same deploy as a missing
		// ADS animation and call SilentExitADS.
		bool preserveRestoreInThisUpdate = false;
		int  preserveRestoreFrame = -1;
		int  preserveRestoreServerSequence = -1;
		int  preserveRestoreSequence = -1;

		// Diagnostic-only state for analysing melee sequence fairness.  These fields
		// never participate in sequence selection; they only correlate one genuine
		// draw with the RecvProxy cache reuses that follow it.  Logging is gated by
		// the existing SequenceLog setting.
		int meleeRngDrawId = 0;
		int meleeRngLastWeaponEntIdx = -1;
		int meleeRngLastActivity = -1;
		int meleeRngLastSequence = -1;
		float meleeRngLastDrawTime = 0.0f;
		int meleeRngLastDebounceDrawId = -1;
		int meleeRngLastDebounceIncomingSeq = -1;
		int meleeRngLastDebounceCachedSeq = -1;
		const char* meleeRngLastDebounceSource = nullptr;

		// Returns true when sequence randomization should be skipped for this
		// weapon/activity combination. Exposed so BaseAnimating.cpp can use it from
		// SelectWeightedSequence::Detour.
		static bool ShouldSkipActivity(int weaponID, int act);

		// Activities whose equal-weight variant fairness is handled by Necola's RNG.
		// Kept narrow so fire/reload/deploy paths retain their existing engine logic.
		static inline bool IsMeleeRandomActivity(int activity) {
			return activity == ACT_VM_SECONDARYATTACK_LAYER
				|| activity == ACT_VM_SECONDARYATTACK_DUAL_PISTOL_LAYER
				|| activity == ACT_VM_MELEE_LAYER
				|| activity == ACT_VM_MELEE_SNIPER_LAYER
				|| activity == ACT_VM_HITCENTER
				|| activity == ACT_VM_HITCENTER2
				|| activity == ACT_VM_HITLEFT
				|| activity == ACT_VM_HITLEFT2
				|| activity == ACT_VM_HITRIGHT
				|| activity == ACT_VM_HITRIGHT2
				|| activity == ACT_VM_SWINGHARD
				|| activity == ACT_VM_SWINGMISS
				|| activity == ACT_VM_SWINGHIT
				|| activity == ACT_VM_SWINGHARD_LAYER;
		}

		// Returns true for reload and melee/shove activities.
		// Exposed so BaseCombatWeapon.cpp can use it from SetIdealActivity::Detour
		// to detect when ADS has no animation for the action and should exit ADS.
		//static bool IsReloadOrMeleeActivity(int activity);

		// Time window (seconds) used in multiple debounce checks to suppress
		// repeated calls within one action burst (~30 ms) while still allowing
		// fresh picks for a subsequent same-activity action.
		static constexpr float kDebounceWindow = 0.15f;

		// A local selection is action-scoped.  Prediction can briefly rewind curtime,
		// so a small negative age is valid; anything outside this window belongs to a
		// different action and must not be reused by a new animation parity.
		inline bool CanReuseLocalChoice(int act, int weaponEntIdx, float currentTime) const {
			if (!locallyApplied || locallyChosenSeq == -1 || locallyChosenAct != act
					|| locallyChosenWeaponEntIdx != weaponEntIdx) {
				return false;
			}
			const float age = currentTime - lastPickTime;
			return age >= -kDebounceWindow && age < kDebounceWindow;
		}

		// Record a locally pre-chosen sequence so that the RecvProxy hooks can use
		// LOCAL-REUSE instead of picking a fresh random when the server confirms the
		// action.  Invalidates all caches to prevent a stale entry from the previous
		// action from overriding the new pick.
		// Call after SendViewModelAnim / SWS ADS redirect / SelectRandomSequence picks.
		// Returns immediately (no-op) when the same act+seq was recorded within kDebounceWindow.
		void RecordLocalChoice(int seq, int act, int weaponEntIdx, float currentTime);
		void ResetAdsParityCoordination();

		// Behaviour-neutral diagnostics for the melee probability investigation.
		// DRAW increments drawId and prints the runtime model plus all same-activity
		// candidates and their compiled actweight. REUSE and DEBOUNCE reference the
		// latest drawId so a test log can distinguish independent draws from cache use.
		void TraceMeleeRngDraw(C_BaseAnimating* anim, int weaponEntIdx, int weaponID,
			int activity, int selectedSeq, const char* source, int serverSeq = -1, int parity = -1);
		void TraceMeleeRngReuse(C_BaseAnimating* anim, int weaponEntIdx, int weaponID,
			int activity, int selectedSeq, const char* source, int serverSeq = -1, int parity = -1);
		void TraceMeleeRngDebounce(C_BaseAnimating* anim, int weaponEntIdx, int weaponID,
			int activity, int incomingSeq, int cachedSeq, const char* source);

		// Invalidate model-dependent picks after ModPoly changes the local viewmodel
		// model.  The server activity remains valid, but cached sequence indices may
		// refer to the previous model's sequence table.
		void InvalidateModelCaches();

		void init();
	};
	inline SequenceModify SModify; 
}
