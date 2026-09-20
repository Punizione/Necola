#pragma once

#include "../../../sdk/SDK.h"
#include "ModPolyModelCandidate.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>

// VPK v1/v2 header
struct VPKHeader {
	uint32_t signature;    // 0x55AA1234
	uint32_t version;      // 1 or 2
	uint32_t treeSize;
	// v2 only
	uint32_t fileDataSectionSize;
	uint32_t archiveMD5SectionSize;
	uint32_t otherMD5SectionSize;
	uint32_t signatureSectionSize;
};

// VPK directory entry
struct VPKDirectoryEntry {
	uint32_t crc;
	uint16_t preloadBytes;
	uint16_t archiveIndex;   // 0x7FFF = embedded in directory file
	uint32_t entryOffset;
	uint32_t entryLength;
	uint16_t terminator;     // 0xFFFF
};

// Represents a file discovered in a VPK
struct VPKFileInfo {
	std::string fullPath;       // e.g. "models/v_models/v_pistola.mdl"
	std::string extension;
	std::string baseName;       // filename without extension
	std::string directory;      // path without filename
	uint32_t crc;
	uint16_t archiveIndex;
	uint32_t entryOffset;
	uint32_t entryLength;
	uint16_t preloadBytes;
	uint32_t preloadOffset;     // offset in the dir file where preload data starts
};

struct VPKSourceFingerprint {
	std::string fileName;       // normalized lower-case file name under addons/necola
	uint64_t fileSize;
	uint64_t lastWriteTime;
};

struct CachedSoundMapping {
	int weaponId;
	std::string sourceSound;
	int poly;
	std::string generatedSample;
};

struct ViewModelIdentityRecord {
	int weaponId;
	int poly;
	std::string sourceModel;
	std::string generatedModel;
	std::string mdlSha256;
	std::string viewModelAssetId;
};

// Tracks model variants discovered across VPKs
struct AddonModelEntry {
	int weaponId;
	int polyNumber;             // assigned _nclN number
	std::string vpkBasePath;    // base path of the VPK (without _dir.vpk)
	std::vector<VPKFileInfo> relatedFiles; // .mdl, .vvd, .vtx files
};

class AddonVPKLoader {
public:
	static constexpr int MAX_VPK_PER_WEAPON = 99;
	static constexpr int MAX_VPK_AMMO_SPAWN = 99;
	static constexpr int MAX_VPK_LASER_SIGHT = 99;

	// Scan /addons/necola/ for VPK files, process them, and generate JSON
	bool ScanAndLoadAddons();

	// Generate modPolymorphismData.json from discovered addon models
	bool GeneratePolymorphismJson(const std::string& outputPath);

	// Get the cache directory path where renamed models are stored
	const std::string& GetCacheDir() const { return m_cacheDir; }

	// Check if any addons were found
	bool HasAddons() const { return !m_weaponPolyCount.empty(); }

	// Number of VPKs successfully processed (skip failures, maps/missions content, no supported models, etc.)
	int GetProcessedVPKCount() const { return m_processedVPKCount; }

	// Get per-model poly mapping for ammo_spawn
	const std::unordered_map<std::string, std::vector<int>>& GetAmmoModelPolyMap() const { return m_ammoModelPolyMap; }
	void PublishAvailableAmmoModelPolys() const;

	bool TryGetViewModelAssetId(const std::string& generatedModel, std::string& assetId) const;
	bool TryGetViewModelIdentity(const std::string& generatedModel,
		ViewModelIdentityRecord& identity) const;

	const std::vector<ModPolyVariantCandidate>& GetModelCandidates() const {
		return m_modelCandidates;
	}
	bool TryGetModelCandidate(const std::string& generatedModel,
		GeneratedMdlCandidate& candidate) const;

private:
	// Parse VPK directory tree and enumerate files
	bool ParseVPKDirectory(const std::string& vpkDirPath, std::vector<VPKFileInfo>& outFiles);

	// Build a deterministic physical VPK inventory and the logical VPK roots to process.
	bool EnumerateAddonVPKs(std::vector<std::string>& outVpkFiles,
		std::vector<VPKSourceFingerprint>& outInventory) const;

	// Restore/save all runtime state needed to use an unchanged extracted cache.
	bool TryLoadCacheManifest(const std::vector<VPKSourceFingerprint>& inventory);
	bool WriteCacheManifest(const std::string& cacheRoot,
		const std::vector<VPKSourceFingerprint>& inventory) const;

	// Replace the formal cache only after a complete staging build succeeds.
	bool CommitStagingCache(const std::string& stagingDir);
	bool MountCacheSearchPath() const;
	void ResetRuntimeScanState();

