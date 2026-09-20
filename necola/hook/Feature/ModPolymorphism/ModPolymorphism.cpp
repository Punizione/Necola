
#include "ModPolymorphism.h"
#include "AddonVPKLoader.h"
#include "MdlRuntimeBridge.h"
#include "../../Vars.h"
#include <string>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <utility>
#include <spdlog/spdlog.h>

namespace {
bool IsReadableModPolyMemory(const void* pointer, size_t size) {
	if(!pointer || size == 0) return false;
	uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
	while(size > 0) {
		MEMORY_BASIC_INFORMATION memory = {};
		if(!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory))
				|| memory.State != MEM_COMMIT
				|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0
				|| (memory.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY
					| PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) == 0) {
			return false;
		}
		const size_t remaining = memory.RegionSize
			- (address - reinterpret_cast<uintptr_t>(memory.BaseAddress));
		if(size <= remaining) return true;
		if(remaining == 0 || address + remaining < address) return false;
		address += remaining;
		size -= remaining;
	}
	return true;
}
}

int ModPolymorphism::SelectPolyByMode(int weaponId) const {
	int poly = 0;
	if(m_activePolyMode == 2 || m_activePolyMode == 3) {
		poly = G::WeaponPoly.selectPolymorphismChapterMode(weaponId);
	} else {
		poly = G::WeaponPoly.selectPolymorphism(weaponId);
	}

	if(m_activeNoDefaultVModel && poly == 0) {
		const auto& available = G::WeaponPoly.getAvailablePolys(weaponId);
		if(!available.empty()) {
			poly = available[G::WeaponPoly.rand_int(0, static_cast<int>(available.size()) - 1)];
			if(m_activePolyMode == 2 || m_activePolyMode == 3) {
				G::WeaponPoly.updateChapterSelection(weaponId, poly);
			}
		}
	}
	return poly;
}

void ModPolymorphism::ApplyPendingPolyMode() {
	switch (G::Vars.modelPolymorphismMode) {
		case 3:
			m_activePolyMode = 3;
			break;
		case 2:
			m_activePolyMode = 2;
			break;
		case 1:
		default:
			m_activePolyMode = 1;
			break;
	}
	m_activeNoWorldModelReplace = G::Vars.modelPolymorphismNoWorldModelReplace;
	m_activeNoDefaultVModel = G::Vars.modelPolymorphismNoDefaultVModel;
}

int ModPolymorphism::GetActivePolyMode() const {
	return m_activePolyMode;
}

bool ModPolymorphism::IsNoWorldModelReplace() const {
	return m_activeNoWorldModelReplace;
}

bool ModPolymorphism::IsNoDefaultVModel() const {
	return m_activeNoDefaultVModel;
}

bool ModPolymorphism::TryReadSvPureValue(int& value) const {
	static constexpr uintptr_t RetailSvPureValueRva = 0x64530C;
	static constexpr DWORD RetailEngineTimestamp = 0x6A440ED6;
	static constexpr DWORD RetailEngineImageSize = 0x73F000;

	value = -1;
	const HMODULE engine = GetModuleHandleA("engine.dll");
	if(!engine) {
		return false;
	}

	const uintptr_t engineBase = reinterpret_cast<uintptr_t>(engine);
	const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(engineBase);
	if(dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0
			|| static_cast<uintptr_t>(dos->e_lfanew) > 0x1000) {
		return false;
	}
	const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
		engineBase + static_cast<uintptr_t>(dos->e_lfanew));
	if(nt->Signature != IMAGE_NT_SIGNATURE
			|| nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC
			|| nt->FileHeader.TimeDateStamp != RetailEngineTimestamp
			|| nt->OptionalHeader.SizeOfImage != RetailEngineImageSize) {
		return false;
	}

	if(RetailSvPureValueRva > nt->OptionalHeader.SizeOfImage - sizeof(value)) {
		return false;
	}
	const uintptr_t valueAddress = engineBase + RetailSvPureValueRva;
	MEMORY_BASIC_INFORMATION memory = {};
	if(!VirtualQuery(reinterpret_cast<const void*>(valueAddress), &memory, sizeof(memory))
			|| memory.State != MEM_COMMIT || memory.AllocationBase != engine
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
		return false;
	}
	const uintptr_t memoryEnd = reinterpret_cast<uintptr_t>(memory.BaseAddress)
		+ memory.RegionSize;
	if(valueAddress > memoryEnd - sizeof(value)) {
		return false;
	}

	value = *reinterpret_cast<const int*>(valueAddress);
	if(value < 0 || value > 2) {
		return false;
	}
	return true;
}

void ModPolymorphism::ResetEnableState() {
	m_enabled = false;
	// Also cover a prior shutdown skipped while the feature was disabled. Drop
	// observations only after unloading so next-level loads can observe anew.
	clearModel();
	G::WeaponPoly.clearEntity();
	G::WeaponPoly.clearPrecache();
	G::WeaponPoly.clearAvailablePolys();
	G::WeaponPoly.resetChapterRandomSelections();
	G::WeaponPoly.ammoModelPolyMap.clear();
}

void ModPolymorphism::UpdateEnableState() {
	m_enabled = false;
	if (!G::Vars.enableModelPolymorphism) {
		return;
	}
	int svPure = -1;
	if(!TryReadSvPureValue(svPure)) {
		return;
	}
	m_enabled = (svPure == 0);
}

bool ModPolymorphism::IsEnabled() const {
	return m_enabled;
}

bool ModPolymorphism::TryGetViewModelAssetId(const std::string& generatedModel,
		std::string& assetId) const {
	return F::AddonVPKMgr.TryGetViewModelAssetId(generatedModel, assetId);
}

bool ModPolymorphism::TryGetViewModelIdentity(const std::string& generatedModel,
		ViewModelIdentityRecord& identity) const {
	return F::AddonVPKMgr.TryGetViewModelIdentity(generatedModel, identity);
}

