#include "AddonVPKLoader.h"
#include "MdlRuntimeBridge.h"
#include "../../Vars.h"
#include "../../../sdk/utils/ModelIdentity.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <memory>
#include <unordered_set>
#include <spdlog/spdlog.h>
#include <Windows.h>

static const uint32_t VPK_SIGNATURE = 0x55AA1234;
static const uint16_t VPK_EMBEDDED_ARCHIVE = 0x7FFF;
static const int ADDON_CACHE_LOADER_REVISION = 7;


static bool NativeNarrowToUtf8(const std::string& text, std::string& utf8) {
	utf8.clear();
	if(text.empty()) return true;

	const int textLength = static_cast<int>(text.size());
	const int wideLength = MultiByteToWideChar(
		CP_ACP, 0, text.data(), textLength, nullptr, 0);
	if(wideLength <= 0) return false;

	std::wstring wide(static_cast<size_t>(wideLength), L'\0');
	if(MultiByteToWideChar(CP_ACP, 0, text.data(), textLength,
			wide.data(), wideLength) != wideLength) {
		return false;
	}

	const int utf8Length = WideCharToMultiByte(
		CP_UTF8, 0, wide.data(), wideLength, nullptr, 0, nullptr, nullptr);
	if(utf8Length <= 0) return false;

	utf8.resize(static_cast<size_t>(utf8Length));
	if(WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength,
			utf8.data(), utf8Length, nullptr, nullptr) != utf8Length) {
		utf8.clear();
		return false;
	}
	return true;
}

static std::string PathForLog(const std::string& path) {
	std::string utf8;
	return NativeNarrowToUtf8(path, utf8) ? utf8 : path;
}

static std::string NormalizePath(std::string path) {
	std::replace(path.begin(), path.end(), '/', '\\');
	return path;
}

static std::string NormalizeLowerPath(std::string path) {
	std::replace(path.begin(), path.end(), '\\', '/');
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return path;
}

static bool EndsWithCaseInsensitive(const std::string& value, const std::string& suffix) {
	if(value.size() < suffix.size()) return false;
	return NormalizeLowerPath(value.substr(value.size() - suffix.size())) == NormalizeLowerPath(suffix);
}

static CachedMdlKind ClassifyMdlHeader(const std::array<unsigned char, 8>& header,
		size_t headerBytes) {
	static constexpr std::array<unsigned char, 7> DelegatedHeader = {
		0x4D, 0x44, 0x4C, 0x43, 0x59, 0x50, 0x54
	};
	if(headerBytes >= 4 && std::equal(header.begin(), header.begin() + 4, "IDST")) {
		return CachedMdlKind::NativeIdst;
	}
	if(MdlRuntimeBridge::Enabled && headerBytes >= DelegatedHeader.size()
			&& std::equal(DelegatedHeader.begin(), DelegatedHeader.end(), header.begin())) {
		return CachedMdlKind::DelegatedExternal;
	}
	return CachedMdlKind::Unsupported;
}

static const std::string& DelegatedKindValue() {
	static const std::string value = {
		0x64, 0x65, 0x6C, 0x65, 0x67, 0x61, 0x74, 0x65, 0x64, 0x2D,
		0x65, 0x6E, 0x63, 0x72, 0x79, 0x70, 0x74, 0x65, 0x64
	};
	return value;
}

static const char* CachedMdlKindName(CachedMdlKind kind) {
	switch(kind) {
	case CachedMdlKind::NativeIdst: return "native-idst";
	case CachedMdlKind::DelegatedExternal:
		return MdlRuntimeBridge::Enabled ? DelegatedKindValue().c_str() : "unsupported";
	case CachedMdlKind::Unsupported: return "unsupported";
	}
	return "unsupported";
}

static bool TryParseCachedMdlKind(const std::string& value, CachedMdlKind& kind) {
	if(value == "native-idst") {
		kind = CachedMdlKind::NativeIdst;
		return true;
	}
	if(MdlRuntimeBridge::Enabled && value == DelegatedKindValue()) {
		kind = CachedMdlKind::DelegatedExternal;
		return true;
	}
	return false;
}

static bool ClassifyCachedMdlFile(const std::filesystem::path& path, CachedMdlKind& kind) {
	std::ifstream stream(path, std::ios::binary);
	if(!stream.is_open()) return false;
	std::array<unsigned char, 8> header = {};
	stream.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
	const size_t headerBytes = static_cast<size_t>(stream.gcount());
	if(stream.bad()) return false;
	kind = ClassifyMdlHeader(header, headerBytes);
	return true;
}

static bool IsModelCacheOutputPath(const std::string& path) {
	return EndsWithCaseInsensitive(path, ".mdl")
		|| EndsWithCaseInsensitive(path, ".vvd")
		|| EndsWithCaseInsensitive(path, ".vtx");
}

static bool IsSafeRelativeCachePath(const std::filesystem::path& path) {
	if(path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) return false;
	for(const auto& component : path) {
		if(component == ".." || component == ".") return false;
	}
	return true;
}

static bool BuildContainedCacheOutputPath(const std::string& cacheRoot,
		const std::string& relativePath, std::string& outputPath) {
	std::string normalizedRelative = relativePath;
	std::replace(normalizedRelative.begin(), normalizedRelative.end(), '\\', '/');
	const std::filesystem::path relative(normalizedRelative);
	if(!IsSafeRelativeCachePath(relative)) return false;
	outputPath = (std::filesystem::path(cacheRoot) / relative).lexically_normal().string();
	return true;
}

static nlohmann::json BuildSourceInventoryJson(const std::vector<VPKSourceFingerprint>& inventory) {
	nlohmann::json result = nlohmann::json::array();
	for(const auto& item : inventory) {
		result.push_back({
			{"fileName", item.fileName},
			{"fileSize", item.fileSize},
			{"lastWriteTime", item.lastWriteTime}
		});
	}
	return result;
}

static bool IsInvalidAddonContentPath(const std::string& fullPath) {
	std::string path = fullPath;
	std::replace(path.begin(), path.end(), '\\', '/');
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return path.rfind("maps/", 0) == 0 || path.rfind("missions/", 0) == 0;
}

void AddonVPKLoader::BuildModelLookup() {
	m_modelToWeaponId.clear();
	m_weaponRequiresVModel.clear();
	// Build reverse lookup from G::WeaponPoly's weaponModelMap
	// We replicate the known weapon model paths and map them to weapon IDs
	// This matches initSourceModelName() in WeaponModelsManager.h
	const auto& buildEntry = [this](int weaponId, const std::string& modelPath) {
		// Normalize path to lowercase for matching
		std::string lower = modelPath;
		std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
		m_modelToWeaponId[lower] = weaponId;
	};

	// Replicate the weapon model mappings from WeaponModelsManager::initSourceModelName
	// Iterate all known weapon IDs
	std::vector<int> weaponIds = {
		1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,20,21,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,
		39,40,
		60,61,62,63,64,65,66,67,68,69,70,71,72,73,80,81
	};
	for(int wid : weaponIds) {
		if(G::WeaponPoly.hasModelName(wid)) {
			bool requiresVModel = false;
			for(const auto& name : G::WeaponPoly.getModelNames(wid)) {
				buildEntry(wid, name);
				if(IsVModelPath(name)) {
					requiresVModel = true;
				}
			}
			m_weaponRequiresVModel[wid] = requiresVModel;
		}
	}
}

int AddonVPKLoader::MatchModelToWeapon(const std::string& modelPath) {
	std::string lower = modelPath;
	std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
	// Replace backslashes with forward slashes
	std::replace(lower.begin(), lower.end(), '\\', '/');

	auto it = m_modelToWeaponId.find(lower);
	if(it != m_modelToWeaponId.end()) {
		return it->second;
	}
	return -1;
}

void AddonVPKLoader::BuildSoundLookup() {
	m_soundToWeaponId.clear();
	// Build reverse lookup from WeaponSoundManager's source sounds
	std::vector<int> weaponIds = {
		1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,20,21,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,
		60,61,62,63,64,65,66,67,68,69,70,71,72,73
	};
	for(int wid : weaponIds) {
		if(G::WeaponSound.hasSourceSound(wid)) {
			for(const auto& name : G::WeaponSound.getSourceSounds(wid)) {
				std::string lower = name;
				std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
				m_soundToWeaponId[lower] = wid;
			}
		}
	}
}

int AddonVPKLoader::MatchSoundToWeapon(const std::string& soundPath) {
	std::string path = soundPath;
	std::transform(path.begin(), path.end(), path.begin(), ::tolower);
	std::replace(path.begin(), path.end(), '\\', '/');

	// Strip "sound/" prefix if present (VPK stores sounds under sound/ directory)
	if(path.size() > 6 && path.substr(0, 6) == "sound/") {
		path = path.substr(6);
	}

	auto it = m_soundToWeaponId.find(path);
	if(it != m_soundToWeaponId.end()) {
		return it->second;
	}
	return -1;
}

