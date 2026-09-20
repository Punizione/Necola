#include "./utils/ModelIdentity.h"

#include <algorithm>
#include <cctype>
#include <limits>

#pragma comment(lib, "bcrypt.lib")

namespace {

struct Sha256Provider {
	BCRYPT_ALG_HANDLE handle = nullptr;
	ULONG objectLength = 0;
	bool valid = false;

	Sha256Provider() {
		if(!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
			return;
		}
		ULONG resultLength = 0;
		if(!BCRYPT_SUCCESS(BCryptGetProperty(handle, BCRYPT_OBJECT_LENGTH,
				reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength), &resultLength, 0))
				|| resultLength != sizeof(objectLength) || objectLength == 0) {
			BCryptCloseAlgorithmProvider(handle, 0);
			handle = nullptr;
			return;
		}
		valid = true;
	}

	~Sha256Provider() {
		if(handle) BCryptCloseAlgorithmProvider(handle, 0);
	}
};

Sha256Provider& GetSha256Provider() {
	static Sha256Provider provider;
	return provider;
}

std::string HexEncode(const unsigned char* bytes, size_t size) {
	static constexpr char digits[] = "0123456789abcdef";
	std::string result(size * 2, '0');
	for(size_t i = 0; i < size; ++i) {
		result[i * 2] = digits[bytes[i] >> 4];
		result[i * 2 + 1] = digits[bytes[i] & 0x0f];
	}
	return result;
}

bool IsRawSha256Hex(const std::string& value) {
	return value.size() == 64 && std::all_of(value.begin(), value.end(), [](unsigned char c) {
		return std::isxdigit(c) != 0;
	});
}

unsigned char HexNibble(char c) {
	if(c >= '0' && c <= '9') return static_cast<unsigned char>(c - '0');
	if(c >= 'a' && c <= 'f') return static_cast<unsigned char>(c - 'a' + 10);
	return static_cast<unsigned char>(c - 'A' + 10);
}

bool DecodeSha256Hex(const std::string& value, unsigned char (&digest)[32]) {
	if(!IsRawSha256Hex(value)) return false;
	for(size_t i = 0; i < sizeof(digest); ++i) {
		digest[i] = static_cast<unsigned char>((HexNibble(value[i * 2]) << 4)
			| HexNibble(value[i * 2 + 1]));
	}
	return true;
}

} // namespace

namespace ModelIdentity {

Sha256Hasher::Sha256Hasher() {
	auto& provider = GetSha256Provider();
	if(!provider.valid) return;
	m_hashObject.resize(provider.objectLength);
	if(!BCRYPT_SUCCESS(BCryptCreateHash(provider.handle, &m_hash,
			m_hashObject.data(), static_cast<ULONG>(m_hashObject.size()), nullptr, 0, 0))) {
		m_hash = nullptr;
		m_hashObject.clear();
	}
}

Sha256Hasher::~Sha256Hasher() {
	if(m_hash) BCryptDestroyHash(m_hash);
}

bool Sha256Hasher::IsValid() const {
	return m_hash != nullptr && !m_finished;
}

bool Sha256Hasher::Update(const void* data, size_t size) {
	if(!IsValid() || (size > 0 && data == nullptr)) return false;
	const auto* cursor = static_cast<const unsigned char*>(data);
	while(size > 0) {
		const size_t maxChunk = static_cast<size_t>((std::numeric_limits<ULONG>::max)());
		const ULONG chunk = static_cast<ULONG>((std::min)(size, maxChunk));
		if(!BCRYPT_SUCCESS(BCryptHashData(m_hash, const_cast<PUCHAR>(cursor), chunk, 0))) {
			return false;
		}
		cursor += chunk;
		size -= chunk;
	}
	return true;
}

bool Sha256Hasher::Finish(std::string& digestHex) {
	if(!IsValid()) return false;
	unsigned char digest[32] = {};
	if(!BCRYPT_SUCCESS(BCryptFinishHash(m_hash, digest, sizeof(digest), 0))) return false;
	m_finished = true;
	digestHex = HexEncode(digest, sizeof(digest));
	return true;
}

bool BuildViewModelAssetId(const std::string& normalizedOriginalModelPath,
		const std::string& mdlSha256Hex, std::string& assetId) {
	unsigned char mdlDigest[32] = {};
	if(normalizedOriginalModelPath.empty() || !DecodeSha256Hex(mdlSha256Hex, mdlDigest)) return false;

	static constexpr char domain[] = "ncl-viewmodel-v1";
	static constexpr unsigned char separator = 0;
	Sha256Hasher hasher;
	std::string digest;
	if(!hasher.IsValid()
			|| !hasher.Update(domain, sizeof(domain) - 1)
			|| !hasher.Update(&separator, sizeof(separator))
			|| !hasher.Update(normalizedOriginalModelPath.data(), normalizedOriginalModelPath.size())
			|| !hasher.Update(&separator, sizeof(separator))
			|| !hasher.Update(mdlDigest, sizeof(mdlDigest))
			|| !hasher.Finish(digest)) {
		return false;
	}
	assetId = "sha256:" + digest;
	return true;
}

bool IsSha256Value(const std::string& value) {
	return value.rfind("sha256:", 0) == 0 && IsRawSha256Hex(value.substr(7));
}

} // namespace ModelIdentity
