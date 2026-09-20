#pragma once

#include <string>
#include <vector>

enum class CachedMdlKind {
	NativeIdst,
	DelegatedExternal,
	Unsupported
};

struct GeneratedMdlCandidate {
	std::string path;
	CachedMdlKind kind;
	bool anchor;
};

struct ModPolyVariantCandidate {
	int weaponId;
	int poly;
	std::vector<GeneratedMdlCandidate> models;
};