	// Match a model path against known weapon models, returns weapon ID or -1
	int MatchModelToWeapon(const std::string& modelPath);

	// Match a sound path against known weapon sounds, returns weapon ID or -1
	int MatchSoundToWeapon(const std::string& soundPath);

	// Extract a file from VPK archive and write to output path
	bool ExtractAndWriteFile(const std::string& vpkBasePath, const std::string& vpkDirPath,
							 const VPKFileInfo& fileInfo, const std::string& outputPath,
							 std::string* contentSha256 = nullptr,
							 CachedMdlKind* mdlKind = nullptr);
	bool RegisterViewModelIdentity(int weaponId, int poly, const std::string& sourceModel,
		const std::string& generatedModel, const std::string& mdlSha256Hex);

	// Extract fixed _nclN weapon sounds into the game-root sound directory.
	bool ExtractWeaponSounds(const std::string& vpkBasePath, const std::string& vpkDirPath,
							 const std::unordered_map<int, std::vector<VPKFileInfo>>& vpkWeaponSounds,
							 const std::unordered_map<int, int>& vpkPolyNums);

	// On manifest cache miss, remove only exact known *_nclN root-sound files.
	bool CleanupLegacyGeneratedSounds();
	bool ExtractSoundFileWithReplacement(const std::string& vpkBasePath,
		const std::string& vpkDirPath, const VPKFileInfo& fileInfo,
		const std::string& outputPath);

	// Build the necola model name with _nclN suffix
	std::string BuildNecolaFileName(const std::string& baseName, const std::string& extension, int polyNum);

	// Ensure directory exists (create recursively)
	bool EnsureDirectoryExists(const std::string& dirPath);

	// Get the VPK base path (strip _dir.vpk suffix)
	std::string GetVPKBasePath(const std::string& vpkDirPath);

	// Addon models organized by weapon ID
	// weaponId -> list of AddonModelEntry
	//std::unordered_map<int, std::vector<AddonModelEntry>> m_addonModels;

	// Unified weapon poly count (models + sounds)
	std::unordered_map<int, int> m_weaponPolyCount;

	// Track how many VPKs have contributed to each weapon ID
	std::unordered_map<int, int> m_weaponVPKCount;

	// Total count of VPKs that were successfully processed (not skipped)
	int m_processedVPKCount = 0;


	// Cache directory for extracted models
	std::string m_cacheDir;

	// Addon directory to scan
	std::string m_addonDir;

	// Game sound directory for fixed, pre-cache-compatible _nclN samples.
	std::string m_soundDir;

	// Available sound mappings are persisted as best-effort runtime restoration
	// data. They are deliberately not part of model-cache identity or integrity.
	std::vector<CachedSoundMapping> m_cachedSoundMappings;

	// Normalized generated ViewModel path -> stable source/content identity.
	std::unordered_map<std::string, ViewModelIdentityRecord> m_viewModelIdentities;

	std::vector<ModPolyVariantCandidate> m_modelCandidates;
	std::unordered_map<std::string, GeneratedMdlCandidate> m_generatedModelCandidates;

	// Per-model poly tracking for ammo_spawn (source model path -> valid poly numbers)
	std::unordered_map<std::string, std::vector<int>> m_ammoModelPolyMap;

	// Build reverse lookup from model path to weapon ID
	void BuildModelLookup();
	std::unordered_map<std::string, int> m_modelToWeaponId;
	std::unordered_map<int, bool> m_weaponRequiresVModel;

	// Build reverse lookup from sound path to weapon ID
	void BuildSoundLookup();
	std::unordered_map<std::string, int> m_soundToWeaponId;

	// Returns true if the given model full path points to a v_model (first-person view model)
	static bool IsVModelPath(const std::string& fullPath);
	bool RequiresVModelForWeapon(int weaponId) const;

	// Returns true if the given VPK full path is under models/
	static bool IsModelPath(const std::string& fullPath);

	// Returns true if the given VPK full path is under materials/
	static bool IsMaterialPath(const std::string& fullPath);

	// Returns true if the given VPK full path is under particles/
	static bool IsParticlesPath(const std::string& fullPath);

	// Strip the leading sound/ prefix from a VPK path if present
	static std::string StripSoundPrefix(const std::string& fullPath);

	// Build grouping key used to associate .mdl/.vvd/.vtx companion files
	static std::string BuildModelGroupKey(const VPKFileInfo& fileInfo);
};

namespace F { inline AddonVPKLoader AddonVPKMgr; }