void ModPolymorphism::NextLocalWeaponPoly() {
	if(!G::Vars.enableModelPolymorphism || !m_enabled) {
		return;
	}
	if(m_activePolyMode != 1 && m_activePolyMode != 3) {
		return;
	}
	if(!I::EngineClient || !I::ClientEntityList || !I::ModelInfo) {
		return;
	}
	if(!I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
		return;
	}

	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
	if(!pLocal || pLocal->deadflag()) {
		return;
	}

	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if(!pWeapon) {
		return;
	}
	if(!pLocal->CanAttackFull()) {
		return;
	}
	if(!pWeapon->CanPrimaryAttack()) {
		return;
	}

	if(G::Vars.enableAdsSupport ) {
		if(F::AdsMgr.IsAdsActive()) {
			F::AdsMgr.SilentExitADS();
			F::AdsMgr.SilentExitMixed(false);
		}
		F::AdsMgr.ClearCache();
	}
	if (G::Vars.animSequenceModify) {
		F::SModify.init();
	}
	int weaponId = pWeapon->GetWeaponID();
	if(weaponId == NECOLA_WEAPON_MELEE) {
		const model_t* model = pWeapon->GetModel();
		if(model) {
			weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
		}
	}
	if(weaponId == -1 || !G::WeaponPoly.hasPolymorphis(weaponId)) {
		return;
	}
	int entIndex = pWeapon->entindex();
	int currentPoly = G::WeaponPoly.containsEntity(entIndex) ? G::WeaponPoly.getPolyByEntityID(entIndex) : 0;
	const int nextPoly = G::WeaponPoly.nextAvailablePoly(weaponId, currentPoly, !m_activeNoDefaultVModel);
	G::WeaponPoly.addEntity(entIndex, nextPoly);
}

void ModPolymorphism::clear() {
	G::WeaponPoly.clearEntity();
	G::WeaponPoly.clearPrecache();
	G::WeaponPoly.clearModelIndex();
	G::WeaponPoly.clearAvailablePolys();
	G::WeaponPoly.ammoModelPolyMap.clear();
}

bool ModPolymorphism::TryGetOwnedGeneratedModelHandle(const model_t* model,
		const std::string& path, MDLHandle_t& handle, MDLHandle_t expectedHandle) const {
	handle = static_cast<MDLHandle_t>(0xFFFF);
	GeneratedMdlCandidate expected;
	if(!I::ModelInfo || !I::MDLCache
			|| !F::AddonVPKMgr.TryGetModelCandidate(path, expected)
			|| !expected.anchor || expected.kind == CachedMdlKind::Unsupported
			|| !IsReadableModPolyMemory(model, sizeof(model_t))) return false;
	const char* modelName = I::ModelInfo->GetModelName(model);
	if(!IsReadableModPolyMemory(modelName, sizeof(model->szName))) return false;
	const size_t nameLength = strnlen_s(modelName, sizeof(model->szName));
	if(nameLength == 0 || nameLength == sizeof(model->szName)) return false;
	GeneratedMdlCandidate current;
	if(!F::AddonVPKMgr.TryGetModelCandidate(std::string(modelName, nameLength), current)
			|| current.path != expected.path) return false;

	const MDLHandle_t currentHandle = I::ModelInfo->GetCacheHandle(model);
	if(currentHandle == static_cast<MDLHandle_t>(0xFFFF)
			|| (expectedHandle != static_cast<MDLHandle_t>(0xFFFF) && currentHandle != expectedHandle)) return false;
	// GetStudioHdr may itself substitute the retail error model. Check after it
	// resolves; neither a requested path nor a non-null model proves ownership.
	const studiohdr_t* header = I::MDLCache->GetStudioHdr(currentHandle);
	if(!IsReadableModPolyMemory(header, sizeof(studiohdr_t))
			|| I::MDLCache->IsErrorModel(currentHandle)
			|| std::memcmp(&header->id, "IDST", 4) != 0) return false;
	const std::string headerName(header->szName,
		strnlen_s(header->szName, sizeof(header->szName)));
	const size_t separator = headerName.find_last_of("/\\");
	const char* basename = headerName.c_str()
		+ (separator == std::string::npos ? 0 : separator + 1);
	if(_stricmp(basename, "error.mdl") == 0) return false;
	handle = currentHandle;
	return true;
}

