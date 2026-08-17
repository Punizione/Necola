#pragma once
#include "../../../sdk/SDK.h"
#include "../AdsSupport/AdsSupport.h"
#include "../SequenceModify/SequenceModify.h"
#include "../CommandManager/CommandManager.h"

class ModPolymorphism {
private:
	int m_activePolyMode = 1;
	bool m_activeNoWorldModelReplace = false;
	bool m_activeNoDefaultVModel = false;
	bool m_enabled = true;
	int SelectPolyByMode(int weaponId) const;
	int ReadSvPureValue() const;

public:
	void clear();
	void clearModel();
	void clearWhenMisssonLost();

	void ScanAndLoadAddonVPKs();
	void LoadModel();
	void RegisterNclQcParticles();
	void PrecacheSound();
	void PrecacheNecolaSound();
	void CacheEntityPolyInVGui();
	void CacheEntityPolyInCreated(C_BaseEntity* pEntity);
	void CacheEntityPolyInSpawnerGiveItem(int userid, const char* itemName, int spawner);
	void ModifyEntityPolyPerFrame();
	void ModifyLocalPlayerViewModel();

	// Sync the local viewmodel's model to the active weapon's ModPoly _ncl variant.
	// Guarded against the weapon-switch race: only writes when the active weapon's
	// viewmodel model and the viewmodel's current model belong to the same weapon
	// family, otherwise the weapon's m_iViewModelIndex may still be stale (old
	// weapon) and forcing it would leave the viewmodel showing the previous weapon.
	void SyncViewModelToActiveWeapon();
	void ApplyPendingPolyMode();
	int GetActivePolyMode() const;
	bool IsNoWorldModelReplace() const;
	bool IsNoDefaultVModel() const;
	void NextLocalWeaponPoly();

	void ModifyEntitySound();

	void UpdateEnableState();
	bool IsEnabled() const;
};

namespace F { inline ModPolymorphism Polymorphism; }
