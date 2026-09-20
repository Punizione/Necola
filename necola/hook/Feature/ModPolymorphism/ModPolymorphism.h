#pragma once
#include "../../../sdk/SDK.h"
#include "../AdsSupport/AdsSupport.h"
#include "../SequenceModify/SequenceModify.h"
#include "../CommandManager/CommandManager.h"
#include <unordered_map>

struct ViewModelIdentityRecord;

class ModPolymorphism {
private:
	int m_activePolyMode = 1;
	bool m_activeNoWorldModelReplace = false;
	bool m_activeNoDefaultVModel = false;
	bool m_enabled = false;
	struct LoadedGeneratedModel {
		std::string path;
		MDLHandle_t handle;
	};
	// Every real generated model opened this level, including rejected variants
	// and models without a published source mapping. Keyed by pointer to dedupe.
	std::unordered_map<const model_t*, LoadedGeneratedModel> m_loadedGeneratedModels;
	bool TryGetOwnedGeneratedModelHandle(const model_t* model, const std::string& path,
		MDLHandle_t& handle, MDLHandle_t expectedHandle = static_cast<MDLHandle_t>(0xFFFF)) const;
	int SelectPolyByMode(int weaponId) const;
	bool TryReadSvPureValue(int& value) const;
	void LoadModelMappingsForWeapon(int weaponId, int onlyPoly = 0);

public:
	void clear();
	void clearModel();
	void clearWhenMisssonLost();

	void ScanAndLoadAddonVPKs();
	bool TryGetViewModelAssetId(const std::string& generatedModel, std::string& assetId) const;
	bool TryGetViewModelIdentity(const std::string& generatedModel,
		ViewModelIdentityRecord& identity) const;
	void LoadModel();
	void RegisterNclQcParticles();
	void PrecacheSound();
	void PrecacheNecolaSound();
	void CheckLocalWeaponNoDefaultOnce();
	void CacheEntityPolyInVGui();
	void CacheEntityPolyInCreated(C_BaseEntity* pEntity);
	void CacheEntityPolyInSpawnerGiveItem(int userid, const char* itemName, int spawner);
	void ModifyEntityPolyPerFrame();
	void ModifyLocalPlayerViewModel();

	// Sync the local viewmodel's current model to the active entity's selected poly.
	// Returns false while weapon/model recv fields have not converged; callers that
	// resolve sequence indices must then defer instead of using the previous model.
	bool SyncViewModelToActiveWeapon();
	void ApplyPendingPolyMode();
	int GetActivePolyMode() const;
	bool IsNoWorldModelReplace() const;
	bool IsNoDefaultVModel() const;
	void NextLocalWeaponPoly();

	void ModifyEntitySound();

	void ResetEnableState();
	void UpdateEnableState();
	bool IsEnabled() const;
};

namespace F { inline ModPolymorphism Polymorphism; }
