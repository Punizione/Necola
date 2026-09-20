#pragma once

#include "ModPolyModelCandidate.h"
#include "../../../sdk/SDK.h"

#include <mutex>
#include <unordered_map>
#include <unordered_set>

class MdlRuntimeBridge {
public:
	static constexpr bool Enabled = false;

	bool Initialize();
	void RegisterCandidates(const std::vector<ModPolyVariantCandidate>& candidates,
		const std::string& cacheRoot);
	void ResetLevelAvailability();
	void RecordHeaderResult(const char* path, MDLHandle_t handle, bool valid);
	bool TryGetHeaderResult(const std::string& path, MDLHandle_t* handle, bool* valid) const;
	void SetHeaderObserverReady(bool ready);
	bool IsHeaderObserverReady() const;

private:
	static FileHandle_t __fastcall OpenDetour(void* ecx, void* edx,
		const char* filename, const char* options, const char* pathID);
	static unsigned int __fastcall SizeHandleDetour(void* ecx, void* edx, FileHandle_t handle);
	static void __fastcall CloseDetour(void* ecx, void* edx, FileHandle_t handle);
	void TrackLooseHandle(FileHandle_t handle, const char* path);
	bool TryGetSourceSizeOverride(FileHandle_t handle, unsigned int& sourceSize);
	void ForgetLooseHandle(FileHandle_t handle);

	struct TrackedFileHandle {
		std::string candidateKey;
		unsigned int sourceSize;
	};

	struct HeaderReadResult {
		MDLHandle_t handle;
		bool validIdst;
	};

	bool m_ready = false;
	bool m_initializationAttempted = false;
	bool m_headerObserverReady = false;
	std::unordered_map<std::string, CachedMdlKind> m_candidateKinds;
	std::unordered_map<std::string, unsigned int> m_sourceFileSizes;
	std::unordered_map<FileHandle_t, TrackedFileHandle> m_trackedHandles;
	std::unordered_map<std::string, HeaderReadResult> m_headerResults;
	std::unordered_set<std::string> m_successfulHeaderCandidates;
	mutable std::mutex m_availabilityMutex;
};

namespace F { inline MdlRuntimeBridge MdlRuntime; }