bool AddonVPKLoader::ParseVPKDirectory(const std::string& vpkDirPath, std::vector<VPKFileInfo>& outFiles) {
	std::ifstream file(vpkDirPath, std::ios::binary);
	if(!file.is_open()) {
		spdlog::warn("[AddonVPK] Failed to open VPK: {}", PathForLog(vpkDirPath));
		return false;
	}

	// Read header
	VPKHeader header = {};
	file.read(reinterpret_cast<char*>(&header.signature), 4);
	if(header.signature != VPK_SIGNATURE) {
		spdlog::warn("[AddonVPK] Invalid VPK signature in: {}", PathForLog(vpkDirPath));
		return false;
	}
	file.read(reinterpret_cast<char*>(&header.version), 4);
	file.read(reinterpret_cast<char*>(&header.treeSize), 4);

	if(header.version == 2) {
		file.read(reinterpret_cast<char*>(&header.fileDataSectionSize), 4);
		file.read(reinterpret_cast<char*>(&header.archiveMD5SectionSize), 4);
		file.read(reinterpret_cast<char*>(&header.otherMD5SectionSize), 4);
		file.read(reinterpret_cast<char*>(&header.signatureSectionSize), 4);
	}

	uint32_t headerSize = (header.version == 2) ? 28 : 12;

	// Parse directory tree
	auto readString = [&file]() -> std::string {
		std::string result;
		char c;
		while(file.get(c) && c != '\0') {
			result += c;
		}
		return result;
	};

	while(true) {
		std::string extension = readString();
		if(extension.empty()) break;

		while(true) {
			std::string path = readString();
			if(path.empty()) break;

			while(true) {
				std::string filename = readString();
				if(filename.empty()) break;

				// Read directory entry
				VPKDirectoryEntry entry;
				file.read(reinterpret_cast<char*>(&entry.crc), 4);
				file.read(reinterpret_cast<char*>(&entry.preloadBytes), 2);
				file.read(reinterpret_cast<char*>(&entry.archiveIndex), 2);
				file.read(reinterpret_cast<char*>(&entry.entryOffset), 4);
				file.read(reinterpret_cast<char*>(&entry.entryLength), 4);
				file.read(reinterpret_cast<char*>(&entry.terminator), 2);

				uint32_t preloadOffset = static_cast<uint32_t>(file.tellg());

				// Skip preload data
				if(entry.preloadBytes > 0) {
					file.seekg(entry.preloadBytes, std::ios::cur);
				}

				// Build full path
				std::string fullPath;
				if(path == " " || path.empty()) {
					fullPath = filename + "." + extension;
				} else {
					fullPath = path + "/" + filename + "." + extension;
				}

				VPKFileInfo info;
				info.fullPath = fullPath;
				info.extension = extension;
				info.baseName = filename;
				info.directory = (path == " ") ? "" : path;
				info.crc = entry.crc;
				info.archiveIndex = entry.archiveIndex;
				info.entryOffset = entry.entryOffset;
				info.entryLength = entry.entryLength;
				info.preloadBytes = entry.preloadBytes;
				info.preloadOffset = preloadOffset;

				outFiles.push_back(info);
			}
		}
	}

	return true;
}

bool AddonVPKLoader::ExtractAndWriteFile(const std::string& vpkBasePath, const std::string& vpkDirPath,
									  const VPKFileInfo& fileInfo, const std::string& outputPath,
									  std::string* contentSha256, CachedMdlKind* mdlKind) {
	if(contentSha256) contentSha256->clear();
	if(mdlKind) *mdlKind = CachedMdlKind::Unsupported;
	const bool isModelFile = EndsWithCaseInsensitive(fileInfo.fullPath, ".mdl");
	std::array<unsigned char, 8> writtenHeader = {};
	size_t writtenHeaderBytes = 0;
	const auto captureWrittenHeader = [&](const char* data, size_t size) {
		if(!isModelFile || !data || size == 0 || writtenHeaderBytes >= writtenHeader.size()) return;
		const size_t count = std::min(size, writtenHeader.size() - writtenHeaderBytes);
		for(size_t i = 0; i < count; ++i) {
			writtenHeader[writtenHeaderBytes + i] = static_cast<unsigned char>(data[i]);
		}
		writtenHeaderBytes += count;
	};
	// Ensure output directory exists
	const std::string outputDir = std::filesystem::path(outputPath).parent_path().string();
	if(!outputDir.empty() && !EnsureDirectoryExists(outputDir)) {
		spdlog::warn("[AddonVPK] Failed to create output directory: {}", PathForLog(outputDir));
		return false;
	}

	std::ofstream outFile(outputPath, std::ios::binary);
	if(!outFile.is_open()) {
		spdlog::warn("[AddonVPK] Failed to create output file: {}", PathForLog(outputPath));
		return false;
	}
	std::unique_ptr<ModelIdentity::Sha256Hasher> contentHasher;
	if(contentSha256) {
		contentHasher = std::make_unique<ModelIdentity::Sha256Hasher>();
		if(!contentHasher->IsValid()) {
			outFile.close();
			std::error_code cleanupError;
			std::filesystem::remove(outputPath, cleanupError);
			return false;
		}
	}
	const auto failExtraction = [&]() {
		outFile.close();
		std::error_code cleanupError;
		std::filesystem::remove(outputPath, cleanupError);
		return false;
	};

	// Write preload data if any
	if(fileInfo.preloadBytes > 0) {
		std::ifstream dirFile(vpkDirPath, std::ios::binary);
		if(!dirFile.is_open()) return failExtraction();
		dirFile.seekg(fileInfo.preloadOffset, std::ios::beg);
		if(!dirFile.good()) return failExtraction();
		std::vector<char> preloadData(fileInfo.preloadBytes);
		dirFile.read(preloadData.data(), fileInfo.preloadBytes);
		if(dirFile.gcount() != static_cast<std::streamsize>(fileInfo.preloadBytes)) {
			return failExtraction();
		}
		captureWrittenHeader(preloadData.data(), preloadData.size());
		if(contentHasher && !contentHasher->Update(preloadData.data(), preloadData.size())) {
			return failExtraction();
		}
		outFile.write(preloadData.data(), fileInfo.preloadBytes);
		if(!outFile.good()) return failExtraction();
	}

	// Write archive data
	if(fileInfo.entryLength > 0) {
		std::string archivePath;
		if(fileInfo.archiveIndex == VPK_EMBEDDED_ARCHIVE) {
			// Data is in the directory file itself
			archivePath = vpkDirPath;
		} else {
			// Data is in a separate archive file
			char archiveNum[8];
			snprintf(archiveNum, sizeof(archiveNum), "_%03d", fileInfo.archiveIndex);
			archivePath = vpkBasePath + archiveNum + ".vpk";
		}

		std::ifstream archiveFile(archivePath, std::ios::binary);
		if(!archiveFile.is_open()) {
			spdlog::warn("[AddonVPK] Failed to open archive: {}", PathForLog(archivePath));
			return failExtraction();
		}

		if(fileInfo.archiveIndex == VPK_EMBEDDED_ARCHIVE) {
			// For embedded data, the offset is relative to the end of the tree section
			// We need to find the header size and tree size
			VPKHeader header = {};
			archiveFile.read(reinterpret_cast<char*>(&header.signature), 4);
			archiveFile.read(reinterpret_cast<char*>(&header.version), 4);
			archiveFile.read(reinterpret_cast<char*>(&header.treeSize), 4);
			if(!archiveFile.good()) return failExtraction();
			uint32_t headerSize = (header.version == 2) ? 28 : 12;
			archiveFile.seekg(headerSize + header.treeSize + fileInfo.entryOffset, std::ios::beg);
		} else {
			archiveFile.seekg(fileInfo.entryOffset, std::ios::beg);
		}
		if(!archiveFile.good()) return failExtraction();

		// Read and write in chunks
		const size_t chunkSize = 65536;
		uint32_t remaining = fileInfo.entryLength;
		std::vector<char> buffer(chunkSize);
		while(remaining > 0) {
			size_t toRead = std::min(static_cast<size_t>(remaining), chunkSize);
			archiveFile.read(buffer.data(), toRead);
			size_t bytesRead = static_cast<size_t>(archiveFile.gcount());
			if(bytesRead == 0) return failExtraction();
			captureWrittenHeader(buffer.data(), bytesRead);
			if(contentHasher && !contentHasher->Update(buffer.data(), bytesRead)) {
				return failExtraction();
			}
			outFile.write(buffer.data(), bytesRead);
			if(!outFile.good()) return failExtraction();
			remaining -= static_cast<uint32_t>(bytesRead);
		}
		if(remaining != 0) return failExtraction();
	}
	if(contentHasher) {
		std::string digest;
		if(!contentHasher->Finish(digest)) return failExtraction();
		*contentSha256 = std::move(digest);
	}

	outFile.close();
	if(outFile.fail()) {
		std::error_code cleanupError;
		std::filesystem::remove(outputPath, cleanupError);
		return false;
	}
	if(isModelFile) {
		const CachedMdlKind kind = ClassifyMdlHeader(writtenHeader, writtenHeaderBytes);
		if(mdlKind) *mdlKind = kind;
	}
	return true;
}

std::string AddonVPKLoader::BuildNecolaFileName(const std::string& baseName, const std::string& extension, int polyNum) {
	// Keep original extension at the end.
	// Example: a.dx90 + vtx -> a_ncl1.dx90.vtx
	std::string renamedBase = baseName;
	size_t variantPos = renamedBase.find('.');
	if(variantPos == std::string::npos) {
		renamedBase += "_ncl" + std::to_string(polyNum);
	} else {
		renamedBase.insert(variantPos, "_ncl" + std::to_string(polyNum));
	}
	return renamedBase + "." + extension;
}