void ModPolymorphism::clearModel() {
	if(!m_loadedGeneratedModels.empty()) {
		const HMODULE engine = GetModuleHandleA("engine.dll");
		MEMORY_BASIC_INFORMATION memory = {};
		const bool canUnload = I::ModelInfo && I::MDLCache && engine && U::Offsets.m_dwUnloadModel
			&& VirtualQuery(reinterpret_cast<const void*>(U::Offsets.m_dwUnloadModel),
				&memory, sizeof(memory))
			&& memory.State == MEM_COMMIT && memory.AllocationBase == engine
			&& (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0
			&& (memory.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ
				| PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
		if(canUnload) {
			for(const auto& [model, loaded] : m_loadedGeneratedModels) {
				MDLHandle_t currentHandle = static_cast<MDLHandle_t>(0xFFFF);
				if(TryGetOwnedGeneratedModelHandle(model, loaded.path, currentHandle, loaded.handle)) {
					I::ModelInfo->CModelLoader_UnloadModel(model);
				}
			}
		}
	}
	m_loadedGeneratedModels.clear();
	if(MdlRuntimeBridge::Enabled) F::MdlRuntime.ResetLevelAvailability();
	G::WeaponPoly.clearAvailablePolys();
	G::WeaponPoly.ammoModelPolyMap.clear();
}

void ModPolymorphism::clearWhenMisssonLost() {
	G::WeaponPoly.clearEntity();
	G::WeaponPoly.clearPrecache();
}

void ModPolymorphism::ScanAndLoadAddonVPKs() {
	if(F::AddonVPKMgr.ScanAndLoadAddons()) {
		spdlog::info("[ModelPolymorphism] Addon VPKs processed successfully.");

		if(U::Offsets.m_dwConColorMsg) {
			Color colorRed = {255, 50, 50, 255};
			Color colorGreen = {50, 255, 50, 255};
			Color colorBlue = {100, 200, 255, 255};
			Color colorWhite = {255, 255, 255, 255};
			char buf[128];
			snprintf(buf, sizeof(buf), "VPK Count: [%d]", F::AddonVPKMgr.GetProcessedVPKCount());
			F::CmdMgr.PublicConColorMsg(colorRed, "\n-----------------------------------------------------\n");
			F::CmdMgr.PublicConColorMsg(colorRed, "Necola Mod Loaded!  ");
			F::CmdMgr.PublicConColorMsg(colorGreen, "Necola Mod Loaded!  ");
			F::CmdMgr.PublicConColorMsg(colorBlue, "Necola Mod Loaded!\n");
			F::CmdMgr.PublicConColorMsg(colorWhite, buf);
			F::CmdMgr.PublicConColorMsg(colorRed, "\n-----------------------------------------------------\n");
		}
	}
}




void ModPolymorphism::LoadModelMappingsForWeapon(int weaponID, int onlyPoly) {
	if(onlyPoly > 0) {
		if(!I::ModelInfo || !G::WeaponPoly.hasModelName(weaponID)
				|| !G::WeaponPoly.isPolyAvailable(weaponID, onlyPoly)) return;
		for(const auto& candidate : F::AddonVPKMgr.GetModelCandidates()) {
			if(candidate.weaponId != weaponID || candidate.poly != onlyPoly) continue;
			for(const auto& name : G::WeaponPoly.getModelNames(weaponID)) {
				if(m_activeNoWorldModelReplace && name.find("w_") != std::string::npos
						&& weaponID != NECOLA_LASER) continue;
				const int sourceIndex = I::ModelInfo->GetModelIndex(name.c_str());
				if(sourceIndex <= 0) continue;
				const std::string generated = G::Util.convertToNecolaModelName(name.c_str(), onlyPoly);
				const auto supplied = std::find_if(candidate.models.begin(), candidate.models.end(),
					[&](const auto& model) { return _stricmp(model.path.c_str(), generated.c_str()) == 0; });
				if(supplied != candidate.models.end() && !supplied->anchor) continue;
				const int generatedIndex = supplied != candidate.models.end()
					? I::ModelInfo->GetModelIndex(generated.c_str()) : 0;
				G::WeaponPoly.addModelIndex(sourceIndex, onlyPoly,
					generatedIndex > 0 ? generatedIndex : sourceIndex);
				if(generatedIndex > 0) G::WeaponPoly.addModelIndex(generatedIndex, 0, sourceIndex);
			}
			break;
		}
		return;
	}
	if (!I::NetworkStringTable || !I::EngineClient || !I::FileSystem || !I::ModelInfo
			|| !I::MDLCache) {
		G::WeaponPoly.setAvailablePolys(weaponID, {});
		if(weaponID == NECOLA_AMMOSPAWN) F::AddonVPKMgr.PublishAvailableAmmoModelPolys();
		return;
	}
	if (!G::WeaponPoly.hasModelName(weaponID)
			|| !G::WeaponPoly.hasCandidatePolymorphisms(weaponID)) {
		return;
	}

	INetworkStringTable* pModelPrecache = I::NetworkStringTable->FindTable("modelprecache");
	if (!pModelPrecache) {
		G::WeaponPoly.setAvailablePolys(weaponID, {});
		if(weaponID == NECOLA_AMMOSPAWN) F::AddonVPKMgr.PublishAvailableAmmoModelPolys();
		return;
	}

	const char* gamePath = I::EngineClient->GetGameDirectory();
	if (gamePath) {
		std::string cachePath = std::string(gamePath) + "\\addons\\necola\\cache";
		I::FileSystem->AddSearchPath(cachePath.c_str(), "GAME", PATH_ADD_TO_TAIL, true);
	}

	const int maxPoly = G::WeaponPoly.weaponPolymorphisCount[weaponID];
	const auto& modelNames = G::WeaponPoly.getModelNames(weaponID);
	const bool observerReady = MdlRuntimeBridge::Enabled
		&& F::MdlRuntime.IsHeaderObserverReady();
	std::vector<int> available;

	struct PendingModelMapping {
		int sourceIndex = 0;
		int generatedIndex = 0;
		const model_t* generatedModel = nullptr;
		std::string generatedPath;
		bool supplied = false;
		bool anchor = false;
		CachedMdlKind kind = CachedMdlKind::Unsupported;
		bool accepted = false;
	};

	for(const auto& candidate : F::AddonVPKMgr.GetModelCandidates()) {
		if(candidate.weaponId != weaponID || candidate.poly <= 0 || candidate.poly > maxPoly) continue;
		const int poly = candidate.poly;
		std::vector<PendingModelMapping> pending;
		for(const auto& model : candidate.models) {
			PendingModelMapping mapping;
			mapping.generatedPath = model.path;
			mapping.supplied = true;
			mapping.anchor = model.anchor;
			mapping.kind = model.kind;
			pending.push_back(std::move(mapping));
		}

		for(const auto& name : modelNames) {
			if(m_activeNoWorldModelReplace && name.find("w_") != std::string::npos
					&& weaponID != NECOLA_LASER) continue;
			const int sourceIndex = I::ModelInfo->GetModelIndex(name.c_str());
			const std::string generated = G::Util.convertToNecolaModelName(name.c_str(), poly);
			auto supplied = std::find_if(pending.begin(), pending.end(), [&](const auto& mapping) {
				return _stricmp(mapping.generatedPath.c_str(), generated.c_str()) == 0;
			});
			if(supplied != pending.end()) {
				supplied->sourceIndex = sourceIndex;
			} else {
				PendingModelMapping fallback;
				fallback.sourceIndex = sourceIndex;
				pending.push_back(std::move(fallback));
			}
		}

		bool hasAnchor = false;
		bool anchorsAccepted = true;
		for(auto& mapping : pending) {
			if(!mapping.supplied) continue;
			if(I::FileSystem->FileExists(mapping.generatedPath.c_str(), "GAME")) {
				mapping.generatedModel = I::ModelInfo->FindOrLoadModel(mapping.generatedPath.c_str());
			}
			MDLHandle_t handle = static_cast<MDLHandle_t>(0xFFFF);
			if(TryGetOwnedGeneratedModelHandle(mapping.generatedModel, mapping.generatedPath, handle)) {
				m_loadedGeneratedModels.emplace(mapping.generatedModel,
					LoadedGeneratedModel{mapping.generatedPath, handle});
				MDLHandle_t observedHandle = static_cast<MDLHandle_t>(0xFFFF);
				bool valid = false;
				const bool observed = MdlRuntimeBridge::Enabled
					&& F::MdlRuntime.TryGetHeaderResult(
						mapping.generatedPath, &observedHandle, &valid);
				const bool validObservation = observed && valid && observedHandle == handle;
				mapping.accepted = mapping.kind == CachedMdlKind::DelegatedExternal
					? MdlRuntimeBridge::Enabled && validObservation
					: mapping.kind == CachedMdlKind::NativeIdst && (!observerReady || validObservation);
			}
			if(mapping.anchor) {
				hasAnchor = true;
				anchorsAccepted = anchorsAccepted && mapping.accepted;
			}
		}

		bool accepted = hasAnchor && anchorsAccepted;
		if(accepted) {
			for(auto& mapping : pending) {
				if(!mapping.supplied || !mapping.accepted) continue;
				const int registeredIndex = pModelPrecache->AddString(false, mapping.generatedPath.c_str());
				mapping.generatedIndex = I::ModelInfo->GetModelIndex(mapping.generatedPath.c_str());
				if(registeredIndex < 0 || mapping.generatedIndex <= 0) {
					accepted = false;
				}
			}
		}
		for(const auto& mapping : pending) {
			const bool useGenerated = accepted && mapping.supplied && mapping.accepted;
			if(mapping.sourceIndex <= 0) continue;
			G::WeaponPoly.addModelIndex(mapping.sourceIndex, poly,
				useGenerated ? mapping.generatedIndex : mapping.sourceIndex);
			if(useGenerated) {
				G::WeaponPoly.addModelIndex(mapping.generatedIndex, 0, mapping.sourceIndex);
			}
		}
		if(accepted) {
			available.push_back(poly);
		}
	}
	G::WeaponPoly.setAvailablePolys(weaponID, std::move(available));
	if(weaponID == NECOLA_AMMOSPAWN) F::AddonVPKMgr.PublishAvailableAmmoModelPolys();
}

void ModPolymorphism::LoadModel() {
	G::WeaponPoly.clearEntity();
	G::WeaponPoly.clearPrecache();
	G::WeaponPoly.clearModelIndex();
	G::WeaponPoly.clearAvailablePolys();
	bool loadPolyInfo = G::WeaponPoly.initializeFromJsonFile("necola/modPolymorphismData.json");
	G::WeaponPoly.ammoModelPolyMap.clear();
	if(!loadPolyInfo) {
		spdlog::info("[ModelPolymorphis]LevelInitPreEntity->initializeFromJsonFile fail. feature disabled.");
		G::Vars.enableModelPolymorphism = false;
		m_enabled = false;
	} else {
		for (const auto& [weaponID, unusedCount] : G::WeaponPoly.weaponPolymorphisCount) {
			(void)unusedCount;
			LoadModelMappingsForWeapon(weaponID);
		}
		F::AddonVPKMgr.PublishAvailableAmmoModelPolys();

		if(m_activePolyMode == 2 || m_activePolyMode == 3) {
			G::WeaponPoly.resetChapterRandomSelections();
			if(m_activeNoDefaultVModel) {
				for(const auto& candidate : F::AddonVPKMgr.GetModelCandidates()) {
					SelectPolyByMode(candidate.weaponId);
				}
			}
		}
	}
}

void ModPolymorphism::CheckLocalWeaponNoDefaultOnce() {
	if (!m_activeNoDefaultVModel || !G::Vars.enableModelPolymorphism || !m_enabled
		|| !I::EngineClient || !I::ClientEntityList || !I::ModelInfo) {
		return;
	}
	if (!I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

	int localIndex = I::EngineClient->GetLocalPlayer();
	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(localIndex)->As<C_TerrorPlayer*>();
	if (!pLocal || pLocal->deadflag()) return;
	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if (!pWeapon) return;
	const int entIndex = pWeapon->entindex();

	int viewModelIndex = pWeapon->m_iViewModelIndex();
	const model_t* viewModel = viewModelIndex > 0 ? I::ModelInfo->GetModel(viewModelIndex) : nullptr;
	if (!viewModel) return;

	const char* viewModelName = I::ModelInfo->GetModelName(viewModel);
	if (!viewModelName) return;

	// The first-person model is the authoritative model for this recovery.  An
	// _ncl world/entity model alone is not enough: ADS and sequence lookup use
	// the viewmodel's sequence table.
	if (viewModelName && strstr(viewModelName, "_ncl") != nullptr) return;

	ClientClass* pCC = pWeapon->GetClientClass();
	int weaponId = pCC ? G::Util.entityClassID2WeaponID(pCC->m_ClassID) : pWeapon->GetWeaponID();
	if (weaponId == NECOLA_WEAPON_MELEE) {
		const model_t* model = pWeapon->GetModel();
		if (model) {
			weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
		}
	}
	if (G::WeaponPoly.hasPolymorphis(weaponId)) {
		int poly = G::WeaponPoly.containsEntity(entIndex)
			? G::WeaponPoly.getPolyByEntityID(entIndex) : SelectPolyByMode(weaponId);
		if (!G::WeaponPoly.isPolyAvailable(weaponId, poly)) {
			poly = SelectPolyByMode(weaponId);
		}
		G::WeaponPoly.addEntity(entIndex, poly);

		// The map-init pass may have run before this weapon's source model was
		// registered.  Retry only this weapon/poly once the source model is
		// visible; do not call the full LoadModel path again.
		LoadModelMappingsForWeapon(weaponId, poly);
	} else {
		G::WeaponPoly.addEntity(entIndex, 0);
	}
}

void ModPolymorphism::RegisterNclQcParticles() {
		if (!G::Vars.shootingParticlesFXChange) return;
		if (!G::Vars.enableModelPolymorphism || !m_enabled) return;

		for (const auto& candidate : F::AddonVPKMgr.GetModelCandidates()) {
			const int weaponID = candidate.weaponId;
			const int polyNum = candidate.poly;
			if (!G::WeaponPoly.isPolyAvailable(weaponID, polyNum)) continue;
			if (!G::WeaponPoly.hasModelName(weaponID)) continue;

			if (!G::Util.isTracerChangerSupportWeaponID(weaponID)) continue;

			const std::vector<std::string> modelNames = G::WeaponPoly.getModelNames(weaponID);
			for (const std::string& name : modelNames) {
				if (name.find("v_models") == std::string::npos) continue;

				int sourceModexIndex = I::ModelInfo->GetModelIndex(name.c_str());
				if (sourceModexIndex <= 0) continue;

				{
					std::string necolaModelName = G::Util.convertToNecolaModelName(name.c_str(), polyNum);

					int necolaModelIndex = I::ModelInfo->GetModelIndex(necolaModelName.c_str());
					if (necolaModelIndex <= 0) continue;

					if (G::Particle.isEmptyCustomQcTracer(necolaModelIndex)
						|| G::Particle.isEmptyCustomQcMuzzle(necolaModelIndex)
						|| G::Particle.hasTracersQc(necolaModelIndex)
						|| G::Particle.hasMuzzleQc(necolaModelIndex)) {
						continue;
					}

					const model_t* qcModel = I::ModelInfo->GetModel(necolaModelIndex);
					if (!qcModel) continue;

					bool emptyQcTracerFlag = true;
					bool emptyQcMuzzleFlag = true;
					const char* kvText = I::ModelInfo->GetModelKeyValueText(qcModel);
					if (kvText && strcmp(kvText, "") != 0) {
						KeyValues* pKeyVals = G::KeyVals.MNew();
						if (pKeyVals) {
							G::KeyVals.Init(pKeyVals, necolaModelName.c_str());

							if (G::KeyVals.LoadFromBuffer(pKeyVals, (int)necolaModelName.c_str(), necolaModelName.c_str(), kvText, 0, 0)) {

								const char* tracerTmp = G::KeyVals.GetString(pKeyVals, "necola_tracer", "error");
								if (tracerTmp && strcmp(tracerTmp, "error") != 0 && tracerTmp[0] != '\0') {
									G::Particle.addSourceQcTracers(necolaModelIndex, tracerTmp);
									emptyQcTracerFlag = false;
								}

								const char* muzzleTmp = G::KeyVals.GetString(pKeyVals, "necola_muzzle", "error");
								if (muzzleTmp && strcmp(muzzleTmp, "error") != 0 && muzzleTmp[0] != '\0') {
									G::Particle.addSourceQcMuzzle(necolaModelIndex, muzzleTmp);
									emptyQcMuzzleFlag = false;
								}

							}
						}
						pKeyVals = nullptr;
					}
					if (emptyQcTracerFlag) {
						G::Particle.addEmptyCustomQcTracerModelIndex(necolaModelIndex);
					}
					if (emptyQcMuzzleFlag) {
						G::Particle.addEmptyCustomQcMuzzleModelIndex(necolaModelIndex);
					}
				}
			}
		}
	}

void ModPolymorphism::PrecacheSound() {
	if(!I::EngineSound) {
		return;
	}
	if(I::SoundEmitterSystemBase) {
		if(I::FileSystem && I::FileSystem->FileExists("scripts\\game_sounds_necola.txt", "GAME")) {
			//spdlog::info("ModPolymorphism::PrecacheSound  AddSoundsFromFile");
			I::SoundEmitterSystemBase->AddSoundsFromFileOffset("scripts\\game_sounds_necola.txt");
		}

	}

}


void ModPolymorphism::PrecacheNecolaSound() {
	if(!m_enabled) return;
	if(!I::EngineSound) {
		return;
	}
	if(I::SoundEmitterSystemBase) {
		FileFindHandle_t findHandle;
		const char* pFilename = I::FileSystem->FindFirst("scripts/necola_sound_*.txt", &findHandle);
		while (pFilename)
		{
			char fullPath[256];
			snprintf(fullPath, sizeof(fullPath), "scripts/%s", pFilename);
			I::SoundEmitterSystemBase->AddSoundsFromFileOffset(fullPath);
			pFilename = I::FileSystem->FindNext(findHandle);
		}
		I::FileSystem->FindClose(findHandle);
	}

}

void ModPolymorphism::CacheEntityPolyInVGui() {
	if (!I::EngineClient->IsInGame()) {
		return;
	}
	for (int n = 1; n < (I::ClientEntityList->GetMaxEntities() + 1); n++) {
		C_BaseEntity* pEntity = I::ClientEntityList->GetClientEntity(n)->As<C_BaseEntity*>();
		if (!pEntity || pEntity->IsDormant()) {
			continue;
		}
		int entIndex = pEntity->entindex();
		if(G::WeaponPoly.containsEntity(entIndex)) {
			continue;
		}
		ClientClass* pCC = pEntity->GetClientClass();
		if(pCC) {
			switch(pCC->m_ClassID) {
				case CTerrorMeleeWeapon:
					{
						const model_t* model = pEntity->GetModel();
						if(model) {
							int weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
							if(G::WeaponPoly.hasPolymorphis(weaponId)) {
								int poly = SelectPolyByMode(weaponId);

								C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
								C_BaseCombatCharacter* weaponOwner = pCombatWeapon->m_hOwner()->As<C_BaseCombatCharacter*>();
								if(weaponOwner) {
									int playerEntityId = weaponOwner->entindex();
									if(G::WeaponPoly.hasPrecache(playerEntityId, weaponId)) {
										poly = G::WeaponPoly.popPrecache(playerEntityId, weaponId);
										if(poly != 0 && !G::WeaponPoly.isPolyAvailable(weaponId, poly)) poly = 0;
									}
								}

								G::WeaponPoly.addEntity(entIndex, poly);
							}
						}
						break;
					}
				case CWeaponSpawn:
					{
						C_WeaponSpawn* weaponSpawnEntity = pEntity->As<C_WeaponSpawn*>();
						int weaponId = weaponSpawnEntity->GetWeaponID();
						//spdlog::info("[ModPoly] CacheEntityPolyInVGui: CWeaponSpawn [{}]", weaponId);
						if(weaponId == NECOLA_WEAPON_MELEE) {
							const model_t* model = pEntity->GetModel();
							if(model) {
								weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
							}
						}
						if(G::WeaponPoly.hasPolymorphis(weaponId)){
							int poly = SelectPolyByMode(weaponId);
							G::WeaponPoly.addEntity(entIndex, poly);
						}
						break;
					}
				case CBaseUpgradeItem:
					{
						const model_t* model = pEntity->GetModel();
						if(model) {
							const char* modelName = I::ModelInfo->GetModelName(model);
							if(modelName) {
								// spdlog::info("[ModPoly] modelName:[{}] ", modelName);
								if(strstr(modelName, "exploding_ammo") != nullptr) {
									if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_UPGRADEPACK_EXPLOSIVE_PROP)) {
										int poly = SelectPolyByMode(NECOLA_WEAPON_UPGRADEPACK_EXPLOSIVE_PROP);
										G::WeaponPoly.addEntity(entIndex, poly);
									}
								}
								else if(strstr(modelName, "incendiary_ammo") != nullptr) {
									if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_UPGRADEPACK_INCENDIARY_PROP)) {
										int poly = SelectPolyByMode(NECOLA_WEAPON_UPGRADEPACK_INCENDIARY_PROP);
										G::WeaponPoly.addEntity(entIndex, poly);
									}
								}
								else if(strstr(modelName, "w_laser_sights") != nullptr) {
									// spdlog::info("[ModPoly] hasPoly:[{}]", G::WeaponPoly.hasPolymorphis(NECOLA_LASER));
									if(G::WeaponPoly.hasPolymorphis(NECOLA_LASER)) {
										int poly = SelectPolyByMode(NECOLA_LASER);
										G::WeaponPoly.addEntity(entIndex, poly);
									}
								}
							}
						}

						break;
					}
				case CWeaponAmmoSpawn:
					{
						if(G::WeaponPoly.hasPolymorphis(NECOLA_AMMOSPAWN)
						   && !G::WeaponPoly.containsEntity(entIndex)) {
							const model_t* model = pEntity->GetModel();
							if(model) {
								std::string modelPath = I::ModelInfo->GetModelName(model);
								if(!modelPath.empty()) {
									if(G::WeaponPoly.ammoModelPolyMap.empty()) {
										int poly = SelectPolyByMode(NECOLA_AMMOSPAWN);
										G::WeaponPoly.addEntity(entIndex, poly);
									} else {
										auto it = G::WeaponPoly.ammoModelPolyMap.find(modelPath);
										if(it != G::WeaponPoly.ammoModelPolyMap.end() && !it->second.empty()) {
											const auto& valid = it->second;
											int idx = G::WeaponPoly.rand_int(m_activeNoDefaultVModel ? 1 : 0, (int)valid.size());
											int poly = (idx == 0) ? 0 : valid[idx - 1];
											G::WeaponPoly.addEntity(entIndex, poly);
										} else {
											G::WeaponPoly.addEntity(entIndex, 0);
										}
									}
								}
							}
						}
						break;
					}
				case CPistol:
				case CSubMachinegun:
				case CPumpShotgun:
				case CAutoShotgun:
				case CAssaultRifle:
				case CSniperRifle:
				case CSMG_Silenced:
				case CShotgun_Chrome:
				case CRifle_Desert:
				case CSniper_Military:
				case CShotgun_SPAS:
				case CFirstAidKit:
				case CMolotov:
				case CPipeBomb:
				case CPainPills:
				case CChainsaw:
				case CGrenadeLauncher:
				case CItem_Adrenaline:
				case CItemDefibrillator:
				case CItem_VomitJar:
				case CRifle_AK47:
				case CMagnumPistol:
				case CSMG_MP5:
				case CItemUpgradePackIncendiary:
				case CItemUpgradePackExplosive:
				case CRifle_SG552:
				case CSniper_AWP:
				case CSniper_Scout:
				case CRifle_M60:
					{
						int currentWeaponId = G::Util.entityClassID2WeaponID(pCC->m_ClassID);
						if(G::WeaponPoly.hasPolymorphis(currentWeaponId)){
							int poly = SelectPolyByMode(currentWeaponId);
							G::WeaponPoly.addEntity(entIndex, poly);

						}
						break;
					}
				default:
					{
						break;
					}
			}

		}


	}
}

