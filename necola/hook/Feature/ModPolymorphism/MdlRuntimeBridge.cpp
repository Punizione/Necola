#include "MdlRuntimeBridge.h"

#include "../../../sdk/SDK.h"
#include "../../../sdk/utils/Hook.h"
#include "../../../sdk/utils/ModelIdentity.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace {

std::string NormalizeLowerPath(std::string path) {
	std::replace(path.begin(), path.end(), '\\', '/');
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return path;
}

constexpr DWORD RuntimeModuleTimestamp = 0x6AAA5E4C;
constexpr DWORD RuntimeModuleImageSize = 0x4CA000;
constexpr uintptr_t VFileSystemSubobjectInstallerRva = 0x3C30;
constexpr uintptr_t ReadFileHookRva = 0x2A50;
constexpr uintptr_t OpenHookRva = 0x25F0;
constexpr uintptr_t SizeHandleHookRva = 0x2D20;
constexpr uintptr_t CloseHookRva = 0x2470;
constexpr const char* RuntimeModuleSha256 =
	"e4422f3f48a5519bcfdbcb55b1e002270fd814a60be8332a7d5b14ae0774eb33";

using OpenFn = FileHandle_t(__fastcall*)(void*, void*, const char*, const char*, const char*);
using SizeHandleFn = unsigned int(__fastcall*)(void*, void*, FileHandle_t);
using CloseFn = void(__fastcall*)(void*, void*, FileHandle_t);
Hook::CFunction OpenHook;
Hook::CFunction SizeHandleHook;
Hook::CFunction CloseHook;

bool ReadSourceFileSize(const std::string& cacheRoot, const std::string& key,
		unsigned int& sourceSize) {
	if(cacheRoot.empty()) return false;
	const std::filesystem::path relative(key);
	if(relative.empty() || relative.has_root_name() || relative.has_root_directory()) return false;
	for(const auto& component : relative) {
		if(component == "." || component == "..") return false;
	}
	const std::filesystem::path file = std::filesystem::path(cacheRoot) / relative;
	std::error_code error;
	if(!std::filesystem::is_regular_file(file, error) || error) return false;
	const auto size = std::filesystem::file_size(file, error);
	if(error || size == 0 || size > (std::numeric_limits<unsigned int>::max)()
			|| size > static_cast<std::uintmax_t>((std::numeric_limits<int>::max)() - 1)) return false;
	sourceSize = static_cast<unsigned int>(size);
	return true;
}

bool HashFile(const std::string& path, std::string& digest) {
	digest.clear();
	std::ifstream stream(path, std::ios::binary);
	if(!stream.is_open()) return false;

	ModelIdentity::Sha256Hasher hasher;
	if(!hasher.IsValid()) return false;
	std::vector<char> buffer(64 * 1024);
	while(stream.good()) {
		stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
		const std::streamsize count = stream.gcount();
		if(count > 0 && !hasher.Update(buffer.data(), static_cast<size_t>(count))) return false;
	}
	if(!stream.eof()) return false;
	return hasher.Finish(digest);
}

bool IsExecutableAddressInModule(HMODULE module, uintptr_t address) {
	MEMORY_BASIC_INFORMATION memory = {};
	if(!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory))
			|| memory.State != MEM_COMMIT || memory.AllocationBase != module
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
		return false;
	}
	const DWORD protection = memory.Protect & 0xFF;
	return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ
		|| protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
}