bool AddonVPKLoader::EnsureDirectoryExists(const std::string& dirPath) {
	try {
		std::filesystem::create_directories(dirPath);
		return true;
	} catch(const std::exception&) {
		return false;
	}
}

std::string AddonVPKLoader::GetVPKBasePath(const std::string& vpkDirPath) {
	// Strip _dir.vpk to get base path
	std::string basePath = vpkDirPath;
	size_t pos = basePath.rfind("_dir.vpk");
	if(pos != std::string::npos) {
		return basePath.substr(0, pos);
	}
	// If no _dir suffix, strip .vpk
	pos = basePath.rfind(".vpk");
	if(pos != std::string::npos) {
		return basePath.substr(0, pos);
	}
	return basePath;
}

bool AddonVPKLoader::IsVModelPath(const std::string& fullPath) {
	auto icharEqual = [](char a, char b) {
		return ::tolower((unsigned char)a) == ::tolower((unsigned char)b);
	};
	auto containsCI = [&](const char* needle, size_t needleLen) {
		return std::search(fullPath.begin(), fullPath.end(),
			needle, needle + needleLen, icharEqual) != fullPath.end();
	};
	return containsCI("v_models/", 9) || containsCI("v_models\\", 9);
}

bool AddonVPKLoader::RequiresVModelForWeapon(int weaponId) const {
	auto it = m_weaponRequiresVModel.find(weaponId);
	if(it == m_weaponRequiresVModel.end()) {
		return false;
	}
	return it->second;
}

bool AddonVPKLoader::IsModelPath(const std::string& fullPath) {
	
	std::string path = fullPath;
	std::replace(path.begin(), path.end(), '\\', '/');
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return path.rfind("models/", 0) == 0;
	
	return false;
}

bool AddonVPKLoader::IsMaterialPath(const std::string& fullPath) {
	std::string path = fullPath;
	std::replace(path.begin(), path.end(), '\\', '/');
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return path.rfind("materials/", 0) == 0;
}

bool AddonVPKLoader::IsParticlesPath(const std::string& fullPath) {
	std::string path = fullPath;
	std::replace(path.begin(), path.end(), '\\', '/');
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return path.rfind("particles/", 0) == 0;
}

std::string AddonVPKLoader::StripSoundPrefix(const std::string& fullPath) {
	std::string path = fullPath;
	std::replace(path.begin(), path.end(), '\\', '/');

	std::string lower = path;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	if(lower.rfind("sound/", 0) == 0) {
		return path.substr(6);
	}
	return path;
}

std::string AddonVPKLoader::BuildModelGroupKey(const VPKFileInfo& fileInfo) {
	std::string normalizedBaseName = fileInfo.baseName;

	// VTX companion files may be stored as baseName.variant + ".vtx",
	// e.g. "a.dx90.vtx". Group them with "a.mdl"/"a.vvd".
	if(fileInfo.extension == "vtx") {
		size_t variantPos = normalizedBaseName.rfind('.');
		if(variantPos != std::string::npos) {
			normalizedBaseName = normalizedBaseName.substr(0, variantPos);
		}
	}

	if(fileInfo.directory.empty()) {
		return normalizedBaseName;
	}
	return fileInfo.directory + "/" + normalizedBaseName;
}

void AddonVPKLoader::ResetRuntimeScanState() {
	m_weaponPolyCount.clear();
	m_weaponVPKCount.clear();
	m_ammoModelPolyMap.clear();
	m_cachedSoundMappings.clear();
	m_viewModelIdentities.clear();
	m_modelCandidates.clear();
	m_generatedModelCandidates.clear();
	if(MdlRuntimeBridge::Enabled)
		F::MdlRuntime.RegisterCandidates(GetModelCandidates(), m_cacheDir);
	G::WeaponPoly.clearAvailablePolys();
	G::WeaponPoly.ammoModelPolyMap.clear();
	m_processedVPKCount = 0;
	G::WeaponSound.clear();
}

bool AddonVPKLoader::TryGetViewModelAssetId(const std::string& generatedModel,
		std::string& assetId) const {
	const auto it = m_viewModelIdentities.find(NormalizeLowerPath(generatedModel));
	if(it == m_viewModelIdentities.end()
			|| !G::WeaponPoly.isPolyAvailable(it->second.weaponId, it->second.poly)) return false;
	assetId = it->second.viewModelAssetId;
	return true;
}

bool AddonVPKLoader::TryGetViewModelIdentity(const std::string& generatedModel,
		ViewModelIdentityRecord& identity) const {
	const auto it = m_viewModelIdentities.find(NormalizeLowerPath(generatedModel));
	if(it == m_viewModelIdentities.end()
			|| !G::WeaponPoly.isPolyAvailable(it->second.weaponId, it->second.poly)) return false;
	identity = it->second;
	return true;
}

void AddonVPKLoader::PublishAvailableAmmoModelPolys() const {
	G::WeaponPoly.ammoModelPolyMap.clear();
	for(const auto& [model, candidates] : m_ammoModelPolyMap) {
		// Keep empty entries so a source without any accepted variants falls back
		// to itself instead of selecting another ammo source's variant.
		auto& available = G::WeaponPoly.ammoModelPolyMap[model];
		for(int poly : candidates) {
			if(G::WeaponPoly.isPolyAvailable(NECOLA_AMMOSPAWN, poly)) {
				available.push_back(poly);
			}
		}
	}
}

bool AddonVPKLoader::TryGetModelCandidate(const std::string& generatedModel,
		GeneratedMdlCandidate& candidate) const {
	const auto it = m_generatedModelCandidates.find(NormalizeLowerPath(generatedModel));
	if(it == m_generatedModelCandidates.end()) return false;
	candidate = it->second;
	return true;
}

bool AddonVPKLoader::RegisterViewModelIdentity(int weaponId, int poly,
		const std::string& sourceModel, const std::string& generatedModel,
		const std::string& mdlSha256Hex) {
	const std::string normalizedSource = NormalizeLowerPath(sourceModel);
	const std::string normalizedGenerated = NormalizeLowerPath(generatedModel);
	if(weaponId < 0 || poly <= 0 || poly > MAX_VPK_PER_WEAPON
			|| !IsModelPath(normalizedSource) || !IsVModelPath(normalizedSource)
			|| !EndsWithCaseInsensitive(normalizedSource, ".mdl")
			|| !IsModelPath(normalizedGenerated)
			|| !EndsWithCaseInsensitive(normalizedGenerated, ".mdl")
			|| !IsSafeRelativeCachePath(std::filesystem::path(normalizedSource))
			|| !IsSafeRelativeCachePath(std::filesystem::path(normalizedGenerated))) {
		return false;
	}

	std::string assetId;
	if(!ModelIdentity::BuildViewModelAssetId(normalizedSource, mdlSha256Hex, assetId)) return false;
	ViewModelIdentityRecord record{
		weaponId,
		poly,
		normalizedSource,
		normalizedGenerated,
		"sha256:" + mdlSha256Hex,
		std::move(assetId)
	};

	auto [it, inserted] = m_viewModelIdentities.emplace(normalizedGenerated, record);
	if(inserted) return true;
	const auto& existing = it->second;
	const bool identical = existing.weaponId == record.weaponId
		&& existing.poly == record.poly
		&& existing.sourceModel == record.sourceModel
		&& existing.generatedModel == record.generatedModel
		&& existing.mdlSha256 == record.mdlSha256
		&& existing.viewModelAssetId == record.viewModelAssetId;
	if(!identical) {
		spdlog::warn("[AddonVPK] Generated ViewModel identity collision: {}", normalizedGenerated);
	}
	return identical;
}