void ModPolymorphism::CacheEntityPolyInCreated(C_BaseEntity* pEntity) {
	if(pEntity->entindex() != -1) {
		if(pEntity->IsBaseCombatWeapon()) {
			C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
			if(pCombatWeapon) {

				int entIndex = pEntity->entindex();
				ClientClass* pCC = pEntity->GetClientClass();
				if (!pCC) return;
				int currentWeaponId = G::Util.entityClassID2WeaponID(pCC->m_ClassID);
				if(G::WeaponPoly.hasPolymorphis(currentWeaponId)){
					int poly = SelectPolyByMode(currentWeaponId);
					G::WeaponPoly.addEntity(entIndex, poly);

				}
			}
		} else {
			ClientClass* pCC = pEntity->GetClientClass();
			if (pCC) {
				int entIndex = pEntity->entindex();
				switch(pCC->m_ClassID) {
					case CWeaponAmmoSpawn:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_AMMOSPAWN)) {
								const model_t* model = pEntity->GetModel();
								if(model) {
									std::string modelPath = I::ModelInfo->GetModelName(model);
									if(G::WeaponPoly.ammoModelPolyMap.empty()) {
										G::WeaponPoly.addEntity(entIndex, SelectPolyByMode(NECOLA_AMMOSPAWN));
									} else {
										auto it = G::WeaponPoly.ammoModelPolyMap.find(modelPath);
										if(it != G::WeaponPoly.ammoModelPolyMap.end() && !it->second.empty()) {
											const auto& valid = it->second;
											int idx = G::WeaponPoly.rand_int(m_activeNoDefaultVModel ? 1 : 0, (int)valid.size());
											int poly = (idx == 0) ? 0 : valid[idx - 1];
											G::WeaponPoly.addEntity(entIndex, poly);
										} else {
											G::WeaponPoly.addEntity(entIndex, 0);
										}
									}
								}
							}
							break;
						}
					case CMolotovProjectile:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_MOLOTOV)) {
								int poly = SelectPolyByMode(NECOLA_WEAPON_MOLOTOV);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
							break;
						}
					case CPipeBombProjectile:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_PIPEBOMB)) {
								int poly = SelectPolyByMode(NECOLA_WEAPON_PIPEBOMB);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
							break;
						}
					case CVomitJarProjectile:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_VOMITJAR)) {
								int poly = SelectPolyByMode(NECOLA_WEAPON_VOMITJAR);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
							break;
						}

					default:
						break;
				}
			}
		}
	}
}

