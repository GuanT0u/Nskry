#pragma once
#include "project.h"
#include <cstdio>
#include <cmath>
#include <array>
#include <cstring>

namespace studio::archive {
inline void Check(bool ok, ProjectResult error = ProjectResult::Invalid) {
    if (!ok)
        throw error;
}
// Version 1 is little-endian with explicit 32-bit fields. No C++ objects or
// process-local handles are ever copied to disk.
class Stream {
  protected:
    FILE *file;
    virtual void Raw(void *data, size_t size) {
        if (reading)
            Check(fread(data, 1, size, file) == size);
        else
            Check(fwrite(data, 1, size, file) == size, ProjectResult::Io);
    }
    virtual void End() {
        if (reading)
            Check(fgetc(file) == EOF && !ferror(file));
    }

  private:
    uint32_t crc = ~0u;
    static constexpr auto table = [] {
        std::array<std::array<uint32_t, 256>, 8> t{};
        for (unsigned i = 0; i < 256; ++i) {
            unsigned v = i;
            for (int j = 0; j < 8; ++j)
                v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
            t[0][i] = v;
        }
        // Slicing-by-8 for the same IEEE CRC-32 used by v1 projects.
        for (int slice = 1; slice < 8; ++slice)
            for (int i = 0; i < 256; ++i) {
                auto v = t[slice - 1][i];
                t[slice][i] = (v >> 8) ^ t[0][v & 255];
            }
        return t;
    }();

  public:
    const bool reading;
    static constexpr size_t MaxPixels = 128ull * 1024 * 1024;
    size_t pixelsLeft = MaxPixels;
    size_t shapesLeft = 100000, pointsLeft = 2000000, textLeft = 4000000;
    Stream(FILE *f, bool read) : file(f), reading(read) {}
    void Bytes(void *data, size_t size) {
        if (!size)
            return;
        Raw(data, size);
        auto bytes = static_cast<const BYTE *>(data);
        auto v = crc;
        while (size >= 8) {
            uint32_t lo;
            memcpy(&lo, bytes, 4);
            lo ^= v;
            v = table[7][lo & 255] ^ table[6][(lo >> 8) & 255] ^ table[5][(lo >> 16) & 255] ^ table[4][lo >> 24] ^
                table[3][bytes[4]] ^ table[2][bytes[5]] ^ table[1][bytes[6]] ^ table[0][bytes[7]];
            bytes += 8;
            size -= 8;
        }
        for (size_t i = 0; i < size; ++i)
            v = (v >> 8) ^ table[0][(v ^ bytes[i]) & 255];
        crc = v;
    }
    void Finish() {
        uint32_t value = ~crc;
        Raw(&value, 4);
        Check(value == ~crc);
        End();
    }
    int N(int value, int low, int high) {
        int32_t v = value;
        Bytes(&v, 4);
        Check(v >= low && v <= high);
        return v;
    }
    int Count(size_t value, size_t &budget) {
        Check(value <= budget, ProjectResult::Limit);
        int n = N(int(value), 0, int(budget));
        budget -= n;
        return n;
    }
    bool Flag(bool b) { return N(b, 0, 1) != 0; }
    POINT Point(POINT p) { return {N(p.x, -1000000, 1000000), N(p.y, -1000000, 1000000)}; }
    RECT Box(RECT r) {
        auto a = Point({r.left, r.top});
        auto b = Point({r.right, r.bottom});
        Check(a.x < b.x && a.y < b.y);
        return {a.x, a.y, b.x, b.y};
    }
    double Scale(double v) {
        Bytes(&v, sizeof(v));
        Check(std::isfinite(v) && v > 0 && v <= 32768);
        return v;
    }
};
using Marks = std::vector<nskry::AnnotationEngine>;
Marks Freeze(const Scene &scene);
void Transfer(Stream &io, Project &project, Marks *frozen = nullptr, const std::atomic_bool *cancel = nullptr);
void Shapes(Stream &stream, nskry::AnnotationEngine &marks);
} // namespace studio::archive
