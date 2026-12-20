#pragma once
#include "project_archive.h"
#include <bcrypt.h>
#include <wincrypt.h>
namespace studio::recent {
// One fresh Windows-protected content key per immutable file. The first
// authenticated record carries dimensions, the second the thumbnail. Nonces
// are implicit sequential record numbers under that single-use key.
class RecordKey {
    BCRYPT_ALG_HANDLE provider{};
    BCRYPT_KEY_HANDLE key{};
    ULONGLONG sequence{};
    struct Secret {
        BYTE bytes[32]{};
        ~Secret() { SecureZeroMemory(bytes, sizeof(bytes)); }
    };
    struct Blob : DATA_BLOB {
        Blob() : DATA_BLOB{} {}
        ~Blob() {
            if (pbData) {
                SecureZeroMemory(pbData, cbData);
                LocalFree(pbData);
            }
        }
    };

  public:
    RecordKey() = default;
    RecordKey(const RecordKey &) = delete;
    ~RecordKey() {
        if (key)
            BCryptDestroyKey(key);
        if (provider)
            BCryptCloseAlgorithmProvider(provider, 0);
    }
    explicit operator bool() const { return key != nullptr; }
    void Begin(FILE *f, bool read) {
        using archive::Check;
        constexpr DWORD version = 0x3248534e; // NSH2, outside legacy DPAPI block lengths
        Secret raw;
        Blob output;
        if (read) {
            DWORD tag{}, n{};
            Check(fread(&tag, 4, 1, f) == 1);
            if (tag != version) {
                Check(fseek(f, 0, SEEK_SET) == 0);
                return;
            }
            Check(fread(&n, 4, 1, f) == 1 && n > 0 && n <= 65536);
            std::vector<BYTE> wrapped(n);
            Check(fread(wrapped.data(), 1, n, f) == n);
            DATA_BLOB input{n, wrapped.data()};
            Check(CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                     &output) &&
                  output.cbData == sizeof(raw.bytes));
            memcpy(raw.bytes, output.pbData, sizeof(raw.bytes));
        } else {
            Check(BCryptGenRandom(nullptr, raw.bytes, sizeof(raw.bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0,
                  ProjectResult::Io);
            DATA_BLOB input{sizeof(raw.bytes), raw.bytes};
            Check(CryptProtectData(&input, L"Nscry", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                   &output) &&
                      fwrite(&version, 4, 1, f) == 1 && fwrite(&output.cbData, 4, 1, f) == 1 &&
                      fwrite(output.pbData, 1, output.cbData, f) == output.cbData,
                  ProjectResult::Io);
        }
        Check(BCryptOpenAlgorithmProvider(&provider, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
                  BCryptSetProperty(provider, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                                    sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0 &&
                  BCryptGenerateSymmetricKey(provider, &key, nullptr, 0, raw.bytes, sizeof(raw.bytes), 0) >= 0,
              ProjectResult::Io);
    }
    void Transfer(FILE *f, bool read, BYTE *data, DWORD size) {
        using archive::Check;
        BYTE nonce[12]{}, tag[16]{};
        memcpy(nonce + 4, &sequence, sizeof(sequence));
        ++sequence;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
        BCRYPT_INIT_AUTH_MODE_INFO(auth);
        auth.pbNonce = nonce;
        auth.cbNonce = sizeof(nonce);
        auth.pbTag = tag;
        auth.cbTag = sizeof(tag);
        ULONG done{};
        if (read) {
            Check(fread(tag, 1, sizeof(tag), f) == sizeof(tag) && fread(data, 1, size, f) == size);
            Check(BCryptDecrypt(key, data, size, &auth, nullptr, 0, data, size, &done, 0) >= 0 && done == size);
        } else {
            Check(BCryptEncrypt(key, data, size, &auth, nullptr, 0, data, size, &done, 0) >= 0 && done == size &&
                      fwrite(&size, 4, 1, f) == 1 && fwrite(tag, 1, sizeof(tag), f) == sizeof(tag) &&
                      fwrite(data, 1, size, f) == size,
                  ProjectResult::Io);
        }
    }
};
} // namespace studio::recent