bool IsReadableSpan(const void* address, size_t size) {
	if(!address || size == 0) return false;
	MEMORY_BASIC_INFORMATION memory = {};
	if(!VirtualQuery(address, &memory, sizeof(memory)) || memory.State != MEM_COMMIT
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
	const DWORD protection = memory.Protect & 0xFF;
	if(protection != PAGE_READONLY && protection != PAGE_READWRITE
			&& protection != PAGE_WRITECOPY && protection != PAGE_EXECUTE_READ
			&& protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY) {
		return false;
	}
	const uintptr_t begin = reinterpret_cast<uintptr_t>(address);
	const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(memory.BaseAddress)
		+ memory.RegionSize;
	return begin <= regionEnd && size <= regionEnd - begin;
}

bool ValidateProxyModule(HMODULE proxy) {
	if(!proxy) return false;
	const uintptr_t base = reinterpret_cast<uintptr_t>(proxy);
	const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	if(dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0
			|| static_cast<uintptr_t>(dos->e_lfanew) > 0x1000) return false;
	const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
		base + static_cast<uintptr_t>(dos->e_lfanew));
	if(nt->Signature != IMAGE_NT_SIGNATURE
			|| nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC
			|| nt->FileHeader.TimeDateStamp != RuntimeModuleTimestamp
			|| nt->OptionalHeader.SizeOfImage != RuntimeModuleImageSize) {
		return false;
	}

	const uintptr_t installer = base + VFileSystemSubobjectInstallerRva;
	const uintptr_t readFileHook = base + ReadFileHookRva;
	const uintptr_t openHook = base + OpenHookRva;
	const uintptr_t sizeHandleHook = base + SizeHandleHookRva;
	const uintptr_t closeHook = base + CloseHookRva;
	if(!IsExecutableAddressInModule(proxy, installer)
			|| !IsExecutableAddressInModule(proxy, readFileHook)
			|| !IsExecutableAddressInModule(proxy, openHook)
			|| !IsExecutableAddressInModule(proxy, sizeHandleHook)
			|| !IsExecutableAddressInModule(proxy, closeHook)) return false;
	static constexpr std::array<unsigned char, 6> InstallerPrefix = {
		0x55, 0x8B, 0xEC, 0x6A, 0xFE, 0x68
	};
	static constexpr std::array<unsigned char, 6> ReadFileHookPrefix = {
		0x55, 0x8B, 0xEC, 0x6A, 0xFE, 0x68
	};
	static constexpr std::array<unsigned char, 6> OpenHookPrefix = {
		0x55, 0x8B, 0xEC, 0x6A, 0xFE, 0x68
	};
	static constexpr std::array<unsigned char, 8> SizeHandleHookPrefix = {
		0x53, 0x55, 0x56, 0x8B, 0xD9, 0x8B, 0xEA, 0x57
	};
	static constexpr std::array<unsigned char, 6> CloseHookPrefix = {
		0x81, 0xEC, 0x20, 0x01, 0x00, 0x00
	};
	if(!IsReadableSpan(reinterpret_cast<const void*>(installer), InstallerPrefix.size())
			|| !IsReadableSpan(reinterpret_cast<const void*>(readFileHook), ReadFileHookPrefix.size())
			|| !IsReadableSpan(reinterpret_cast<const void*>(openHook), OpenHookPrefix.size())
			|| !IsReadableSpan(reinterpret_cast<const void*>(sizeHandleHook), SizeHandleHookPrefix.size())
			|| !IsReadableSpan(reinterpret_cast<const void*>(closeHook), CloseHookPrefix.size())
			|| !std::equal(InstallerPrefix.begin(), InstallerPrefix.end(),
			reinterpret_cast<const unsigned char*>(installer))
			|| !std::equal(ReadFileHookPrefix.begin(), ReadFileHookPrefix.end(),
				reinterpret_cast<const unsigned char*>(readFileHook))
			|| !std::equal(OpenHookPrefix.begin(), OpenHookPrefix.end(),
				reinterpret_cast<const unsigned char*>(openHook))
			|| !std::equal(SizeHandleHookPrefix.begin(), SizeHandleHookPrefix.end(),
				reinterpret_cast<const unsigned char*>(sizeHandleHook))
			|| !std::equal(CloseHookPrefix.begin(), CloseHookPrefix.end(),
				reinterpret_cast<const unsigned char*>(closeHook))) {
		return false;
	}

	char modulePath[MAX_PATH] = {};
	const DWORD pathLength = GetModuleFileNameA(proxy, modulePath, MAX_PATH);
	if(pathLength == 0 || pathLength >= MAX_PATH) return false;
	std::string digest;
	return HashFile(modulePath, digest) && digest == RuntimeModuleSha256;
}

} // namespace

