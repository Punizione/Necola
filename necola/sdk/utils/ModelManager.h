#pragma once

#include <unordered_map>
#include <string>

struct model_t;

class CModelManager {
public:
	// sourceModelIndex → (poly → nclModel_t*)
	std::unordered_map<int, std::unordered_map<int, const model_t*>> modelStore;

	void RegisterModel(int sourceIndex, int poly, const model_t* nclModel) {
		if (!nclModel) return;
		modelStore[sourceIndex][poly] = nclModel;
	}

	const model_t* GetReplacementModel(int sourceIndex, int poly) const {
		auto itSrc = modelStore.find(sourceIndex);
		if (itSrc != modelStore.end()) {
			auto itPoly = itSrc->second.find(poly);
			if (itPoly != itSrc->second.end())
				return itPoly->second;
		}
		return nullptr;
	}

	void Clear() {
		modelStore.clear();
	}

	// Iterate all (sourceIndex, poly, model_t*) entries for unloading
	template <typename F>
	void ForEachEntry(F&& fn) const {
		for (const auto& [srcIdx, polyMap] : modelStore) {
			for (const auto& [poly, model] : polyMap) {
				if (poly > 0 && model) {
					fn(srcIdx, poly, model);
				}
			}
		}
	}
};

namespace G { inline CModelManager ModelMgr; }
