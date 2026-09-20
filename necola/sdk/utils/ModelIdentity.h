#pragma once

#include <Windows.h>
#include <bcrypt.h>
#include <cstddef>
#include <string>
#include <vector>

namespace ModelIdentity {

class Sha256Hasher {
public:
	Sha256Hasher();
	~Sha256Hasher();

	Sha256Hasher(const Sha256Hasher&) = delete;
	Sha256Hasher& operator=(const Sha256Hasher&) = delete;

	bool IsValid() const;
	bool Update(const void* data, size_t size);
	bool Finish(std::string& digestHex);

private:
	BCRYPT_HASH_HANDLE m_hash = nullptr;
	std::vector<unsigned char> m_hashObject;
	bool m_finished = false;
};

// Domain-separated stable identity for a ViewModel source path and its original
// (pre-rename) MDL contents. mdlSha256Hex must be the 64-character raw hex digest.
bool BuildViewModelAssetId(const std::string& normalizedOriginalModelPath,
	const std::string& mdlSha256Hex, std::string& assetId);

bool IsSha256Value(const std::string& value);

} // namespace ModelIdentity