void MdlRuntimeBridge::RegisterCandidates(
		const std::vector<ModPolyVariantCandidate>& candidates, const std::string& cacheRoot) {
	if(!Enabled) return;
	std::unordered_map<std::string, CachedMdlKind> kinds;
	std::unordered_map<std::string, unsigned int> sourceSizes;
	for(const auto& variant : candidates) {
		for(const auto& model : variant.models) {
			if(model.path.empty()) continue;
			const std::string key = NormalizeLowerPath(model.path);
			if(!kinds.emplace(key, model.kind).second) continue;
			unsigned int sourceSize = 0;
			if(model.kind == CachedMdlKind::DelegatedExternal
					&& ReadSourceFileSize(cacheRoot, key, sourceSize)) {
				sourceSizes.emplace(key, sourceSize);
			}
		}
	}
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	m_candidateKinds.swap(kinds);
	m_sourceFileSizes.swap(sourceSizes);
	m_trackedHandles.clear();
	m_headerResults.clear();
	m_successfulHeaderCandidates.clear();
}

FileHandle_t __fastcall MdlRuntimeBridge::OpenDetour(void* ecx, void* edx,
		const char* filename, const char* options, const char* pathID) {
	const FileHandle_t handle = OpenHook.Original<OpenFn>()(ecx, edx, filename, options, pathID);
	F::MdlRuntime.TrackLooseHandle(handle, filename);
	return handle;
}

unsigned int __fastcall MdlRuntimeBridge::SizeHandleDetour(
		void* ecx, void* edx, FileHandle_t handle) {
	unsigned int sourceSize = 0;
	if(F::MdlRuntime.TryGetSourceSizeOverride(handle, sourceSize)) return sourceSize;
	return SizeHandleHook.Original<SizeHandleFn>()(ecx, edx, handle);
}

void __fastcall MdlRuntimeBridge::CloseDetour(void* ecx, void* edx, FileHandle_t handle) {
	F::MdlRuntime.ForgetLooseHandle(handle);
	CloseHook.Original<CloseFn>()(ecx, edx, handle);
}

void MdlRuntimeBridge::TrackLooseHandle(FileHandle_t handle, const char* path) {
	if(handle == FILESYSTEM_INVALID_HANDLE) return;
	const std::string key = path && *path ? NormalizeLowerPath(path) : std::string{};
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	m_trackedHandles.erase(handle);
	if(!m_ready) return;
	const auto kind = m_candidateKinds.find(key);
	if(kind == m_candidateKinds.end() || kind->second != CachedMdlKind::DelegatedExternal)
		return;
	const auto size = m_sourceFileSizes.find(key);
	if(size == m_sourceFileSizes.end()) return;
	m_trackedHandles.emplace(handle, TrackedFileHandle{key, size->second});
}

bool MdlRuntimeBridge::TryGetSourceSizeOverride(FileHandle_t handle, unsigned int& sourceSize) {
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	if(!m_ready) return false;
	const auto tracked = m_trackedHandles.find(handle);
	if(tracked == m_trackedHandles.end()) return false;
	if(m_successfulHeaderCandidates.find(tracked->second.candidateKey)
			!= m_successfulHeaderCandidates.end()) return false;
	sourceSize = tracked->second.sourceSize;
	return true;
}

void MdlRuntimeBridge::ForgetLooseHandle(FileHandle_t handle) {
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	m_trackedHandles.erase(handle);
}

void MdlRuntimeBridge::ResetLevelAvailability() {
	if(!Enabled) return;
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	m_trackedHandles.clear();
	m_headerResults.clear();
	m_successfulHeaderCandidates.clear();
}

void MdlRuntimeBridge::RecordHeaderResult(const char* path, MDLHandle_t handle, bool valid) {
	if(!Enabled) return;
	if(!path || !*path) return;
	const std::string key = NormalizeLowerPath(path);
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	if(m_candidateKinds.find(key) == m_candidateKinds.end()) return;
	m_headerResults.insert_or_assign(key, HeaderReadResult{handle, valid});
	if(valid) m_successfulHeaderCandidates.insert(key);
}

