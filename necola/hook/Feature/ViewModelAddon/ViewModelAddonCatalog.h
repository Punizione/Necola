#pragma once

#include "ViewModelAddonModelValidator.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class ViewModelAddonCatalogStatus {
	Ready,
	ModelUnavailable,
	HashMismatch,
	TypeConflict,
	IdConflict,
	ResourceSetInvalid,
	ModelInvalid
};

struct ViewModelAddonCatalogEntry {
	std::string id;
	std::string name;
	std::string mdl;
	std::string mdlSha256;
	std::string sourceManifest;
	std::vector<std::string> aliases;
	std::vector<std::string> sources;
	ViewModelAddonType type = ViewModelAddonType::Static;
	ViewModelAddonCatalogStatus status = ViewModelAddonCatalogStatus::ModelUnavailable;
	ViewModelAddonModelValidation validation;
	std::string detail;
	bool catalogLoadable = false;
};

struct ViewModelAddonCatalogSummary {
	std::size_t manifestCount = 0;
	std::size_t declarationCount = 0;
	std::size_t readyCount = 0;
	std::size_t disabledCount = 0;
	std::size_t issueCount = 0;
};

class ViewModelAddonCatalog {
public:
	// Refresh is never called from a frame hook. forceRehash bypasses the session
	// fingerprint cache and is used by the explicit menu refresh action.
	bool Refresh(bool forceRehash = false);

	const std::vector<ViewModelAddonCatalogEntry>& Entries() const { return m_entries; }
	const std::vector<std::string>& Issues() const { return m_issues; }
	const ViewModelAddonCatalogSummary& Summary() const { return m_summary; }
	const ViewModelAddonCatalogEntry* FindReadyById(const std::string& id) const;

	static const char* TypeLabel(ViewModelAddonType type);
	static const char* StatusLabel(ViewModelAddonCatalogStatus status);

private:
	struct CachedModelInspection {
		std::string resolvedSource;
		std::uint64_t size = 0;
		long fileTime = 0;
		std::string sha256;
		ViewModelAddonModelValidation staticValidation;
		ViewModelAddonModelValidation jiggleValidation;
		ViewModelAddonModelValidation dynamicValidation;
		ViewModelAddonModelValidation scopeValidation;
	};

	std::vector<ViewModelAddonCatalogEntry> m_entries;
	std::vector<std::string> m_issues;
	ViewModelAddonCatalogSummary m_summary;
	std::unordered_map<std::string, CachedModelInspection> m_modelInspectionCache;
};

namespace F { inline ViewModelAddonCatalog ViewModelAddonCatalogMgr; }