void ModPolymorphism::CacheEntityPolyInSpawnerGiveItem(int userid, const char* itemName, int spawner) {
	if(G::WeaponPoly.containsEntity(spawner)) {
		int poly = G::WeaponPoly.getPolyByEntityID(spawner);
		int weaponId = G::Util.getWeaponIDByWeaponName(itemName);
		if(weaponId != -1) {
			if(strcmp(itemName, "weapon_melee") == 0) {
				weaponId = -1;
				C_BaseEntity* spawnerEntity = I::ClientEntityList->GetClientEntity(spawner)->As<C_BaseEntity*>();
				if (spawnerEntity) {
					int modelIndex = spawnerEntity->m_nModelIndex();
					const model_t* spawnModel = I::ModelInfo->GetModel(modelIndex);
					if (spawnModel) {
						const char* modelName = I::ModelInfo->GetModelName(spawnModel);
						weaponId = G::Util.getWeaponIDWithSubtype(modelName);
					}
				}

			}
			if(weaponId != -1) {
				int userEntityIndex = I::EngineClient->GetPlayerForUserID(userid);
				G::WeaponPoly.addPrecache(userEntityIndex, weaponId, poly);

			}
		}
	}
}

void ModPolymorphism::ModifyEntityPolyPerFrame() {
	for(auto it = G::WeaponPoly.entityPolymorphis.begin(); it != G::WeaponPoly.entityPolymorphis.end(); ++it) {
		int entIndex = it->first;
		C_BaseEntity* pEntity = I::ClientEntityList->GetClientEntity(entIndex)->As<C_BaseEntity*>();
		if (!pEntity) {
			continue;
		}
		ClientClass* pCC = pEntity->GetClientClass();
		if(pEntity->IsBaseCombatWeapon()){
			C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
			if(pCombatWeapon) {
				int poly = it->second;
				int currentWeaponId = pCC ? G::Util.entityClassID2WeaponID(pCC->m_ClassID) : -1;
				if(currentWeaponId == NECOLA_WEAPON_MELEE && pCombatWeapon->GetModel()) {
					currentWeaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(pCombatWeapon->GetModel()));
				}
				if(pCombatWeapon->m_hOwner()) {
					if(pCC && pCC->m_ClassID != CTerrorMeleeWeapon) {
						C_BaseCombatCharacter* weaponOwner = pCombatWeapon->m_hOwner()->As<C_BaseCombatCharacter*>();
						if(weaponOwner) {
							int playerEntityId = weaponOwner->entindex();
							if(G::WeaponPoly.hasPrecache(playerEntityId, currentWeaponId)) {
								poly = G::WeaponPoly.popPrecache(playerEntityId, currentWeaponId);
							}
						}
					}

				}
				if(poly != 0 && !G::WeaponPoly.isPolyAvailable(currentWeaponId, poly)) poly = 0;
				it->second = poly;
				int sourceIViewModelIndex = pCombatWeapon->m_iViewModelIndex();
				int sourceIWorldModelIndex = pCombatWeapon->m_iWorldModelIndex();
				int sourceNModelIndex = pCombatWeapon->m_nModelIndex();


				int newIViewModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(sourceIViewModelIndex, poly);
				int newIWorldModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(sourceIWorldModelIndex, poly);
				int newNModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(sourceNModelIndex, poly);

				if(!m_activeNoWorldModelReplace) {
					pCombatWeapon->m_iWorldModelIndex() = newIWorldModelIndex;
				}
				pCombatWeapon->m_iViewModelIndex() = newIViewModelIndex;
				pCombatWeapon->m_nModelIndex() = newNModelIndex;

			}

		}
		else {
			if (!pCC) {
				continue;
			}
			int poly = it->second;
			if(poly > 0) {
				int classId = pCC->m_ClassID;
				if(classId != CWeaponSpawn
				   && classId != CBaseUpgradeItem
				   && classId != CWeaponAmmoSpawn
				   && classId != CMolotovProjectile
				   && classId != CPipeBombProjectile
				   && classId != CVomitJarProjectile) {
					continue;
				}
				int modelIndex = pEntity->m_nModelIndex();
				if(m_activeNoWorldModelReplace && pCC->m_ClassID == CWeaponSpawn) {
					poly = 0;
				}
				int newModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(modelIndex, poly);
				if(modelIndex != newModelIndex) {
					pEntity->m_nModelIndex() = newModelIndex;
					pEntity->SetModelInternalOffset(I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newModelIndex)));
				}
			}
		}
	}


}

