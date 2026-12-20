#pragma once
#include "recent_key.h"
#include <wincrypt.h>
#include <cstring>

namespace studio::recent {
// DPAPI is applied before any bytes reach disk. A separate first block
// allows the list to read thumbnails without loading project pixels.
class ProtectedStream final : public archive::Stream {
    RecordKey key;
    std::vector<BYTE> buffer;
    size_t used{}, offset{};
    struct Result : DATA_BLOB {
        Result() : DATA_BLOB{} {}
        ~Result() {
            if (pbData) {
                SecureZeroMemory(pbData, cbData);
                LocalFree(pbData);
            }
        }
    };
    void Raw(void *data, size_t length) override {
        auto p = static_cast<BYTE *>(data);
        while (length) {
            if (reading && offset == used)
                ReadBlock();
            if (!reading && used == buffer.size())
                Flush();
            size_t n = std::min(length, reading ? used - offset : buffer.size() - used);
            if (reading) {
                memcpy(p, buffer.data() + offset, n);
                offset += n;
            } else {
                memcpy(buffer.data() + used, p, n);
                used += n;
            }
            p += n;
            length -= n;
        }
    }
    void ReadBlock() {
        DWORD size{};
        archive::Check(fread(&size, 4, 1, file) == 1 && size && size <= buffer.size() + 65536);
        if (key) {
            archive::Check(size <= buffer.size());
            key.Transfer(file, true, buffer.data(), size);
            offset = 0;
            used = size;
            return;
        }
        std::vector<BYTE> block(size);
        archive::Check(fread(block.data(), 1, size, file) == size);
        DATA_BLOB in{size, block.data()};
        Result out;
        archive::Check(
            CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) &&
            out.cbData && out.cbData <= buffer.size());
        memcpy(buffer.data(), out.pbData, out.cbData);
        used = out.cbData;
        offset = 0;
    }
    void Flush() {
        if (!used)
            return;
        if (key) {
            key.Transfer(file, false, buffer.data(), DWORD(used));
            used = 0;
            return;
        }
        DATA_BLOB in{DWORD(used), buffer.data()};
        Result out;
        archive::Check(
            CryptProtectData(&in, L"Nscry", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) &&
                fwrite(&out.cbData, 4, 1, file) == 1 && fwrite(out.pbData, 1, out.cbData, file) == out.cbData,
            ProjectResult::Io);
        used = 0;
    }
    void End() override {
        if (reading)
            archive::Check(offset == used && fgetc(file) == EOF && !ferror(file));
        else
            Flush();
    }

  public:
    ProtectedStream(FILE *f, bool read, size_t capacity = 1024 * 1024) : Stream(f, read), buffer(capacity) {}
    ~ProtectedStream() { SecureZeroMemory(buffer.data(), buffer.size()); }
    struct Summary {
        int width{}, height{};
        uint64_t pixels{};
    };
    bool Header(Summary &value) {
        key.Begin(file, reading);
        if (!key)
            return false;
        Cover(&value, sizeof(value));
        archive::Check(value.width > 0 && value.height > 0 && value.pixels &&
                           value.pixels <= archive::Stream::MaxPixels,
                       ProjectResult::Limit);
        return true;
    }
    void Expand() { buffer.resize(1024 * 1024); }
    void Cover(void *pixels, size_t size) {
        Bytes(pixels, size);
        if (reading)
            archive::Check(offset == used);
        else
            Flush();
    }
};
} // namespace studio::recent