bool MdlRuntimeBridge::TryGetHeaderResult(
		const std::string& path, MDLHandle_t* handle, bool* valid) const {
	if(!Enabled) return false;
	const std::string key = NormalizeLowerPath(path);
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	const auto result = m_headerResults.find(key);
	if(result == m_headerResults.end()) return false;
	if(handle) *handle = result->second.handle;
	if(valid) *valid = result->second.validIdst;
	return true;
}

void MdlRuntimeBridge::SetHeaderObserverReady(bool ready) {
	if(!Enabled) return;
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	m_headerObserverReady = ready;
}

bool MdlRuntimeBridge::IsHeaderObserverReady() const {
	if(!Enabled) return false;
	std::lock_guard<std::mutex> lock(m_availabilityMutex);
	return m_headerObserverReady;
}

bool MdlRuntimeBridge::Initialize() {
	if(!Enabled) return false;
	{
		std::lock_guard<std::mutex> lock(m_availabilityMutex);
		if(m_initializationAttempted) return m_ready;
		m_initializationAttempted = true;
	}
	if(!I::FileSystem) {
		return false;
	}

	static_assert(sizeof(void*) == 4, "MDL runtime bridge is retail x86 only");
	auto baseFileSystem = static_cast<IBaseFileSystem*>(I::FileSystem);
	if(!IsReadableSpan(baseFileSystem, sizeof(void*))) {
		return false;
	}
	auto vtable = *reinterpret_cast<void***>(baseFileSystem);
	if(!IsReadableSpan(vtable, 15 * sizeof(void*))) {
		return false;
	}

	const HMODULE proxy = GetModuleHandleA("vstdlib.dll");
	if(!ValidateProxyModule(proxy)) {
		return false;
	}
	const uintptr_t proxyBase = reinterpret_cast<uintptr_t>(proxy);
	void* const expectedHook = reinterpret_cast<void*>(proxyBase + ReadFileHookRva);
	void* currentHook = vtable[14];

	if(currentHook != expectedHook) {
		using InstallVFileSystemSubobjectFn = void(__cdecl*)(void*, const char*);
		const auto install = reinterpret_cast<InstallVFileSystemSubobjectFn>(
			proxyBase + VFileSystemSubobjectInstallerRva);
		install(I::FileSystem, "VFileSystem018");
		vtable = *reinterpret_cast<void***>(baseFileSystem);
		currentHook = IsReadableSpan(vtable, 15 * sizeof(void*)) ? vtable[14] : nullptr;
	}
	if(currentHook != expectedHook) {
		return false;
	}
	struct HandleHookInstall {
		Hook::CFunction* hook;
		uintptr_t rva;
		void* detour;
	};
	const std::array<HandleHookInstall, 3> handleHooks = {{
		{&OpenHook, OpenHookRva, reinterpret_cast<void*>(&OpenDetour)},
		{&SizeHandleHook, SizeHandleHookRva, reinterpret_cast<void*>(&SizeHandleDetour)},
		{&CloseHook, CloseHookRva, reinterpret_cast<void*>(&CloseDetour)}
	}};
	size_t created = 0;
	const auto removeCreatedHooks = [&]() {
		while(created > 0) {
			const auto& entry = handleHooks[--created];
			MH_RemoveHook(reinterpret_cast<void*>(proxyBase + entry.rva));
		}
	};
	for(const auto& entry : handleHooks) {
		if(!entry.hook->Init(reinterpret_cast<void*>(proxyBase + entry.rva), entry.detour)) {
			removeCreatedHooks();
			return false;
		}
		++created;
	}
	size_t enabled = 0;
	for(const auto& entry : handleHooks) {
		const MH_STATUS status = MH_EnableHook(reinterpret_cast<void*>(proxyBase + entry.rva));
		if(status != MH_OK && status != MH_ERROR_ENABLED) {
			while(enabled > 0) {
				const auto& enabledEntry = handleHooks[--enabled];
				MH_DisableHook(reinterpret_cast<void*>(proxyBase + enabledEntry.rva));
			}
			return false;
		}
		++enabled;
	}
	{
		std::lock_guard<std::mutex> lock(m_availabilityMutex);
		m_ready = true;
	}
	return true;
}