bool ModPolymorphism::SyncViewModelToActiveWeapon() {
	if (!I::EngineClient || !I::ClientEntityList || !I::ModelInfo) {
		return false;
	}

	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
	if (!pLocal || pLocal->deadflag()) {
		return false;
	}
	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if (!pWeapon) {
		return false;
	}
	C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
	if (!pViewModel) {
		return false;
	}
	C_BaseEntity* pViewModelWeapon = pViewModel->m_hWeapon().Get();
	if (!pViewModelWeapon || pViewModelWeapon->entindex() != pWeapon->entindex()) {
		return false;
	}

	int weaponViewModelIndex = pWeapon->m_iViewModelIndex();
	if (pWeapon->GetWeaponID() == NECOLA_WEAPON_PISTOL) {
		weaponViewModelIndex = pWeapon->m_nModelIndex();
	}

	const int currentViewModelIndex = pViewModel->m_nModelIndex();
	const model_t* indexedViewModel = I::ModelInfo->GetModel(currentViewModelIndex);
	const model_t* internalViewModel = pViewModel->GetModel();
	const model_t* weaponViewModel = I::ModelInfo->GetModel(weaponViewModelIndex);
	if (!indexedViewModel || !internalViewModel || !weaponViewModel) {
		return false;
	}

	// Recv props can arrive in separate packets.  Do not use a sequence table
	// until the network model index, internal model pointer, active weapon model,
	// and viewmodel weapon handle all describe the same weapon family.
	const char* indexedName = I::ModelInfo->GetModelName(indexedViewModel);
	const char* internalName = I::ModelInfo->GetModelName(internalViewModel);
	const char* weaponName = I::ModelInfo->GetModelName(weaponViewModel);
	if (!indexedName || !internalName || !weaponName) return false;
	const std::string indexedBase = G::Util.stripNclSuffix(indexedName);
	const std::string internalBase = G::Util.stripNclSuffix(internalName);
	const std::string weaponBase = G::Util.stripNclSuffix(weaponName);
	if (_stricmp(indexedBase.c_str(), internalBase.c_str()) != 0
		|| _stricmp(indexedBase.c_str(), weaponBase.c_str()) != 0) {
		return false;
	}

	// An unsupported/unregistered entity has no ModPoly state to apply.  It is
	// ready for normal handling only after the same recv convergence checks.
	if (!G::WeaponPoly.containsEntity(pWeapon->entindex())) return true;

	// Match the pre-403a4dd behaviour: derive the selected poly from the model
	// already owned by the viewmodel.  The weapon model is only a readiness
	// signal, never the source of a cross-family write.
	int weaponId = pWeapon->GetWeaponID();
	if(weaponId == NECOLA_WEAPON_MELEE) weaponId = G::Util.getWeaponIDWithSubtype(weaponName);
	int poly = G::WeaponPoly.getPolyByEntityID(pWeapon->entindex());
	if(poly != 0 && !G::WeaponPoly.isPolyAvailable(weaponId, poly)) {
		poly = 0;
		G::WeaponPoly.addEntity(pWeapon->entindex(), poly);
	}
	const int targetIndex = G::WeaponPoly.getPolyIndexBySourceIndex(currentViewModelIndex, poly);
	const model_t* targetModel = I::ModelInfo->GetModel(targetIndex);
	if (!targetModel) {
		return false;
	}
	const std::string targetBase = G::Util.stripNclSuffix(I::ModelInfo->GetModelName(targetModel));
	if (_stricmp(indexedBase.c_str(), targetBase.c_str()) != 0) return false;

	if (currentViewModelIndex == targetIndex) {
		F::AdsMgr.OnViewModelModelChanged(pViewModel);
		return true;
	}

	// The server/prediction path may restore only the replicated model index
	// while the viewmodel's internal model pointer is already the selected ncl
	// model.  In that common case SetModel would rebuild model-instance state,
	// invalidate bones/material work, and then select the exact same model.
	// Restore the client-side index only; call the engine SetModel path when the
	// internal model itself genuinely differs from the requested variant.
	if (internalViewModel == targetModel) {
		pViewModel->m_nModelIndex() = targetIndex;
		F::AdsMgr.OnViewModelModelChanged(pViewModel);
		return true;
	}

	pViewModel->m_nModelIndex() = targetIndex;
	pViewModel->SetModelInternalOffset(I::ModelInfo->GetModelName(targetModel));
	F::AdsMgr.OnViewModelModelChanged(pViewModel);
	return true;
}

void ModPolymorphism::ModifyLocalPlayerViewModel() {
	SyncViewModelToActiveWeapon();
}