bool AddonVPKLoader::EnumerateAddonVPKs(std::vector<std::string>& outVpkFiles,
		std::vector<VPKSourceFingerprint>& outInventory) const {
	outVpkFiles.clear();
	outInventory.clear();

	WIN32_FIND_DATAA findData = {};
	const std::string searchPattern = m_addonDir + "\\*.vpk";
	HANDLE hFind = FindFirstFileA(searchPattern.c_str(), &findData);
	if(hFind == INVALID_HANDLE_VALUE) {
		const DWORD error = GetLastError();
		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
	}

	do {
		if(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

		const std::string fileName = findData.cFileName;
		const std::string lowerName = NormalizeLowerPath(fileName);
		if(!EndsWithCaseInsensitive(lowerName, ".vpk")) continue;

		ULARGE_INTEGER size = {};
		size.HighPart = findData.nFileSizeHigh;
		size.LowPart = findData.nFileSizeLow;
		ULARGE_INTEGER writeTime = {};
		writeTime.HighPart = findData.ftLastWriteTime.dwHighDateTime;
		writeTime.LowPart = findData.ftLastWriteTime.dwLowDateTime;

		// FindFirstFileA returns the file name in the active Windows ANSI code
		// page. Keep that byte representation for the existing file-access path,
		// but JSON strings must be valid UTF-8. Storing raw CP_ACP bytes here makes
		// nlohmann::json::dump reject Chinese VPK names and disables ModPoly after
		// an otherwise successful cache rebuild.
		std::string manifestFileName;
		if(!NativeNarrowToUtf8(lowerName, manifestFileName)) {
			const DWORD conversionError = GetLastError();
			spdlog::warn("[AddonVPK] Failed to convert a VPK inventory filename to UTF-8 (Win32 error {}).",
				conversionError);
			FindClose(hFind);
			outVpkFiles.clear();
			outInventory.clear();
			return false;
		}
		outInventory.push_back({manifestFileName, size.QuadPart, writeTime.QuadPart});

		bool isArchivePart = false;
		const size_t dotPos = lowerName.rfind('.');
		const size_t underscorePos = lowerName.rfind('_', dotPos);
		if(underscorePos != std::string::npos && dotPos != std::string::npos && dotPos > underscorePos) {
			const std::string number = lowerName.substr(underscorePos + 1, dotPos - underscorePos - 1);
			isArchivePart = number.size() == 3
				&& std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
		}

		const std::string fullPath = m_addonDir + "\\" + fileName;
		if(EndsWithCaseInsensitive(lowerName, "_dir.vpk")) {
			outVpkFiles.push_back(fullPath);
		} else if(!isArchivePart) {
			const std::string dirVersion = fullPath.substr(0, fullPath.size() - 4) + "_dir.vpk";
			if(GetFileAttributesA(dirVersion.c_str()) == INVALID_FILE_ATTRIBUTES) {
				outVpkFiles.push_back(fullPath);
			}
		}
	} while(FindNextFileA(hFind, &findData));
	FindClose(hFind);

	std::sort(outInventory.begin(), outInventory.end(), [](const auto& lhs, const auto& rhs) {
		return lhs.fileName < rhs.fileName;
	});
	std::sort(outVpkFiles.begin(), outVpkFiles.end(), [](const auto& lhs, const auto& rhs) {
		return NormalizeLowerPath(lhs) < NormalizeLowerPath(rhs);
	});
	return true;
}

bool AddonVPKLoader::TryLoadCacheManifest(const std::vector<VPKSourceFingerprint>& inventory) {
	using json = nlohmann::json;
	const std::filesystem::path manifestPath = std::filesystem::path(m_cacheDir) / "cache_manifest.json";
	try {
		if(!std::filesystem::is_regular_file(manifestPath)
				|| std::filesystem::file_size(manifestPath) > 4 * 1024 * 1024) {
			return false;
		}

		std::ifstream stream(manifestPath, std::ios::binary);
		if(!stream.is_open()) return false;
		json doc;
		stream >> doc;
		if(!doc.is_object() || doc.value("schemaVersion", 0) != 2
				|| doc.value("loaderRevision", 0) != ADDON_CACHE_LOADER_REVISION
				|| !doc.value("complete", false)) {
			return false;
		}
		if(!doc.contains("sourceInventory") || doc["sourceInventory"] != BuildSourceInventoryJson(inventory)) {
			return false;
		}

		std::unordered_map<int, int> weaponPolyCount;
		std::unordered_map<int, int> weaponVpkCount;
		std::unordered_map<std::string, std::vector<int>> ammoModelPolyMap;
		std::vector<CachedSoundMapping> soundMappings;
		std::unordered_map<std::string, ViewModelIdentityRecord> viewModelIdentities;
		std::vector<ModPolyVariantCandidate> modelCandidates;
		std::unordered_map<std::string, GeneratedMdlCandidate> generatedModelCandidates;

		for(const auto& item : doc.value("weaponPolyCounts", json::array())) {
			const int weaponId = item.value("weaponId", -1);
			const int count = item.value("count", -1);
			if(weaponId < 0 || m_weaponRequiresVModel.find(weaponId) == m_weaponRequiresVModel.end()
					|| count < 0 || count > MAX_VPK_PER_WEAPON) return false;
			weaponPolyCount[weaponId] = count;
		}
		for(const auto& item : doc.value("weaponVpkCounts", json::array())) {
			const int weaponId = item.value("weaponId", -1);
			const int count = item.value("count", -1);
			if(weaponId < 0 || m_weaponRequiresVModel.find(weaponId) == m_weaponRequiresVModel.end()
					|| count < 0 || count > MAX_VPK_PER_WEAPON) return false;
			weaponVpkCount[weaponId] = count;
		}
		for(const auto& item : doc.value("ammoModelPolyMap", json::array())) {
			const std::string model = item.value("model", "");
			if(model.empty() || !item.contains("polys") || !item["polys"].is_array()) return false;
			auto& polys = ammoModelPolyMap[model];
			for(const auto& value : item["polys"]) {
				const int poly = value.get<int>();
				if(poly <= 0 || poly > MAX_VPK_AMMO_SPAWN) return false;
				polys.push_back(poly);
			}
		}
		if(!doc.contains("variants") || !doc["variants"].is_array()) return false;
		for(const auto& item : doc["variants"]) {
			ViewModelIdentityRecord record;
			record.weaponId = item.value("weaponId", -1);
			record.poly = item.value("poly", -1);
			record.sourceModel = NormalizeLowerPath(item.value("sourceModel", ""));
			record.generatedModel = NormalizeLowerPath(item.value("generatedModel", ""));
			record.mdlSha256 = NormalizeLowerPath(item.value("mdlSha256", ""));
			record.viewModelAssetId = NormalizeLowerPath(item.value("viewModelAssetId", ""));
			const auto count = weaponPolyCount.find(record.weaponId);
			if(record.weaponId < 0 || record.poly <= 0 || record.poly > MAX_VPK_PER_WEAPON
					|| !G::WeaponPoly.hasModelName(record.weaponId)
					|| count == weaponPolyCount.end() || record.poly > count->second
					|| !IsModelPath(record.sourceModel) || !IsVModelPath(record.sourceModel)
					|| !EndsWithCaseInsensitive(record.sourceModel, ".mdl")
					|| !IsModelPath(record.generatedModel)
					|| !EndsWithCaseInsensitive(record.generatedModel, ".mdl")
					|| !IsSafeRelativeCachePath(std::filesystem::path(record.sourceModel))
					|| !IsSafeRelativeCachePath(std::filesystem::path(record.generatedModel))
					|| !ModelIdentity::IsSha256Value(record.mdlSha256)
					|| !ModelIdentity::IsSha256Value(record.viewModelAssetId)) {
				return false;
			}
			const auto& sources = G::WeaponPoly.getModelNames(record.weaponId);
			if(std::none_of(sources.begin(), sources.end(), [&](const auto& source) {
					return NormalizeLowerPath(source) == record.sourceModel;
				}) || record.generatedModel != NormalizeLowerPath(
					G::Util.convertToNecolaModelName(record.sourceModel.c_str(), record.poly))) {
				return false;
			}
			std::string expectedAssetId;
			if(!ModelIdentity::BuildViewModelAssetId(record.sourceModel,
					record.mdlSha256.substr(7), expectedAssetId)
					|| expectedAssetId != record.viewModelAssetId) {
				return false;
			}
			auto [_, inserted] = viewModelIdentities.emplace(record.generatedModel, std::move(record));
			if(!inserted) return false;
		}
		size_t skippedSoundMappings = 0;
		const auto soundMappingItems = doc.find("soundMappings");
		if(soundMappingItems != doc.end() && soundMappingItems->is_array()) {
			for(const auto& item : *soundMappingItems) {
				try {
					if(!item.is_object()) {
						++skippedSoundMappings;
						continue;
					}
					CachedSoundMapping mapping;
					mapping.weaponId = item.value("weaponId", -1);
					mapping.sourceSound = item.value("sourceSound", "");
					mapping.poly = item.value("poly", -1);
					mapping.generatedSample = NormalizeLowerPath(item.value("generatedSample", ""));
					const std::filesystem::path generatedSamplePath(mapping.generatedSample);
					const std::string expectedSample = NormalizeLowerPath(
						G::WeaponSound.convertToNecolaSoundName(mapping.sourceSound, mapping.poly));
					if(mapping.weaponId < 0 || mapping.sourceSound.empty()
							|| mapping.poly <= 0 || mapping.poly > MAX_VPK_PER_WEAPON
							|| !IsSafeRelativeCachePath(generatedSamplePath)
							|| mapping.generatedSample != expectedSample
							|| !EndsWithCaseInsensitive(mapping.generatedSample, ".wav")) {
						++skippedSoundMappings;
						continue;
					}
					std::string generatedFile;
					if(!BuildContainedCacheOutputPath(m_soundDir, mapping.generatedSample, generatedFile)
							|| !std::filesystem::is_regular_file(generatedFile)) {
						++skippedSoundMappings;
						continue;
					}
					soundMappings.push_back(std::move(mapping));
				} catch(const std::exception&) {
					++skippedSoundMappings;
				}
			}
		} else if(soundMappingItems != doc.end()) {
			++skippedSoundMappings;
		}
		if(skippedSoundMappings > 0) {
			spdlog::warn("[AddonVPK] Ignored {} invalid or unavailable cached sound mappings; model cache remains usable.",
				skippedSoundMappings);
		}

		if(!doc.contains("modelOutputs") || !doc["modelOutputs"].is_array()) return false;
		std::unordered_set<std::string> modelOutputPaths;
		for(const auto& item : doc["modelOutputs"]) {
			const std::filesystem::path relative(item.value("path", ""));
			const uint64_t expectedSize = item.value("size", uint64_t{0});
			const std::string normalizedPath = NormalizeLowerPath(relative.generic_string());
			if(!IsSafeRelativeCachePath(relative) || !IsModelCacheOutputPath(normalizedPath)) return false;
			if(!modelOutputPaths.insert(normalizedPath).second) return false;
			const std::filesystem::path output = std::filesystem::path(m_cacheDir) / relative;
			if(!std::filesystem::is_regular_file(output)
					|| std::filesystem::file_size(output) != expectedSize) {
				return false;
			}
		}
		if(!doc.contains("modelCandidates") || !doc["modelCandidates"].is_array()) return false;
		std::unordered_set<uint64_t> candidateVariants;
		std::unordered_set<std::string> matchedViewModelIdentities;
		for(const auto& item : doc["modelCandidates"]) {
			if(!item.is_object() || !item.contains("models") || !item["models"].is_array()) return false;
			ModPolyVariantCandidate variant;
			variant.weaponId = item.value("weaponId", -1);
			variant.poly = item.value("poly", -1);
			if(variant.weaponId < 0
					|| m_weaponRequiresVModel.find(variant.weaponId) == m_weaponRequiresVModel.end()
					|| !G::WeaponPoly.hasModelName(variant.weaponId)
					|| variant.poly <= 0 || variant.poly > MAX_VPK_PER_WEAPON
					|| weaponPolyCount.find(variant.weaponId) == weaponPolyCount.end()
					|| variant.poly > weaponPolyCount[variant.weaponId]) {
				return false;
			}
			const uint64_t variantKey = (static_cast<uint64_t>(static_cast<uint32_t>(variant.weaponId)) << 32)
				| static_cast<uint32_t>(variant.poly);
			if(!candidateVariants.insert(variantKey).second) return false;

			std::unordered_map<std::string, std::string> expectedSources;
			std::unordered_set<std::string> remainingPaths;
			for(const auto& name : G::WeaponPoly.getModelNames(variant.weaponId)) {
				const std::string source = NormalizeLowerPath(name);
				const std::string generated = NormalizeLowerPath(
					G::Util.convertToNecolaModelName(source.c_str(), variant.poly));
				if(!EndsWithCaseInsensitive(source, ".mdl") || modelOutputPaths.count(generated) == 0) continue;
				expectedSources.emplace(generated, source);
				remainingPaths.insert(generated);
			}
			if(expectedSources.empty()) return false;
			for(const auto& modelItem : item["models"]) {
				if(!modelItem.is_object() || !modelItem.contains("path") || !modelItem["path"].is_string()
						|| !modelItem.contains("kind") || !modelItem["kind"].is_string()
						|| !modelItem.contains("anchor") || !modelItem["anchor"].is_boolean()) {
					return false;
				}
				GeneratedMdlCandidate model;
				model.path = NormalizeLowerPath(modelItem["path"].get<std::string>());
				model.anchor = modelItem["anchor"].get<bool>();
				if(!model.anchor || !TryParseCachedMdlKind(modelItem["kind"].get<std::string>(), model.kind)
						|| !IsModelPath(model.path) || !EndsWithCaseInsensitive(model.path, ".mdl")
						|| !IsSafeRelativeCachePath(std::filesystem::path(model.path))
						|| modelOutputPaths.count(model.path) == 0
						|| remainingPaths.erase(model.path) != 1) {
					return false;
				}
				CachedMdlKind onDiskKind = CachedMdlKind::Unsupported;
				if(!ClassifyCachedMdlFile(std::filesystem::path(m_cacheDir) / model.path, onDiskKind)
						|| onDiskKind != model.kind) {
					return false;
				}
				const bool inserted = generatedModelCandidates.emplace(model.path, model).second;
				if(!inserted) return false;
				variant.models.push_back(std::move(model));
			}
			if(!remainingPaths.empty()) return false;
			for(const auto& [generated, source] : expectedSources) {
				if(!IsVModelPath(source)) continue;
				const auto identity = viewModelIdentities.find(generated);
				if(identity == viewModelIdentities.end()
						|| identity->second.weaponId != variant.weaponId
						|| identity->second.poly != variant.poly
						|| identity->second.sourceModel != source
						|| identity->second.generatedModel != generated) return false;
				matchedViewModelIdentities.insert(generated);
			}
			modelCandidates.push_back(std::move(variant));
		}
		if(matchedViewModelIdentities.size() != viewModelIdentities.size()) return false;

		for(const auto& [weaponId, count] : weaponPolyCount) {
			if(!G::WeaponPoly.hasModelName(weaponId)) return false;
			for(int poly = 1; poly <= count; ++poly) {
				bool hasAnchorOutput = false;
				bool hasUnsupportedAnchor = false;
				for(const auto& name : G::WeaponPoly.getModelNames(weaponId)) {
					const std::string source = NormalizeLowerPath(name);
					const std::string generated = NormalizeLowerPath(
						G::Util.convertToNecolaModelName(source.c_str(), poly));
					if(!EndsWithCaseInsensitive(source, ".mdl") || modelOutputPaths.count(generated) == 0) continue;
					hasAnchorOutput = true;
					CachedMdlKind kind = CachedMdlKind::Unsupported;
					if(!ClassifyCachedMdlFile(std::filesystem::path(m_cacheDir) / generated, kind)) return false;
					hasUnsupportedAnchor = hasUnsupportedAnchor || kind == CachedMdlKind::Unsupported;
				}
				if(!hasAnchorOutput) return false;
				const uint64_t variantKey = (static_cast<uint64_t>(static_cast<uint32_t>(weaponId)) << 32)
					| static_cast<uint32_t>(poly);
				if(hasUnsupportedAnchor) {
					if(candidateVariants.count(variantKey) != 0) return false;
					for(const auto& [generated, identity] : viewModelIdentities) {
						if(identity.weaponId == weaponId && identity.poly == poly) return false;
					}
				} else if(candidateVariants.count(variantKey) != 1) {
					return false;
				}
			}
		}

		const int processedVpkCount = doc.value("processedVpkCount", -1);
		if(processedVpkCount < 0 || processedVpkCount > static_cast<int>(inventory.size())) return false;

		m_weaponPolyCount = std::move(weaponPolyCount);
		m_weaponVPKCount = std::move(weaponVpkCount);
		m_ammoModelPolyMap = std::move(ammoModelPolyMap);
		m_cachedSoundMappings = std::move(soundMappings);
		m_viewModelIdentities = std::move(viewModelIdentities);
		m_modelCandidates = std::move(modelCandidates);
		m_generatedModelCandidates = std::move(generatedModelCandidates);
		m_processedVPKCount = processedVpkCount;
		G::WeaponSound.clear();
		size_t failedSoundMappings = 0;
		for(const auto& mapping : m_cachedSoundMappings) {
			if(!G::WeaponSound.addSoundPoly(mapping.weaponId, mapping.sourceSound,
					mapping.poly)) {
				++failedSoundMappings;
			}
		}
		if(failedSoundMappings > 0) {
			spdlog::warn("[AddonVPK] Failed to restore {} cached sound mappings; model cache remains usable.",
				failedSoundMappings);
		}
		return true;
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Cache manifest rejected: {}", e.what());
		return false;
	}
}

bool AddonVPKLoader::WriteCacheManifest(const std::string& cacheRoot,
		const std::vector<VPKSourceFingerprint>& inventory) const {
	using json = nlohmann::json;
	try {
		json doc;
		doc["schemaVersion"] = 2;
		doc["loaderRevision"] = ADDON_CACHE_LOADER_REVISION;
		doc["complete"] = true;
		doc["sourceInventory"] = BuildSourceInventoryJson(inventory);
		doc["processedVpkCount"] = m_processedVPKCount;

		auto writeCountMap = [](const std::unordered_map<int, int>& values) {
			std::vector<std::pair<int, int>> sorted(values.begin(), values.end());
			std::sort(sorted.begin(), sorted.end());
			json result = json::array();
			for(const auto& [weaponId, count] : sorted) {
				result.push_back({{"weaponId", weaponId}, {"count", count}});
			}
			return result;
		};
		doc["weaponPolyCounts"] = writeCountMap(m_weaponPolyCount);
		doc["weaponVpkCounts"] = writeCountMap(m_weaponVPKCount);

		std::vector<std::pair<std::string, std::vector<int>>> ammoModels(
			m_ammoModelPolyMap.begin(), m_ammoModelPolyMap.end());
		std::sort(ammoModels.begin(), ammoModels.end(), [](const auto& lhs, const auto& rhs) {
			return NormalizeLowerPath(lhs.first) < NormalizeLowerPath(rhs.first);
		});
		doc["ammoModelPolyMap"] = json::array();
		for(auto& [model, polys] : ammoModels) {
			std::sort(polys.begin(), polys.end());
			doc["ammoModelPolyMap"].push_back({{"model", model}, {"polys", polys}});
		}

		std::vector<ViewModelIdentityRecord> variants;
		variants.reserve(m_viewModelIdentities.size());
		for(const auto& [_, record] : m_viewModelIdentities) variants.push_back(record);
		std::sort(variants.begin(), variants.end(), [](const auto& lhs, const auto& rhs) {
			return lhs.generatedModel < rhs.generatedModel;
		});
		doc["variants"] = json::array();
		for(const auto& record : variants) {
			doc["variants"].push_back({
				{"weaponId", record.weaponId},
				{"poly", record.poly},
				{"sourceModel", record.sourceModel},
				{"generatedModel", record.generatedModel},
				{"mdlSha256", record.mdlSha256},
				{"viewModelAssetId", record.viewModelAssetId}
			});
		}

		auto modelCandidates = m_modelCandidates;
		std::sort(modelCandidates.begin(), modelCandidates.end(), [](const auto& lhs, const auto& rhs) {
			if(lhs.weaponId != rhs.weaponId) return lhs.weaponId < rhs.weaponId;
			return lhs.poly < rhs.poly;
		});
		doc["modelCandidates"] = json::array();
		for(auto& variant : modelCandidates) {
			std::sort(variant.models.begin(), variant.models.end(), [](const auto& lhs, const auto& rhs) {
				return lhs.path < rhs.path;
			});
			json models = json::array();
			for(const auto& model : variant.models) {
				if(model.kind == CachedMdlKind::Unsupported) return false;
				models.push_back({
					{"path", NormalizeLowerPath(model.path)},
					{"kind", CachedMdlKindName(model.kind)},
					{"anchor", model.anchor}
				});
			}
			doc["modelCandidates"].push_back({
				{"weaponId", variant.weaponId},
				{"poly", variant.poly},
				{"models", std::move(models)}
			});
		}

		auto soundMappings = m_cachedSoundMappings;
		std::sort(soundMappings.begin(), soundMappings.end(), [](const auto& lhs, const auto& rhs) {
			if(lhs.weaponId != rhs.weaponId) return lhs.weaponId < rhs.weaponId;
			if(lhs.poly != rhs.poly) return lhs.poly < rhs.poly;
			return lhs.sourceSound < rhs.sourceSound;
		});
		doc["soundMappings"] = json::array();
		for(const auto& mapping : soundMappings) {
			doc["soundMappings"].push_back({
				{"weaponId", mapping.weaponId},
				{"sourceSound", mapping.sourceSound},
				{"poly", mapping.poly},
				{"generatedSample", mapping.generatedSample}
			});
		}

		struct OutputInfo { std::string path; uint64_t size; };
		std::vector<OutputInfo> outputs;
		const std::filesystem::path root(cacheRoot);
		if(std::filesystem::exists(root)) {
			for(const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
				if(!entry.is_regular_file()) continue;
				const auto relative = entry.path().lexically_relative(root);
				if(!IsSafeRelativeCachePath(relative)) return false;
				const std::string relativePath = NormalizeLowerPath(relative.generic_string());
				if(relativePath == "cache_manifest.json" || relativePath == "cache_manifest.json.tmp") continue;
				if(!IsModelCacheOutputPath(relativePath)) continue;
				outputs.push_back({relativePath, entry.file_size()});
			}
		}
		std::sort(outputs.begin(), outputs.end(), [](const auto& lhs, const auto& rhs) {
			return lhs.path < rhs.path;
		});
		doc["modelOutputs"] = json::array();
		for(const auto& output : outputs) {
			doc["modelOutputs"].push_back({{"path", output.path}, {"size", output.size}});
		}

		const std::filesystem::path manifestPath = root / "cache_manifest.json";
		const std::filesystem::path tempPath = root / "cache_manifest.json.tmp";
		std::ofstream stream(tempPath, std::ios::binary | std::ios::trunc);
		if(!stream.is_open()) return false;
		stream << doc.dump(2);
		stream.close();
		std::error_code removeError;
		std::filesystem::remove(manifestPath, removeError);
		std::filesystem::rename(tempPath, manifestPath);
		return true;
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Failed to write cache manifest: {}", e.what());
		return false;
	}
}

bool AddonVPKLoader::CommitStagingCache(const std::string& stagingDir) {
	try {
		const std::filesystem::path addonRoot = std::filesystem::absolute(m_addonDir).lexically_normal();
		const std::filesystem::path finalPath = std::filesystem::absolute(m_cacheDir).lexically_normal();
		const std::filesystem::path stagingPath = std::filesystem::absolute(stagingDir).lexically_normal();
		const std::filesystem::path backupPath = std::filesystem::absolute(m_cacheDir + ".backup").lexically_normal();
		if(finalPath.parent_path() != addonRoot || stagingPath.parent_path() != addonRoot
				|| backupPath.parent_path() != addonRoot) {
			spdlog::warn("[AddonVPK] Refusing cache commit outside addon root.");
			return false;
		}

		std::error_code ec;
		std::filesystem::remove_all(backupPath, ec);
		if(ec) return false;
		const bool hadFinal = std::filesystem::exists(finalPath);
		if(hadFinal) std::filesystem::rename(finalPath, backupPath);
		try {
			std::filesystem::rename(stagingPath, finalPath);
		} catch(...) {
			if(hadFinal && !std::filesystem::exists(finalPath) && std::filesystem::exists(backupPath)) {
				std::filesystem::rename(backupPath, finalPath);
			}
			throw;
		}
		std::filesystem::remove_all(backupPath, ec);
		return true;
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Failed to commit staging cache: {}", e.what());
		return false;
	}
}

bool AddonVPKLoader::MountCacheSearchPath() const {
	if(!I::FileSystem) return false;
	I::FileSystem->AddSearchPath(m_cacheDir.c_str(), "GAME", PATH_ADD_TO_TAIL, true);
	return true;
}

bool AddonVPKLoader::ScanAndLoadAddons() {
	ResetRuntimeScanState();
	BuildModelLookup();
	BuildSoundLookup();

	if(m_modelToWeaponId.empty()) {
		spdlog::info("[AddonVPK] No weapon model mappings found, skipping addon scan.");
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		return false;
	}

	// Determine game directory path
	const char* gamePath = I::EngineClient->GetGameDirectory();
	m_addonDir = NormalizePath(std::string(gamePath) + "\\addons\\necola");
	m_cacheDir = NormalizePath(std::string(gamePath) + "\\addons\\necola\\cache");
	m_soundDir = NormalizePath(std::string(gamePath) + "\\sound");

	std::vector<std::string> vpkFiles;
	std::vector<VPKSourceFingerprint> sourceInventory;
	if(!EnumerateAddonVPKs(vpkFiles, sourceInventory)) {
		spdlog::warn("[AddonVPK] Failed to enumerate addon VPK inventory.");
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		return false;
	}

	if(TryLoadCacheManifest(sourceInventory)) {
		if(MdlRuntimeBridge::Enabled)
			F::MdlRuntime.RegisterCandidates(GetModelCandidates(), m_cacheDir);
		MountCacheSearchPath();
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		spdlog::info("[AddonVPK] Cache hit: restored {} processed VPKs, {} ViewModel identities, and {} available sound mappings without extraction.",
			m_processedVPKCount, m_viewModelIdentities.size(), m_cachedSoundMappings.size());
		return !m_weaponPolyCount.empty();
	}
	if(!CleanupLegacyGeneratedSounds()) {
		spdlog::warn("[AddonVPK] Root sound cleanup failed after cache miss; ModPoly addons are disabled for this run.");
		ResetRuntimeScanState();
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		return false;
	}

	// A cache miss is rebuilt into a sibling staging directory.  The formal cache
	// remains untouched until the complete manifest has been written.
	ResetRuntimeScanState();
	const std::string stagingDir = m_cacheDir + ".staging";
	try {
		std::filesystem::create_directories(m_addonDir);
		const auto addonRoot = std::filesystem::absolute(m_addonDir).lexically_normal();
		const auto stagingPath = std::filesystem::absolute(stagingDir).lexically_normal();
		if(stagingPath.parent_path() != addonRoot) {
			spdlog::warn("[AddonVPK] Refusing staging cleanup outside addon root.");
			GeneratePolymorphismJson("necola\\modPolymorphismData.json");
			return false;
		}
		std::filesystem::remove_all(stagingPath);
		std::filesystem::create_directories(stagingPath);
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Failed to prepare staging cache: {}", e.what());
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		return false;
	}
	const std::string outputCacheDir = stagingDir;
	spdlog::info("[AddonVPK] Cache miss: rebuilding from {} logical VPKs.", vpkFiles.size());

	// Process each VPK
	bool cacheBuildFailed = false;
	for(const auto& vpkPath : vpkFiles) {
		//spdlog::info("[AddonVPK] Processing VPK: {}", vpkPath);

		std::vector<VPKFileInfo> fileList;
		if(!ParseVPKDirectory(vpkPath, fileList)) {
			spdlog::warn("[AddonVPK] Failed to parse VPK: {}", vpkPath);
			cacheBuildFailed = true;
			break;
		}

		if(std::any_of(fileList.begin(), fileList.end(), [](const VPKFileInfo& fi) {
			return IsInvalidAddonContentPath(fi.fullPath);
		})) {
			spdlog::warn("[AddonVPK] VPK contains maps/ or missions/ content, skipping: {}", PathForLog(vpkPath));
			continue;
		}

		// Group files by their base path (same directory + filename without extension)
		// to identify related model files (.mdl, .vvd, .vtx)
		std::unordered_map<std::string, std::vector<VPKFileInfo>> modelGroups;
		for(const auto& fi : fileList) {
			modelGroups[BuildModelGroupKey(fi)].push_back(fi);
		}

		// A weapon variant is admitted only by a supported V-model MDL. World models,
		// materials, textures, and sounds never create a weapon variant on their own.
		// Active non-weapon categories without V-models (upgrade-pack props,
		// ammo_spawn, laser sights, etc.) retain their source-model matching behavior.
		std::unordered_map<int, std::vector<VPKFileInfo>> vpkWeaponFilesCandidate;
		std::unordered_set<int> vpkVModelWeapons;
		for(const auto& [basePath, files] : modelGroups) {
			std::unordered_set<int> groupedWeaponIds;
			for(const auto& fi : files) {
				if(fi.extension != "mdl") {
					continue;
				}
				int weaponId = MatchModelToWeapon(fi.fullPath);
				if(weaponId == -1) {
					continue;
				}
				if(IsVModelPath(fi.fullPath)) {
					vpkVModelWeapons.insert(weaponId);
				}
				if(groupedWeaponIds.insert(weaponId).second) {
					for(const auto& relatedFile : files) {
						vpkWeaponFilesCandidate[weaponId].push_back(relatedFile);
					}
				}
			}
		}

		// Keep weapon entries that satisfy per-weapon v_model requirement.
		std::unordered_map<int, std::vector<VPKFileInfo>> vpkWeaponFiles;
		for(auto& [weaponId, files] : vpkWeaponFilesCandidate) {
			if(RequiresVModelForWeapon(weaponId) && vpkVModelWeapons.count(weaponId) == 0) {
				continue;
			}
			vpkWeaponFiles.emplace(weaponId, std::move(files));
		}

		// Skip VPK if no supported models are found.
		if(vpkWeaponFiles.empty()) {
			spdlog::warn("[AddonVPK] VPK has no supported model replacements, skipping: {}", PathForLog(vpkPath));
			continue;
		}


		{
			bool exceedsLimit = false;
			for(const auto& [weaponId, _] : vpkWeaponFiles) {
				int maxVpk = MAX_VPK_PER_WEAPON;
				if(weaponId == NECOLA_AMMOSPAWN) maxVpk = MAX_VPK_AMMO_SPAWN;
				else if(weaponId == NECOLA_LASER) maxVpk = MAX_VPK_LASER_SIGHT;
				if(m_weaponVPKCount[weaponId] >= maxVpk) {
					spdlog::warn("[AddonVPK] Weapon {} has already reached {} VPK sources, skipping VPK: {}", weaponId, maxVpk, PathForLog(vpkPath));
					exceedsLimit = true;
					break;
				}
			}
			if(exceedsLimit) {
				continue;
			}
			for(const auto& [weaponId, _] : vpkWeaponFiles) {
				m_weaponVPKCount[weaponId]++;
			}
			m_processedVPKCount++;
		}


		std::string vpkBasePath = GetVPKBasePath(vpkPath);

		// Extract materials directory files directly into cache.
		// Keep original relative paths and allow overwrite when names collide across VPKs.
		for(const auto& fi : fileList) {
			if(!IsMaterialPath(fi.fullPath)) {
				continue;
			}
			std::string outputPath;
			if(!BuildContainedCacheOutputPath(outputCacheDir, fi.fullPath, outputPath)) {
				spdlog::warn("[AddonVPK] Rejected unsafe material output path: {}", fi.fullPath);
				cacheBuildFailed = true;
				continue;
			}
			if(ExtractAndWriteFile(vpkBasePath, vpkPath, fi, outputPath)) {
				//spdlog::debug("[AddonVPK] Extracted material: {} -> {}", fi.fullPath, outputPath);
			} else {
				cacheBuildFailed = true;
			}
		}

		// Extract particles directory files directly into cache.
		for(const auto& fi : fileList) {
			if(!IsParticlesPath(fi.fullPath)) {
				continue;
			}
			std::string outputPath;
			if(!BuildContainedCacheOutputPath(outputCacheDir, fi.fullPath, outputPath)) {
				spdlog::warn("[AddonVPK] Rejected unsafe particle output path: {}", fi.fullPath);
				cacheBuildFailed = true;
				continue;
			}
			if(ExtractAndWriteFile(vpkBasePath, vpkPath, fi, outputPath)) {
				//spdlog::debug("[AddonVPK] Extracted particle: {} -> {}", fi.fullPath, outputPath);
			} else {
				cacheBuildFailed = true;
			}
		}

		// Extract unmatched .mdl files under models/ directly into cache.
		// These may be referenced via $include or as dependencies by matched weapon models.
		// Keep original relative paths and allow overwrite when names collide across VPKs.
		
		for(const auto& fi : fileList) {
			//|| !IsModelPath(fi.fullPath)
			if(fi.extension != "mdl" ) {
				continue;
			}
			
			if(MatchModelToWeapon(fi.fullPath) != -1) {
				continue;
			}

			std::string outputPath;
			if(!BuildContainedCacheOutputPath(outputCacheDir, fi.fullPath, outputPath)) {
				spdlog::warn("[AddonVPK] Rejected unsafe model output path: {}", fi.fullPath);
				cacheBuildFailed = true;
				continue;
			}
			if(ExtractAndWriteFile(vpkBasePath, vpkPath, fi, outputPath)) {
				//spdlog::debug("[AddonVPK] Extracted unmatched model: {} -> {}", fi.fullPath, outputPath);
			} else {
				cacheBuildFailed = true;
			}
		}
		
		// Check which weapon sounds this VPK provides
		// Only include sounds for weapons that also have models in this VPK
		std::unordered_map<int, std::vector<VPKFileInfo>> vpkWeaponSounds;
		for(const auto& fi : fileList) {
			if(fi.extension == "wav") {
				int weaponId = MatchSoundToWeapon(fi.fullPath);
				if(weaponId != -1 && vpkWeaponFiles.count(weaponId) > 0) {
					vpkWeaponSounds[weaponId].push_back(fi);
				}
			}
		}

		// Assign poly numbers for weapons with models in this VPK
		std::unordered_map<int, int> vpkPolyNums;
		for(const auto& [wid, _] : vpkWeaponFiles) {
			
			// if(m_weaponPolyCount[wid] >= 9) {
			// 	spdlog::warn("[AddonVPK] Weapon {} already has 9 variants (_ncl9), skipping further variants from: {}", wid, vpkPath);
			// 	continue;
			// }
			m_weaponPolyCount[wid]++;
			vpkPolyNums[wid] = m_weaponPolyCount[wid];
		}

		// Extract and rename model files
		for(auto& [weaponId, files] : vpkWeaponFiles) {
			auto polyIt = vpkPolyNums.find(weaponId);
			if(polyIt == vpkPolyNums.end()) {
				continue;
			}
			int polyNum = polyIt->second;
			ModPolyVariantCandidate candidate{weaponId, polyNum, {}};
			bool completeModelGroup = true;
			bool hasUnsupportedAnchor = false;

			for(const auto& fi : files) {
				if(fi.extension == "phy") {
					continue;
				}
				std::string newFileName = BuildNecolaFileName(fi.baseName, fi.extension, polyNum);
				std::string outputPath;
				const std::string relativeOutput = fi.directory.empty()
					? newFileName
					: fi.directory + "/" + newFileName;
				if(!BuildContainedCacheOutputPath(outputCacheDir, relativeOutput, outputPath)) {
					spdlog::warn("[AddonVPK] Rejected unsafe renamed model output path: {}", relativeOutput);
					cacheBuildFailed = true;
					completeModelGroup = false;
					continue;
				}

				const bool isAnchor = fi.extension == "mdl"
					&& MatchModelToWeapon(fi.fullPath) == weaponId;
				const bool isViewModelMdl = isAnchor && IsVModelPath(fi.fullPath);
				std::string mdlSha256;
				CachedMdlKind mdlKind = CachedMdlKind::Unsupported;
				if(ExtractAndWriteFile(vpkBasePath, vpkPath, fi, outputPath,
						isViewModelMdl ? &mdlSha256 : nullptr,
						isAnchor ? &mdlKind : nullptr)) {
					if(isAnchor) {
						const std::string generatedPath = NormalizeLowerPath(relativeOutput);
						candidate.models.push_back({generatedPath, mdlKind, true});
						hasUnsupportedAnchor = hasUnsupportedAnchor
							|| mdlKind == CachedMdlKind::Unsupported;
					}
					if(isViewModelMdl && !RegisterViewModelIdentity(weaponId, polyNum,
							fi.fullPath, relativeOutput, mdlSha256)) {
						spdlog::warn("[AddonVPK] Failed to register stable ViewModel identity: {}", fi.fullPath);
						cacheBuildFailed = true;
					}
					if(weaponId == NECOLA_AMMOSPAWN && fi.extension == "mdl") {
						m_ammoModelPolyMap[fi.fullPath].push_back(polyNum);
					}
				} else {
					cacheBuildFailed = true;
					completeModelGroup = false;
				}
			}

			if(!completeModelGroup || candidate.models.empty() || hasUnsupportedAnchor) {
				for(auto identity = m_viewModelIdentities.begin(); identity != m_viewModelIdentities.end();) {
					if(identity->second.weaponId == weaponId && identity->second.poly == polyNum) {
						identity = m_viewModelIdentities.erase(identity);
					} else {
						++identity;
					}
				}
				continue;
			}

			std::unordered_set<std::string> groupCandidatePaths;
			bool duplicateCandidate = false;
			for(const auto& model : candidate.models) {
				if(!groupCandidatePaths.insert(model.path).second
						|| m_generatedModelCandidates.find(model.path) != m_generatedModelCandidates.end()) {
					duplicateCandidate = true;
					break;
				}
			}
			if(duplicateCandidate) {
				cacheBuildFailed = true;
				continue;
			}
			for(const auto& model : candidate.models) {
				m_generatedModelCandidates.emplace(model.path, model);
			}
			m_modelCandidates.push_back(std::move(candidate));
		}

		if(!ExtractWeaponSounds(vpkBasePath, vpkPath, vpkWeaponSounds, vpkPolyNums)) {
			spdlog::warn("[AddonVPK] One or more sound mappings were unavailable; model cache rebuild will continue.");
		}
	}

	if(cacheBuildFailed) {
		spdlog::warn("[AddonVPK] Cache rebuild failed; formal cache was left untouched.");
		std::error_code cleanupError;
		std::filesystem::remove_all(stagingDir, cleanupError);
		ResetRuntimeScanState();
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		return false;
	}

	if(m_weaponPolyCount.empty()) {
		spdlog::info("[AddonVPK] No supported weapon content found in addon VPKs.");
	}

	if(!WriteCacheManifest(stagingDir, sourceInventory) || !CommitStagingCache(stagingDir)) {
		spdlog::warn("[AddonVPK] Cache rebuild could not be committed; ModPoly addons are disabled for this run.");
		std::error_code cleanupError;
		std::filesystem::remove_all(stagingDir, cleanupError);
		ResetRuntimeScanState();
		GeneratePolymorphismJson("necola\\modPolymorphismData.json");
		return false;
	}

	if(MdlRuntimeBridge::Enabled)
		F::MdlRuntime.RegisterCandidates(GetModelCandidates(), m_cacheDir);
	MountCacheSearchPath();
	GeneratePolymorphismJson("necola\\modPolymorphismData.json");
	spdlog::info("[AddonVPK] Cache rebuild committed: {} processed VPKs, {} ViewModel identities, and {} available sound mappings.",
		m_processedVPKCount, m_viewModelIdentities.size(), m_cachedSoundMappings.size());
	return !m_weaponPolyCount.empty();
}

bool AddonVPKLoader::ExtractWeaponSounds(const std::string& vpkBasePath, const std::string& vpkDirPath,
		const std::unordered_map<int, std::vector<VPKFileInfo>>& vpkWeaponSounds,
		const std::unordered_map<int, int>& vpkPolyNums) {
	bool success = true;
	for(const auto& [weaponId, sounds] : vpkWeaponSounds) {
		auto polyIt = vpkPolyNums.find(weaponId);
		if(polyIt == vpkPolyNums.end()) {
			continue;
		}

		const int polyNum = polyIt->second;
		for(const auto& fi : sounds) {
			const std::string relativeSoundPath = StripSoundPrefix(fi.fullPath);
			const int soundIndex = G::WeaponSound.findSourceSoundIndex(weaponId, relativeSoundPath);
			if(soundIndex < 0) {
				spdlog::warn("[AddonVPK] Failed to resolve source sound index: {}", relativeSoundPath);
				success = false;
				continue;
			}

			const auto& sourceSounds = G::WeaponSound.getSourceSounds(weaponId);
			if(soundIndex >= static_cast<int>(sourceSounds.size())) {
				success = false;
				continue;
			}
			const std::string& canonicalSource = sourceSounds[soundIndex];
			const std::string generatedSample = G::WeaponSound.convertToNecolaSoundName(
				canonicalSource, polyNum);
			std::string outputPath;
			if(!BuildContainedCacheOutputPath(m_soundDir, generatedSample, outputPath)
					|| !ExtractSoundFileWithReplacement(vpkBasePath, vpkDirPath, fi, outputPath)
					|| !G::WeaponSound.addSoundPoly(weaponId, canonicalSource, polyNum)) {
				spdlog::warn("[AddonVPK] Failed to create fixed _ncl sound sample for: {}", fi.fullPath);
				success = false;
				continue;
			}

			m_cachedSoundMappings.push_back({
				weaponId, canonicalSource, polyNum, NormalizeLowerPath(generatedSample)
			});
		}
	}
	return success;
}

bool AddonVPKLoader::CleanupLegacyGeneratedSounds() {
	try {
		// A manifest miss means the VPK set, loader format, or a required output changed.
		// Remove only the exact fixed names Necola can generate before extracting the
		// current set. Enumerating each known directory once avoids 99 existence checks
		// per source sample and never touches unrelated sound files.
		std::unordered_map<std::string, std::unordered_set<std::string>> allowedFilesByDirectory;
		for(const auto& [sourceSound, _] : m_soundToWeaponId) {
			for(int poly = 1; poly <= MAX_VPK_PER_WEAPON; ++poly) {
				const std::filesystem::path legacyRelative(
					NormalizeLowerPath(G::WeaponSound.convertToNecolaSoundName(sourceSound, poly)));
				if(!IsSafeRelativeCachePath(legacyRelative)) return false;
				auto& allowedFiles = allowedFilesByDirectory[
					NormalizeLowerPath(legacyRelative.parent_path().generic_string())];
				const std::string fileName = NormalizeLowerPath(legacyRelative.filename().generic_string());
				allowedFiles.insert(fileName);
				allowedFiles.insert(fileName + ".tmp");
			}
		}

		size_t removedCount = 0;
		for(const auto& [relativeDirectory, allowedFiles] : allowedFilesByDirectory) {
			std::string physicalDirectory;
			if(!BuildContainedCacheOutputPath(m_soundDir, relativeDirectory, physicalDirectory)) return false;
			const std::filesystem::path directoryPath(physicalDirectory);
			if(!std::filesystem::is_directory(directoryPath)) continue;

			for(const auto& entry : std::filesystem::directory_iterator(directoryPath)) {
				if(!entry.is_regular_file()) continue;
				const std::string fileName = NormalizeLowerPath(entry.path().filename().generic_string());
				if(allowedFiles.find(fileName) == allowedFiles.end()) continue;
				std::error_code removeError;
				if(std::filesystem::remove(entry.path(), removeError)) {
					++removedCount;
				} else if(removeError) {
					spdlog::warn("[AddonVPK] Failed to remove legacy sound {}: {}",
						PathForLog(entry.path().string()), removeError.message());
					return false;
				}
			}
		}

		// Revision 4 no longer uses the one-shot migration marker: cleanup is gated by
		// manifest cache misses instead. Remove the obsolete owned marker best-effort.
		std::error_code markerError;
		std::filesystem::remove(std::filesystem::path(m_addonDir)
			/ "modpoly_legacy_sound_cleanup_v1.done", markerError);
		spdlog::info("[AddonVPK] Cache miss root-sound cleanup completed; removed {} files.", removedCount);
		return true;
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Cache miss root-sound cleanup failed: {}", e.what());
		return false;
	}
}

bool AddonVPKLoader::ExtractSoundFileWithReplacement(const std::string& vpkBasePath,
		const std::string& vpkDirPath, const VPKFileInfo& fileInfo,
		const std::string& outputPath) {
	try {
		const std::filesystem::path targetPath(outputPath);
		const std::filesystem::path tempPath = targetPath.string() + ".tmp";
		if(!targetPath.parent_path().empty()) {
			std::filesystem::create_directories(targetPath.parent_path());
		}

		std::error_code cleanupError;
		std::filesystem::remove(tempPath, cleanupError);
		if(!ExtractAndWriteFile(vpkBasePath, vpkDirPath, fileInfo, tempPath.string())) {
			std::filesystem::remove(tempPath, cleanupError);
			return false;
		}

		try {
			if(!std::filesystem::copy_file(tempPath, targetPath,
					std::filesystem::copy_options::overwrite_existing)) {
				std::filesystem::remove(tempPath, cleanupError);
				return false;
			}
		} catch(const std::exception& e) {
			spdlog::warn("[AddonVPK] Failed to replace root sound {}: {}", outputPath, e.what());
			std::filesystem::remove(tempPath, cleanupError);
			return false;
		}

		std::filesystem::remove(tempPath, cleanupError);
		return true;
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Failed to extract root sound {}: {}", outputPath, e.what());
		return false;
	}
}

bool AddonVPKLoader::GeneratePolymorphismJson(const std::string& outputPath) {
	using json = nlohmann::json;
	json jsonArray = json::array();

	for(const auto& [weaponId, count] : m_weaponPolyCount) {
		json entry;
		entry["id"] = weaponId;
		entry["polymorphism"] = count;
		if(weaponId == NECOLA_AMMOSPAWN && !m_ammoModelPolyMap.empty()) {
			json ammoModels = json::object();
			for(const auto& [modelPath, polys] : m_ammoModelPolyMap) {
				ammoModels[modelPath] = polys;
			}
			entry["ammoModels"] = ammoModels;
		}
		jsonArray.push_back(entry);
	}

	try {
		std::filesystem::path jsonPath(outputPath);
		const auto parentPath = jsonPath.parent_path();
		if(!parentPath.empty()) {
			std::filesystem::create_directories(parentPath);
		}

		std::ofstream file(jsonPath, std::ios::binary);
		if(!file.is_open()) {
			spdlog::warn("[AddonVPK] Failed to create JSON file: {}", outputPath);
			return false;
		}
		file << jsonArray.dump(2);
		file.close();
		return true;
	} catch(const std::exception& e) {
		spdlog::warn("[AddonVPK] Failed to write JSON: {}", e.what());
		return false;
	}
}
