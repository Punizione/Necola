#include "ViewModelAddonCatalog.h"

#include "../../Vars.h"
#include "../../../sdk/SDK.h"
#include "../../../sdk/utils/ModelIdentity.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include <spdlog/spdlog.h>

namespace {

constexpr std::size_t MAX_MANIFEST_BYTES = 256u * 1024u;
constexpr std::size_t MAX_MANIFESTS = 128;
constexpr std::size_t MAX_ENTRIES_PER_MANIFEST = 256;
constexpr std::size_t MAX_TOTAL_DECLARATIONS = 1024;
constexpr std::size_t MAX_ADDON_PATH_BYTES = 259;

struct Declaration {
	std::string id;
	std::string name;
	std::string mdl;
	std::string hash;
	std::string manifest;
	std::size_t manifestIndex = 0;
	ViewModelAddonType type = ViewModelAddonType::Static;
};

struct ManifestFile {
	std::string normalizedName;
	std::string visibleName;
};

std::string ToLowerAscii(std::string value) {
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return value;
}

bool EndsWith(const std::string& value, const std::string& suffix) {
	return value.size() >= suffix.size()
		&& value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string TrimAsciiWhitespace(std::string value) {
	const auto isSpace = [](unsigned char c) {
		return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
	};
	std::size_t begin = 0;
	while(begin < value.size() && isSpace(static_cast<unsigned char>(value[begin]))) ++begin;
	std::size_t end = value.size();
	while(end > begin && isSpace(static_cast<unsigned char>(value[end - 1]))) --end;
	return value.substr(begin, end - begin);
}

bool ValidateDisplayName(const std::string& value, std::size_t& characterCount) {
	characterCount = 0;
	for(std::size_t i = 0; i < value.size();) {
		const unsigned char lead = static_cast<unsigned char>(value[i]);
		std::size_t length = 0;
		std::uint32_t codepoint = 0;
		if(lead <= 0x7F) {
			length = 1;
			codepoint = lead;
		} else if(lead >= 0xC2 && lead <= 0xDF) {
			length = 2;
			codepoint = lead & 0x1F;
		} else if(lead >= 0xE0 && lead <= 0xEF) {
			length = 3;
			codepoint = lead & 0x0F;
		} else if(lead >= 0xF0 && lead <= 0xF4) {
			length = 4;
			codepoint = lead & 0x07;
		} else {
			return false;
		}
		if(length > value.size() - i) return false;
		for(std::size_t j = 1; j < length; ++j) {
			const unsigned char continuation = static_cast<unsigned char>(value[i + j]);
			if((continuation & 0xC0) != 0x80) return false;
			codepoint = (codepoint << 6) | (continuation & 0x3F);
		}
		if((length == 3 && codepoint < 0x800) || (length == 4 && codepoint < 0x10000)
				|| codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
			return false;
		}
		if(codepoint < 0x20 || codepoint == 0x7F) return false;
		++characterCount;
		if(characterCount > 64) return false;
		i += length;
	}
	return characterCount >= 1;
}

bool IsValidManifestFileName(const std::string& fileName) {
	const std::string normalized = ToLowerAscii(fileName);
	constexpr const char* prefix = "necola_addon_";
	constexpr const char* suffix = ".json";
	if(normalized.rfind(prefix, 0) != 0 || !EndsWith(normalized, suffix)) return false;
	const std::size_t bodyBegin = std::strlen(prefix);
	const std::size_t bodyEnd = normalized.size() - std::strlen(suffix);
	if(bodyBegin >= bodyEnd) return false;
	for(std::size_t i = bodyBegin; i < bodyEnd; ++i) {
		const unsigned char c = static_cast<unsigned char>(normalized[i]);
		if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
	}
	return normalized == fileName;
}

bool IsValidAddonId(const std::string& id) {
	if(id.empty() || id.size() > 96) return false;
	for(std::size_t i = 0; i < id.size(); ++i) {
		const unsigned char c = static_cast<unsigned char>(id[i]);
		const bool valid = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
			|| c == '.' || c == '_' || c == '-';
		if(!valid) return false;
		if((i == 0 || i + 1 == id.size()) && !(std::isalnum(c) != 0)) return false;
	}
	return true;
}

bool NormalizeAddonModelPath(const std::string& original, std::string& normalized) {
	if(original.empty() || original.size() > MAX_ADDON_PATH_BYTES) return false;
	normalized = original;
	std::replace(normalized.begin(), normalized.end(), '\\', '/');
	normalized = ToLowerAscii(normalized);
	if(normalized.empty() || normalized.front() == '/' || normalized.find(':') != std::string::npos
			|| normalized.rfind("//", 0) == 0) {
		return false;
	}
	for(unsigned char c : normalized) {
		if(c < 0x20 || c == 0x7F || c >= 0x80) return false;
	}
	std::stringstream components(normalized);
	std::string component;
	while(std::getline(components, component, '/')) {
		if(component.empty() || component == "." || component == "..") return false;
		if(component.back() == '.' || component.back() == ' ') return false;
		if(component.find_first_of("<>\"|?*") != std::string::npos) return false;
		const std::string deviceName = component.substr(0, component.find('.'));
		if(deviceName == "con" || deviceName == "prn" || deviceName == "aux" || deviceName == "nul") {
			return false;
		}
		if(deviceName.size() == 4
				&& (deviceName.rfind("com", 0) == 0 || deviceName.rfind("lpt", 0) == 0)
				&& deviceName[3] >= '1' && deviceName[3] <= '9') {
			return false;
		}
	}
	constexpr const char* prefix = "models/necola/";
	constexpr const char* suffix = ".mdl";
	if(normalized.rfind(prefix, 0) != 0 || !EndsWith(normalized, suffix)) return false;
	const std::size_t basenameBegin = normalized.find_last_of('/') + 1;
	const std::size_t basenameEnd = normalized.size() - std::strlen(suffix);
	if(basenameBegin >= basenameEnd) return false;
	constexpr std::size_t companionSuffixGrowth = sizeof(".dx90.vtx") - sizeof(".mdl");
	if(normalized.size() > MAX_ADDON_PATH_BYTES - companionSuffixGrowth) return false;
	return true;
}

bool NormalizeRawSha256(const std::string& value, std::string& normalized) {
	if(value.size() != 64) return false;
	normalized = ToLowerAscii(value);
	return std::all_of(normalized.begin(), normalized.end(), [](unsigned char c) {
		return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
	});
}

bool ReadGameFile(const std::string& path, std::size_t maxBytes,
		std::vector<std::uint8_t>& bytes, std::string& error) {
	bytes.clear();
	if(!I::FileSystem) {
		error = "IFileSystem is unavailable";
		return false;
	}
	FileHandle_t file = I::FileSystem->Open(path.c_str(), "rb", "GAME");
	if(!file || file == FILESYSTEM_INVALID_HANDLE) {
		error = "visible GAME file could not be opened";
		return false;
	}
	const unsigned int size = I::FileSystem->Size(file);
	if(size == 0 || static_cast<std::size_t>(size) > maxBytes) {
		I::FileSystem->Close(file);
		error = "visible GAME file size is outside the supported range";
		return false;
	}
	bytes.resize(size);
	const int read = I::FileSystem->Read(bytes.data(), static_cast<int>(size), file);
	const bool ok = read == static_cast<int>(size) && I::FileSystem->IsOk(file);
	I::FileSystem->Close(file);
	if(!ok) {
		bytes.clear();
		error = "visible GAME file could not be read completely";
		return false;
	}
	return true;
}

std::string SourceDescription(const std::string& manifest, std::size_t index) {
	return manifest + "#" + std::to_string(index);
}

bool DeclarationOrder(const Declaration* lhs, const Declaration* rhs) {
	if(lhs->manifest != rhs->manifest) return lhs->manifest < rhs->manifest;
	return lhs->manifestIndex < rhs->manifestIndex;
}

std::string ReplaceMdlExtension(const std::string& mdl, const std::string& replacement) {
	return mdl.substr(0, mdl.size() - 4) + replacement;
}

} // namespace

const char* ViewModelAddonCatalog::TypeLabel(ViewModelAddonType type) {
	switch(type) {
		case ViewModelAddonType::Static: return "静态";
		case ViewModelAddonType::Jiggle: return "飘骨";
		case ViewModelAddonType::Dynamic: return "动态";
		case ViewModelAddonType::Scope: return "瞄准镜";
		default: return "未知";
	}
}

const char* ViewModelAddonCatalog::StatusLabel(ViewModelAddonCatalogStatus status) {
	switch(status) {
		case ViewModelAddonCatalogStatus::Ready: return "目录有效";
		case ViewModelAddonCatalogStatus::ModelUnavailable: return "模型不可见";
		case ViewModelAddonCatalogStatus::HashMismatch: return "哈希不匹配";
		case ViewModelAddonCatalogStatus::TypeConflict: return "类型冲突";
		case ViewModelAddonCatalogStatus::IdConflict: return "ID冲突";
		case ViewModelAddonCatalogStatus::ResourceSetInvalid: return "资源不完整";
		case ViewModelAddonCatalogStatus::ModelInvalid: return "模型结构无效";
		default: return "禁用";
	}
}

const ViewModelAddonCatalogEntry* ViewModelAddonCatalog::FindReadyById(
		const std::string& id) const {
	for(const auto& entry : m_entries) {
		if(entry.id == id && entry.catalogLoadable
				&& entry.status == ViewModelAddonCatalogStatus::Ready) return &entry;
	}
	return nullptr;
}

bool ViewModelAddonCatalog::Refresh(bool forceRehash) {
	m_entries.clear();
	m_issues.clear();
	m_summary = {};
	if(!I::FileSystem) {
		m_issues.push_back("IFileSystem 尚未初始化");
		m_summary.issueCount = m_issues.size();
		return false;
	}

	std::vector<ManifestFile> manifestFiles;
	FileFindHandle_t findHandle = -1;
	const char* fileName = I::FileSystem->FindFirstEx(
		"scripts/necola_addon_*.json", "GAME", &findHandle);
	while(fileName) {
		if(!I::FileSystem->FindIsDirectory(findHandle)) {
			const std::string visibleName = fileName;
			const std::string normalizedName = ToLowerAscii(visibleName);
			if(IsValidManifestFileName(normalizedName)) {
				manifestFiles.push_back({normalizedName, visibleName});
			}
		}
		fileName = I::FileSystem->FindNext(findHandle);
	}
	if(findHandle != -1) I::FileSystem->FindClose(findHandle);
	std::sort(manifestFiles.begin(), manifestFiles.end(), [](const auto& lhs, const auto& rhs) {
		return lhs.normalizedName < rhs.normalizedName;
	});
	manifestFiles.erase(std::unique(manifestFiles.begin(), manifestFiles.end(), [](const auto& lhs, const auto& rhs) {
		return lhs.normalizedName == rhs.normalizedName;
	}), manifestFiles.end());
	if(manifestFiles.size() > MAX_MANIFESTS) {
		m_issues.push_back("挂件清单数量超过 128，超出部分已忽略");
		manifestFiles.resize(MAX_MANIFESTS);
	}
	m_summary.manifestCount = manifestFiles.size();

	std::vector<Declaration> declarations;
	for(const auto& manifestFile : manifestFiles) {
		const std::string virtualPath = "scripts/" + manifestFile.visibleName;
		std::vector<std::uint8_t> bytes;
		std::string readError;
		if(!ReadGameFile(virtualPath, MAX_MANIFEST_BYTES, bytes, readError)) {
			m_issues.push_back(virtualPath + ": " + readError);
			continue;
		}
		try {
			const auto document = nlohmann::json::parse(bytes.begin(), bytes.end());
			if(!document.is_array()) {
				m_issues.push_back(virtualPath + ": 根节点必须是数组");
				continue;
			}
			if(document.size() > MAX_ENTRIES_PER_MANIFEST) {
				m_issues.push_back(virtualPath + ": 条目超过单清单上限 256");
			}
			const std::size_t count = (std::min)(document.size(), MAX_ENTRIES_PER_MANIFEST);
			for(std::size_t index = 0; index < count; ++index) {
				if(declarations.size() >= MAX_TOTAL_DECLARATIONS) {
					m_issues.push_back("挂件声明总数超过 1024，剩余条目已忽略");
					break;
				}
				const auto& item = document[index];
				const std::string source = SourceDescription(virtualPath, index);
				if(!item.is_object() || !item.contains("id") || !item["id"].is_string()
						|| !item.contains("name") || !item["name"].is_string()
						|| !item.contains("mdl") || !item["mdl"].is_string()
						|| !item.contains("type") || !item["type"].is_number_integer()
						|| !item.contains("mdl_sha256") || !item["mdl_sha256"].is_string()) {
					m_issues.push_back(source + ": 缺少必需字段或字段类型错误");
					continue;
				}

				Declaration declaration;
				declaration.id = item["id"].get<std::string>();
				declaration.name = TrimAsciiWhitespace(item["name"].get<std::string>());
				declaration.manifest = virtualPath;
				declaration.manifestIndex = index;
				std::size_t displayCharacters = 0;
				const int typeValue = item["type"].get<int>();
				if(!IsValidAddonId(declaration.id)) {
					m_issues.push_back(source + ": id 必须是规范小写 ASCII 标识");
					continue;
				}
				if(!ValidateDisplayName(declaration.name, displayCharacters)) {
					m_issues.push_back(source + ": name 必须是 1~64 个有效 UTF-8 显示字符");
					continue;
				}
				if(!NormalizeAddonModelPath(item["mdl"].get<std::string>(), declaration.mdl)) {
					m_issues.push_back(source + ": mdl 必须是 models/necola/ 下的安全相对 .mdl 路径");
					continue;
				}
				if(typeValue != 1 && typeValue != 2 && typeValue != 3 && typeValue != 4) {
					m_issues.push_back(source + ": type 只接受 1、2、3 或 4");
					continue;
				}
				declaration.type = static_cast<ViewModelAddonType>(typeValue);
				if(!NormalizeRawSha256(item["mdl_sha256"].get<std::string>(), declaration.hash)) {
					m_issues.push_back(source + ": mdl_sha256 必须是 64 位十六进制");
					continue;
				}
				declarations.push_back(std::move(declaration));
			}
		} catch(const std::exception& e) {
			m_issues.push_back(virtualPath + ": JSON 解析失败: " + e.what());
		}
		if(declarations.size() >= MAX_TOTAL_DECLARATIONS) break;
	}
	m_summary.declarationCount = declarations.size();

	std::unordered_map<std::string, std::set<std::pair<std::string, std::string>>> idTargets;
	for(const auto& declaration : declarations) {
		idTargets[declaration.id].insert({declaration.mdl, declaration.hash});
	}
	std::unordered_set<std::string> conflictingIds;
	for(const auto& [id, targets] : idTargets) {
		if(targets.size() > 1) conflictingIds.insert(id);
	}

	std::map<std::string, std::vector<const Declaration*>> groups;
	for(const auto& declaration : declarations) groups[declaration.mdl].push_back(&declaration);
	for(auto& [mdl, group] : groups) {
		std::sort(group.begin(), group.end(), DeclarationOrder);
		const Declaration* fallback = group.front();
		ViewModelAddonCatalogEntry entry;
		entry.id = fallback->id;
		entry.name = fallback->name;
		entry.mdl = mdl;
		entry.mdlSha256 = fallback->hash;
		entry.sourceManifest = fallback->manifest;
		entry.type = fallback->type;
		for(const auto* declaration : group) {
			entry.sources.push_back(SourceDescription(declaration->manifest, declaration->manifestIndex));
		}

		const unsigned int visibleSize = I::FileSystem->Size(mdl.c_str(), "GAME");
		const long visibleTime = I::FileSystem->GetFileTime(mdl.c_str(), "GAME");
		char fullPath[1024] = {};
		const char* resolved = I::FileSystem->RelativePathToFullPath(
			mdl.c_str(), "GAME", fullPath, static_cast<int>(sizeof(fullPath)));
		const std::string resolvedSource = resolved && resolved[0] ? ToLowerAscii(resolved) : mdl;

		CachedModelInspection inspection;
		bool inspectionReady = false;
		auto cached = m_modelInspectionCache.find(mdl);
		if(!forceRehash && cached != m_modelInspectionCache.end()
				&& cached->second.resolvedSource == resolvedSource
				&& cached->second.size == visibleSize && cached->second.fileTime == visibleTime) {
			inspection = cached->second;
			inspectionReady = true;
		}
		if(!inspectionReady) {
			std::vector<std::uint8_t> mdlBytes;
			std::string readError;
			if(!ReadGameFile(mdl, ViewModelAddonModelValidator::MAX_MDL_BYTES, mdlBytes, readError)) {
				entry.status = ViewModelAddonCatalogStatus::ModelUnavailable;
				entry.detail = readError;
				m_entries.push_back(std::move(entry));
				continue;
			}
			ModelIdentity::Sha256Hasher hasher;
			if(!hasher.IsValid() || !hasher.Update(mdlBytes.data(), mdlBytes.size())
					|| !hasher.Finish(inspection.sha256)) {
				entry.status = ViewModelAddonCatalogStatus::ModelUnavailable;
				entry.detail = "SHA-256 计算失败";
				m_entries.push_back(std::move(entry));
				continue;
			}
			inspection.resolvedSource = resolvedSource;
			inspection.size = mdlBytes.size();
			inspection.fileTime = visibleTime;
			inspection.staticValidation = F::ViewModelAddonValidator.Validate(
				mdlBytes, ViewModelAddonType::Static);
			inspection.jiggleValidation = F::ViewModelAddonValidator.Validate(
				mdlBytes, ViewModelAddonType::Jiggle);
			inspection.dynamicValidation = F::ViewModelAddonValidator.Validate(
				mdlBytes, ViewModelAddonType::Dynamic);
			inspection.scopeValidation = F::ViewModelAddonValidator.Validate(
				mdlBytes, ViewModelAddonType::Scope);
			m_modelInspectionCache[mdl] = inspection;
		}

		std::vector<const Declaration*> matching;
		std::size_t shadowedCount = 0;
		std::size_t idConflictCount = 0;
		for(const auto* declaration : group) {
			if(declaration->hash != inspection.sha256) {
				++shadowedCount;
				continue;
			}
			if(conflictingIds.count(declaration->id) != 0) {
				++idConflictCount;
				continue;
			}
			matching.push_back(declaration);
		}
		if(matching.empty()) {
			entry.mdlSha256 = inspection.sha256;
			if(idConflictCount > 0) {
				entry.status = ViewModelAddonCatalogStatus::IdConflict;
				entry.detail = "匹配可见 MDL 的声明使用了指向多个资源的冲突 ID";
			} else {
				entry.status = ViewModelAddonCatalogStatus::HashMismatch;
				entry.detail = "没有清单的 mdl_sha256 与 Source 当前可见 MDL 一致";
			}
			m_entries.push_back(std::move(entry));
			continue;
		}

		std::set<ViewModelAddonType> types;
		for(const auto* declaration : matching) types.insert(declaration->type);
		const Declaration* primary = matching.front();
		entry.id = primary->id;
		entry.name = primary->name;
		entry.type = primary->type;
		entry.mdlSha256 = inspection.sha256;
		entry.sourceManifest = primary->manifest;
		if(types.size() != 1) {
			entry.status = ViewModelAddonCatalogStatus::TypeConflict;
			entry.detail = "多个可信清单对同一可见 MDL 声明了不同 type";
			m_entries.push_back(std::move(entry));
			continue;
		}

		std::unordered_set<std::string> seenAliases;
		for(const auto* declaration : matching) {
			if(declaration != primary && declaration->name != primary->name
					&& seenAliases.insert(declaration->name).second) {
				entry.aliases.push_back(declaration->name);
			}
		}
		const std::string vvd = ReplaceMdlExtension(mdl, ".vvd");
		const std::string vtx = ReplaceMdlExtension(mdl, ".dx90.vtx");
		const std::string phy = ReplaceMdlExtension(mdl, ".phy");
		if(!I::FileSystem->FileExists(vvd.c_str(), "GAME")
				|| !I::FileSystem->FileExists(vtx.c_str(), "GAME")) {
			entry.status = ViewModelAddonCatalogStatus::ResourceSetInvalid;
			entry.detail = "缺少同路径 .vvd 或 .dx90.vtx";
			m_entries.push_back(std::move(entry));
			continue;
		}
		if(I::FileSystem->FileExists(phy.c_str(), "GAME")) {
			entry.status = ViewModelAddonCatalogStatus::ResourceSetInvalid;
			entry.detail = "挂件标准禁止提供 .phy";
			m_entries.push_back(std::move(entry));
			continue;
		}

		switch(entry.type) {
			case ViewModelAddonType::Static:
				entry.validation = inspection.staticValidation;
				break;
			case ViewModelAddonType::Jiggle:
				entry.validation = inspection.jiggleValidation;
				break;
			case ViewModelAddonType::Dynamic:
				entry.validation = inspection.dynamicValidation;
				break;
			case ViewModelAddonType::Scope:
				entry.validation = inspection.scopeValidation;
				break;
			default:
				entry.validation.error = "unsupported addon type";
				break;
		}
		if(!entry.validation.valid) {
			entry.status = ViewModelAddonCatalogStatus::ModelInvalid;
			entry.detail = entry.validation.error;
			m_entries.push_back(std::move(entry));
			continue;
		}
		entry.status = ViewModelAddonCatalogStatus::Ready;
		entry.catalogLoadable = true;
		entry.detail = shadowedCount > 0
			? std::to_string(shadowedCount) + " 条声明被当前 Source 搜索路径遮蔽"
			: "清单、资源集与 MDL 结构验证通过";
		if(entry.type == ViewModelAddonType::Jiggle) {
			entry.detail += "；type 2 运行时仍以本次会话的动态实体桥可用性为准";
		} else if(entry.type == ViewModelAddonType::Dynamic) {
			entry.detail += "；type 3 运行时播放循环 idle sequence";
		} else if(ViewModelAddonIsScope(entry.type)) {
			entry.detail += "；type 4 运行时使用循环 idle/idle_ads 和 ncl_addon_ads";
		}
		m_entries.push_back(std::move(entry));
	}

	std::sort(m_entries.begin(), m_entries.end(), [](const auto& lhs, const auto& rhs) {
		if(lhs.catalogLoadable != rhs.catalogLoadable) return lhs.catalogLoadable > rhs.catalogLoadable;
		if(lhs.name != rhs.name) return lhs.name < rhs.name;
		return lhs.mdl < rhs.mdl;
	});
	for(const auto& entry : m_entries) {
		if(entry.catalogLoadable) ++m_summary.readyCount;
		else ++m_summary.disabledCount;
	}
	m_summary.issueCount = m_issues.size();
	if(G::Vars.viewModelAddonLog) {
		spdlog::info("[ViewModelAddonCatalog] Refreshed {} manifests / {} declarations: {} ready, {} disabled, {} issues.",
			m_summary.manifestCount, m_summary.declarationCount, m_summary.readyCount,
			m_summary.disabledCount, m_summary.issueCount);
		for(const auto& issue : m_issues)
			spdlog::warn("[ViewModelAddonCatalog] {}", issue);
	}
	return m_summary.issueCount == 0;
}
