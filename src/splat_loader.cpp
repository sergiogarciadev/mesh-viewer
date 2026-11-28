#include "splat_loader.hpp"

#ifdef HAVE_SOG
#include <nlohmann/json.hpp>
#include <webp/decode.h>
#include <zip.h>
#endif
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

constexpr float SH_C0 = 0.28209479177387814f;

inline float sigmoid(float x) {
    return 1.0f / (1.0f + std::exp(-x));
}

inline float halfToFloat(uint16_t h) {
    uint32_t sign = (h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t f;
    if (exp == 0) {
        if (mant == 0) {
            f = sign;
        } else {
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                exp--;
            }
            mant &= 0x03FFu;
            f = sign | ((exp + 112) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        f = sign | 0x7F800000u | (mant << 13);
    } else {
        f = sign | ((exp + 112) << 23) | (mant << 13);
    }
    float out;
    std::memcpy(&out, &f, sizeof(out));
    return out;
}

inline void normalizeQuat(float q[4]) {
    float n = std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
    if (n > 1e-6f) {
        q[0] /= n; q[1] /= n; q[2] /= n; q[3] /= n;
    } else {
        q[0] = 1.0f; q[1] = 0.0f; q[2] = 0.0f; q[3] = 0.0f;
    }
}

bool readFileBytes(const std::string& path, std::vector<uint8_t>& out, std::string& err) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        err = "Cannot open file: " + path;
        return false;
    }
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) {
        err = "Empty file: " + path;
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
        err = "Failed to read file: " + path;
        return false;
    }
    return true;
}

bool decompressGzip(const std::vector<uint8_t>& compressed, std::vector<uint8_t>& out, std::string& err) {
    if (compressed.size() < 2) {
        err = "Invalid gzip stream.";
        return false;
    }
    z_stream zs{};
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        err = "zlib inflateInit2 failed.";
        return false;
    }
    zs.next_in = const_cast<Bytef*>(compressed.data());
    zs.avail_in = static_cast<uInt>(compressed.size());

    uint8_t buf[65536];
    int ret;
    do {
        zs.next_out = buf;
        zs.avail_out = sizeof(buf);
        ret = inflate(&zs, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&zs);
            err = "zlib inflate failed (code " + std::to_string(ret) + ").";
            return false;
        }
        size_t have = sizeof(buf) - zs.avail_out;
        out.insert(out.end(), buf, buf + have);
    } while (ret != Z_STREAM_END);

    inflateEnd(&zs);
    return true;
}

void computeSplatBounds(ViewerScene& scene) {
    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};
    bool any = false;
    for (const auto& s : scene.splats) {
        if (!std::isfinite(s.pos[0]) || !std::isfinite(s.pos[1]) || !std::isfinite(s.pos[2])) continue;
        bMin.x = std::min(bMin.x, s.pos[0]);
        bMin.y = std::min(bMin.y, s.pos[1]);
        bMin.z = std::min(bMin.z, s.pos[2]);
        bMax.x = std::max(bMax.x, s.pos[0]);
        bMax.y = std::max(bMax.y, s.pos[1]);
        bMax.z = std::max(bMax.z, s.pos[2]);
        any = true;
    }
    if (any) {
        scene.bounds = {bMin, bMax};
        scene.hasBounds = true;
    } else {
        scene.bounds = {{-1, -1, -1}, {1, 1, 1}};
        scene.hasBounds = true;
    }
}

// 1. .splat (antimatter15: 32 bytes per splat)
bool loadDotSplat(const std::string& path, ViewerScene& scene, std::string& err) {
    std::vector<uint8_t> data;
    if (!readFileBytes(path, data, err)) return false;
    if (data.size() % 32 != 0) {
        err = "Invalid .splat file size (must be multiple of 32 bytes).";
        return false;
    }
    size_t count = data.size() / 32;
    scene.splats.resize(count);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* p = data.data() + i * 32;
        GaussianSplat& s = scene.splats[i];
        std::memcpy(s.pos, p, 12);
        std::memcpy(s.scale, p + 12, 12);
        s.color[0] = p[24] / 255.0f;
        s.color[1] = p[25] / 255.0f;
        s.color[2] = p[26] / 255.0f;
        s.opacity  = p[27] / 255.0f;
        s.rot[0] = (static_cast<float>(p[28]) - 128.0f) / 128.0f;
        s.rot[1] = (static_cast<float>(p[29]) - 128.0f) / 128.0f;
        s.rot[2] = (static_cast<float>(p[30]) - 128.0f) / 128.0f;
        s.rot[3] = (static_cast<float>(p[31]) - 128.0f) / 128.0f;
        normalizeQuat(s.rot);
    }
    scene.formatName = "SPLAT";
    return true;
}

// 2. .spz (Niantic/Scaniverse gzipped splat format, v2 & v3)
bool loadSpz(const std::string& path, ViewerScene& scene, std::string& err) {
    std::vector<uint8_t> compressed;
    if (!readFileBytes(path, compressed, err)) return false;

    std::vector<uint8_t> raw;
    if (!decompressGzip(compressed, raw, err)) return false;
    if (raw.size() < 16) {
        err = "SPZ file too small.";
        return false;
    }

    uint32_t magic = 0, version = 0, numPoints = 0;
    std::memcpy(&magic, raw.data() + 0, 4);
    std::memcpy(&version, raw.data() + 4, 4);
    std::memcpy(&numPoints, raw.data() + 8, 4);
    uint8_t shDegree = raw[12];
    uint8_t fractionalBits = raw[13];
    (void)shDegree;

    if (magic != 0x5053474e) { // 'NGSP' little-endian
        err = "Invalid SPZ magic header.";
        return false;
    }
    if (version < 1 || version > 3) {
        err = "Unsupported SPZ version: " + std::to_string(version);
        return false;
    }

    size_t n = numPoints;
    size_t posBytes = (version == 1) ? (n * 3 * 2) : (n * 3 * 3);
    size_t alphaBytes = n;
    size_t colorBytes = n * 3;
    size_t scaleBytes = n * 3;
    size_t rotBytes = (version >= 3) ? (n * 4) : (n * 3);

    size_t needed = 16 + posBytes + alphaBytes + colorBytes + scaleBytes + rotBytes;
    if (raw.size() < needed) {
        err = "Truncated SPZ data.";
        return false;
    }

    const uint8_t* ptr = raw.data() + 16;
    const uint8_t* posPtr = ptr; ptr += posBytes;
    const uint8_t* alphaPtr = ptr; ptr += alphaBytes;
    const uint8_t* colorPtr = ptr; ptr += colorBytes;
    const uint8_t* scalePtr = ptr; ptr += scaleBytes;
    const uint8_t* rotPtr = ptr;

    scene.splats.resize(n);
    float posScale = 1.0f / static_cast<float>(1 << fractionalBits);

    for (size_t i = 0; i < n; ++i) {
        GaussianSplat& s = scene.splats[i];
        if (version == 1) {
            for (int k = 0; k < 3; ++k) {
                uint16_t h;
                std::memcpy(&h, posPtr + (i * 3 + k) * 2, 2);
                s.pos[k] = halfToFloat(h);
            }
        } else {
            for (int k = 0; k < 3; ++k) {
                const uint8_t* b = posPtr + (i * 3 + k) * 3;
                int32_t fixed = static_cast<int32_t>(b[0]) |
                                (static_cast<int32_t>(b[1]) << 8) |
                                (static_cast<int32_t>(b[2]) << 16);
                if (fixed & 0x800000) fixed |= 0xFF000000; // sign extend 24-bit
                s.pos[k] = static_cast<float>(fixed) * posScale;
            }
        }

        s.opacity = alphaPtr[i] / 255.0f;

        // SPZ stores SH0 quantized: c = (u8 / 255 - 0.5) / 0.15; rgb = 0.5 + SH_C0 * c
        for (int k = 0; k < 3; ++k) {
            float sh0 = ((colorPtr[i * 3 + k] / 255.0f) - 0.5f) / 0.15f;
            s.color[k] = std::clamp(0.5f + SH_C0 * sh0, 0.0f, 1.0f);
        }

        for (int k = 0; k < 3; ++k) {
            s.scale[k] = std::exp(scalePtr[i * 3 + k] / 16.0f - 10.0f);
        }

        if (version >= 3) {
            // Smallest-three 32-bit packed quaternion
            uint32_t packed = 0;
            std::memcpy(&packed, rotPtr + i * 4, 4);
            int largestIdx = static_cast<int>(packed & 0x3);
            uint32_t rest = packed >> 2;
            const float invSqrt2 = 0.7071067811865475f;
            float comps[4] = {0, 0, 0, 0};
            float sumSq = 0.0f;
            int bitPos = 0;
            for (int c = 0; c < 4; ++c) {
                if (c == largestIdx) continue;
                uint32_t mag = (rest >> bitPos) & 0x1FFu;
                uint32_t neg = (rest >> (bitPos + 9)) & 0x1u;
                float v = (static_cast<float>(mag) / 511.0f) * invSqrt2;
                if (neg) v = -v;
                comps[c] = v;
                sumSq += v * v;
                bitPos += 10;
            }
            comps[largestIdx] = std::sqrt(std::max(0.0f, 1.0f - sumSq));
            // SPZ stores (x, y, z, w)
            s.rot[0] = comps[3];
            s.rot[1] = comps[0];
            s.rot[2] = comps[1];
            s.rot[3] = comps[2];
        } else {
            float x = rotPtr[i * 3 + 0] / 127.5f - 1.0f;
            float y = rotPtr[i * 3 + 1] / 127.5f - 1.0f;
            float z = rotPtr[i * 3 + 2] / 127.5f - 1.0f;
            float w = std::sqrt(std::max(0.0f, 1.0f - (x*x + y*y + z*z)));
            s.rot[0] = w; s.rot[1] = x; s.rot[2] = y; s.rot[3] = z;
        }
        normalizeQuat(s.rot);
    }

    scene.formatName = "SPZ";
    return true;
}

// 3. .ksplat (GaussianSplats3D)
bool loadKsplat(const std::string& path, ViewerScene& scene, std::string& err) {
    std::vector<uint8_t> data;
    if (!readFileBytes(path, data, err)) return false;
    if (data.size() < 4096) {
        err = "KSPLAT file too small for header.";
        return false;
    }

    uint8_t versionMajor = data[0];
    uint8_t versionMinor = data[1];
    (void)versionMajor; (void)versionMinor;

    uint32_t maxSectionCount = 0;
    uint32_t splatCount = 0;
    uint16_t compressionLevel = 0;
    std::memcpy(&maxSectionCount, data.data() + 4, 4);
    std::memcpy(&splatCount, data.data() + 16, 4);
    std::memcpy(&compressionLevel, data.data() + 20, 2);

    if (compressionLevel > 2) {
        err = "Unsupported KSPLAT compression level: " + std::to_string(compressionLevel);
        return false;
    }

    size_t sectionHeaderSize = 1024;
    size_t dataOffset = 4096 + static_cast<size_t>(maxSectionCount) * sectionHeaderSize;
    if (data.size() < dataOffset) {
        err = "Truncated KSPLAT section headers.";
        return false;
    }

    scene.splats.reserve(splatCount);
    size_t cursor = dataOffset;

    for (uint32_t sec = 0; sec < maxSectionCount; ++sec) {
        const uint8_t* sh = data.data() + 4096 + sec * sectionHeaderSize;
        uint32_t secSplatCount = 0;
        uint32_t maxSecSplats = 0;
        uint32_t bucketSize = 0;
        uint32_t bucketCount = 0;
        float bucketBlockSize = 0.0f;
        uint16_t bucketStorageSize = 0;
        uint32_t fullBuckets = 0;
        uint32_t partialBuckets = 0;
        uint16_t shDegree = 0;

        std::memcpy(&secSplatCount, sh + 0, 4);
        std::memcpy(&maxSecSplats, sh + 4, 4);
        std::memcpy(&bucketSize, sh + 8, 4);
        std::memcpy(&bucketCount, sh + 12, 4);
        std::memcpy(&bucketBlockSize, sh + 16, 4);
        std::memcpy(&bucketStorageSize, sh + 20, 2);
        std::memcpy(&fullBuckets, sh + 24, 4);
        std::memcpy(&partialBuckets, sh + 28, 4);
        std::memcpy(&shDegree, sh + 40, 2);

        if (secSplatCount == 0) continue;

        float quantRange = 0.0f;
        std::memcpy(&quantRange, sh + 20, 4);
        if (compressionLevel == 1) {
            // In ksplat v0.1, compression 1 uses half-floats (16 bytes/splat for center+scale+rot + 4 bytes rgba = 24 bytes)
            // Actually ksplat compression 0: 40 bytes/splat (pos 12, scale 12, rot 16? No: rot 16 + pos 12 + scale 12 + rgba 4 = 44 bytes)
        }

        // Bytes per splat in ksplat (excluding SH rest):
        // Level 0: pos(3*f32=12) + scale(3*f32=12) + rot(4*f32=16) + rgba(4*u8=4) = 44 bytes
        // Level 1: pos(3*f16=6) + scale(3*f16=6) + rot(4*f16=8) + rgba(4*u8=4) = 24 bytes
        // Level 2: pos(3*u16=6 relative to bucket center) + scale(3*f16=6) + rot(4*u8=4) + rgba(4*u8=4) = 20 bytes
        size_t shRestFloats = 0;
        if (shDegree == 1) shRestFloats = 9;
        else if (shDegree == 2) shRestFloats = 24;
        else if (shDegree == 3) shRestFloats = 45;

        size_t bytesPerSplat = 0;
        if (compressionLevel == 0) bytesPerSplat = 44 + shRestFloats * 4;
        else if (compressionLevel == 1) bytesPerSplat = 24 + shRestFloats * 2;
        else bytesPerSplat = 20 + shRestFloats * 1;

        size_t bucketCentersBytes = (compressionLevel == 2) ? (bucketCount * 3 * sizeof(float)) : 0;
        size_t secDataBytes = maxSecSplats * bytesPerSplat + bucketCentersBytes;
        if (cursor + secDataBytes > data.size()) {
            // Clamp to available splats
            break;
        }

        const float* bucketCenters = (compressionLevel == 2)
            ? reinterpret_cast<const float*>(data.data() + cursor)
            : nullptr;
        const uint8_t* splatBase = data.data() + cursor + bucketCentersBytes;

        for (uint32_t i = 0; i < secSplatCount; ++i) {
            const uint8_t* p = splatBase + i * bytesPerSplat;
            GaussianSplat s{};
            if (compressionLevel == 0) {
                std::memcpy(s.pos, p + 0, 12);
                std::memcpy(s.scale, p + 12, 12);
                std::memcpy(s.rot, p + 24, 16);
                s.color[0] = p[40] / 255.0f;
                s.color[1] = p[41] / 255.0f;
                s.color[2] = p[42] / 255.0f;
                s.opacity  = p[43] / 255.0f;
            } else if (compressionLevel == 1) {
                const uint16_t* h = reinterpret_cast<const uint16_t*>(p);
                for (int k = 0; k < 3; ++k) s.pos[k] = halfToFloat(h[k]);
                for (int k = 0; k < 3; ++k) s.scale[k] = halfToFloat(h[3 + k]);
                for (int k = 0; k < 4; ++k) s.rot[k] = halfToFloat(h[6 + k]);
                s.color[0] = p[20] / 255.0f;
                s.color[1] = p[21] / 255.0f;
                s.color[2] = p[22] / 255.0f;
                s.opacity  = p[23] / 255.0f;
            } else {
                uint32_t bIdx = (bucketSize > 0) ? (i / bucketSize) : 0;
                const float* bc = (bucketCenters && bIdx < bucketCount) ? (bucketCenters + bIdx * 3) : nullptr;
                float halfBlock = bucketBlockSize * 0.5f;
                const uint16_t* up = reinterpret_cast<const uint16_t*>(p);
                for (int k = 0; k < 3; ++k) {
                    float rel = (static_cast<float>(up[k]) / 65535.0f) * bucketBlockSize - halfBlock;
                    s.pos[k] = (bc ? bc[k] : 0.0f) + rel;
                }
                const uint16_t* hs = reinterpret_cast<const uint16_t*>(p + 6);
                for (int k = 0; k < 3; ++k) s.scale[k] = halfToFloat(hs[k]);
                for (int k = 0; k < 4; ++k) s.rot[k] = (static_cast<float>(p[12 + k]) - 128.0f) / 128.0f;
                s.color[0] = p[16] / 255.0f;
                s.color[1] = p[17] / 255.0f;
                s.color[2] = p[18] / 255.0f;
                s.opacity  = p[19] / 255.0f;
            }
            normalizeQuat(s.rot);
            scene.splats.push_back(s);
        }

        cursor += secDataBytes;
    }

    if (scene.splats.empty()) {
        err = "No splats decoded from KSPLAT file.";
        return false;
    }
    scene.formatName = "KSPLAT";
    return true;
}

// 4. .sog (PlayCanvas Self-Organizing Gaussians: ZIP with meta.json + .webp images)
#ifdef HAVE_SOG
bool readZipEntry(zip_t* za, const std::string& name, std::vector<uint8_t>& out) {
    zip_stat_t st;
    if (zip_stat(za, name.c_str(), 0, &st) != 0) return false;
    zip_file_t* zf = zip_fopen(za, name.c_str(), 0);
    if (!zf) return false;
    out.resize(st.size);
    zip_int64_t readTotal = 0;
    while (readTotal < static_cast<zip_int64_t>(st.size)) {
        zip_int64_t n = zip_fread(zf, out.data() + readTotal, st.size - readTotal);
        if (n <= 0) break;
        readTotal += n;
    }
    zip_fclose(zf);
    return readTotal == static_cast<zip_int64_t>(st.size);
}

bool decodeWebpRGBA(const std::vector<uint8_t>& bytes, std::vector<uint8_t>& rgba, int& w, int& h) {
    uint8_t* decoded = WebPDecodeRGBA(bytes.data(), bytes.size(), &w, &h);
    if (!decoded) return false;
    rgba.assign(decoded, decoded + static_cast<size_t>(w) * h * 4);
    WebPFree(decoded);
    return true;
}

bool loadSog(const std::string& path, ViewerScene& scene, std::string& err) {
    int zerr = 0;
    zip_t* za = zip_open(path.c_str(), ZIP_RDONLY, &zerr);
    if (!za) {
        err = "Failed to open .sog ZIP archive.";
        return false;
    }

    std::vector<uint8_t> metaBytes;
    if (!readZipEntry(za, "meta.json", metaBytes)) {
        zip_close(za);
        err = "Missing meta.json in .sog archive.";
        return false;
    }

    nlohmann::json meta;
    try {
        meta = nlohmann::json::parse(metaBytes.begin(), metaBytes.end());
    } catch (const std::exception& e) {
        zip_close(za);
        err = std::string("Invalid meta.json in .sog: ") + e.what();
        return false;
    }

    size_t count = meta.value("count", 0);
    if (count == 0) {
        zip_close(za);
        err = "SOG meta.json reports 0 splats.";
        return false;
    }

    auto loadTex = [&](const std::string& key, std::vector<uint8_t>& rgba, int& w, int& h) -> bool {
        if (!meta.contains(key) || !meta[key].contains("files")) return false;
        auto files = meta[key]["files"];
        if (!files.is_array() || files.empty()) return false;
        std::vector<uint8_t> wb;
        if (!readZipEntry(za, files[0].get<std::string>(), wb)) return false;
        return decodeWebpRGBA(wb, rgba, w, h);
    };

    std::vector<uint8_t> meansL, meansU, quats, scales, sh0;
    int w = 0, h = 0;

    if (!meta.contains("means") || !meta["means"].contains("files") || meta["means"]["files"].size() < 2) {
        zip_close(za);
        err = "Invalid means in SOG meta.json.";
        return false;
    }
    {
        std::vector<uint8_t> wbL, wbU;
        if (!readZipEntry(za, meta["means"]["files"][0].get<std::string>(), wbL) ||
            !readZipEntry(za, meta["means"]["files"][1].get<std::string>(), wbU) ||
            !decodeWebpRGBA(wbL, meansL, w, h) ||
            !decodeWebpRGBA(wbU, meansU, w, h)) {
            zip_close(za);
            err = "Failed to decode SOG means WebP textures.";
            return false;
        }
    }

    int dummyW, dummyH;
    if (!loadTex("quats", quats, dummyW, dummyH) ||
        !loadTex("scales", scales, dummyW, dummyH) ||
        !loadTex("sh0", sh0, dummyW, dummyH)) {
        zip_close(za);
        err = "Failed to decode SOG quats/scales/sh0 WebP textures.";
        return false;
    }

    zip_close(za);

    auto mins = meta["means"]["mins"];
    auto maxs = meta["means"]["maxs"];
    float mMin[3] = {mins[0].get<float>(), mins[1].get<float>(), mins[2].get<float>()};
    float mMax[3] = {maxs[0].get<float>(), maxs[1].get<float>(), maxs[2].get<float>()};

    std::vector<float> scaleCodebook(256, 0.0f);
    if (meta["scales"].contains("codebook")) {
        auto cb = meta["scales"]["codebook"];
        for (size_t i = 0; i < std::min<size_t>(256, cb.size()); ++i) {
            scaleCodebook[i] = cb[i].get<float>();
        }
    }
    std::vector<float> sh0Codebook(256, 0.0f);
    if (meta["sh0"].contains("codebook")) {
        auto cb = meta["sh0"]["codebook"];
        for (size_t i = 0; i < std::min<size_t>(256, cb.size()); ++i) {
            sh0Codebook[i] = cb[i].get<float>();
        }
    }

    scene.splats.resize(count);
    const float invSqrt2 = 0.7071067811865475f;

    for (size_t i = 0; i < count; ++i) {
        size_t px = i * 4;
        if (px + 3 >= meansL.size()) break;

        GaussianSplat& s = scene.splats[i];
        // Unquantize 16-bit means + inverse log transform
        for (int k = 0; k < 3; ++k) {
            uint16_t q16 = static_cast<uint16_t>(meansL[px + k]) |
                           (static_cast<uint16_t>(meansU[px + k]) << 8);
            float n = static_cast<float>(q16) / 65535.0f;
            float lx = mMin[k] + n * (mMax[k] - mMin[k]);
            float ax = std::exp(std::abs(lx)) - 1.0f;
            s.pos[k] = (lx >= 0.0f) ? ax : -ax;
        }

        // Scales
        for (int k = 0; k < 3; ++k) {
            s.scale[k] = std::exp(scaleCodebook[scales[px + k]]);
        }

        // Quats: RGB = 3 components in [-1/sqrt(2), 1/sqrt(2)], A = 252 + largestIdx
        int largestIdx = static_cast<int>(quats[px + 3]) - 252;
        if (largestIdx < 0 || largestIdx > 3) largestIdx = 3;
        float comps[4] = {0, 0, 0, 0};
        float sumSq = 0.0f;
        int cIdx = 0;
        for (int c = 0; c < 4; ++c) {
            if (c == largestIdx) continue;
            float v = ((quats[px + cIdx] / 255.0f) * 2.0f - 1.0f) * invSqrt2;
            comps[c] = v;
            sumSq += v * v;
            cIdx++;
        }
        comps[largestIdx] = std::sqrt(std::max(0.0f, 1.0f - sumSq));
        s.rot[0] = comps[0];
        s.rot[1] = comps[1];
        s.rot[2] = comps[2];
        s.rot[3] = comps[3];
        normalizeQuat(s.rot);

        // SH0 + opacity
        for (int k = 0; k < 3; ++k) {
            float dc = sh0Codebook[sh0[px + k]];
            s.color[k] = std::clamp(0.5f + SH_C0 * dc, 0.0f, 1.0f);
        }
        s.opacity = sh0[px + 3] / 255.0f;
    }

    scene.formatName = "SOG";
    return true;
}
#else
bool loadSog(const std::string&, ViewerScene&, std::string& err) {
    err = "SOG format requires libzip/libwebp (available in desktop build).";
    return false;
}
#endif

// 5. 3DGS .ply
struct PlyProp {
    std::string name;
    std::string type;
    size_t sizeBytes;
    size_t offset;
};

size_t plyTypeSize(const std::string& t) {
    if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
    if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
    if (t == "int" || t == "uint" || t == "float" || t == "int32" || t == "uint32" || t == "float32") return 4;
    if (t == "double" || t == "float64") return 8;
    return 4;
}

float readPlyFloat(const uint8_t* ptr, const std::string& type) {
    if (type == "float" || type == "float32") {
        float v; std::memcpy(&v, ptr, 4); return v;
    } else if (type == "double" || type == "float64") {
        double v; std::memcpy(&v, ptr, 8); return static_cast<float>(v);
    } else if (type == "uchar" || type == "uint8") {
        return static_cast<float>(*ptr) / 255.0f;
    }
    return 0.0f;
}

bool loadPlySplat(const std::string& path, ViewerScene& scene, std::string& err) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) { err = "Cannot open PLY file."; return false; }

    std::string line;
    bool isBinary = false;
    size_t chunkCount = 0;
    size_t vertexCount = 0;
    int currentElem = 0; // 1 = chunk, 2 = vertex
    std::vector<PlyProp> chunkProps;
    std::vector<PlyProp> props;
    size_t chunkStride = 0;
    size_t stride = 0;

    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "end_header") break;

        std::istringstream iss(line);
        std::string tok;
        iss >> tok;
        if (tok == "format") {
            std::string fmt;
            iss >> fmt;
            if (fmt == "binary_little_endian") isBinary = true;
            else if (fmt != "ascii") {
                err = "Unsupported PLY format for 3DGS: " + fmt;
                return false;
            }
        } else if (tok == "element") {
            std::string name;
            size_t cnt = 0;
            iss >> name >> cnt;
            if (name == "chunk") {
                currentElem = 1;
                chunkCount = cnt;
            } else if (name == "vertex") {
                currentElem = 2;
                vertexCount = cnt;
            } else {
                currentElem = 0;
            }
        } else if (tok == "property") {
            std::string type, name;
            iss >> type >> name;
            size_t sz = plyTypeSize(type);
            if (currentElem == 1) {
                chunkProps.push_back({name, type, sz, chunkStride});
                chunkStride += sz;
            } else if (currentElem == 2) {
                props.push_back({name, type, sz, stride});
                stride += sz;
            }
        }
    }

    if (vertexCount == 0 || props.empty()) {
        err = "Empty PLY vertex list.";
        return false;
    }

    std::unordered_map<std::string, int> propIdx;
    for (size_t i = 0; i < props.size(); ++i) propIdx[props[i].name] = static_cast<int>(i);

    auto idxOf = [&](const std::string& n) -> int {
        auto it = propIdx.find(n);
        return (it != propIdx.end()) ? it->second : -1;
    };

    // PlayCanvas SuperSplat .compressed.ply
    int iPackedPos = idxOf("packed_position");
    int iPackedRot = idxOf("packed_rotation");
    int iPackedScale = idxOf("packed_scale");
    int iPackedCol = idxOf("packed_color");
    if (isBinary && chunkCount > 0 && iPackedPos >= 0 && iPackedRot >= 0 && iPackedScale >= 0 && iPackedCol >= 0) {
        std::vector<uint8_t> chunkBuf(chunkCount * chunkStride);
        std::vector<uint8_t> vertBuf(vertexCount * stride);
        if (!ifs.read(reinterpret_cast<char*>(chunkBuf.data()), static_cast<std::streamsize>(chunkBuf.size())) ||
            !ifs.read(reinterpret_cast<char*>(vertBuf.data()), static_cast<std::streamsize>(vertBuf.size()))) {
            err = "Truncated compressed PLY data.";
            return false;
        }
        auto chunkFloat = [&](size_t c, size_t fieldIdx) -> float {
            if (fieldIdx >= chunkProps.size()) return 0.0f;
            float v = 0.0f;
            std::memcpy(&v, chunkBuf.data() + c * chunkStride + chunkProps[fieldIdx].offset, 4);
            return v;
        };
        auto vertU32 = [&](size_t v, int pIdx) -> uint32_t {
            uint32_t val = 0;
            std::memcpy(&val, vertBuf.data() + v * stride + props[pIdx].offset, 4);
            return val;
        };
        auto unpack111011 = [](uint32_t p, float out[3]) {
            out[0] = static_cast<float>((p >> 21) & 0x7FFu) / 2047.0f;
            out[1] = static_cast<float>((p >> 11) & 0x3FFu) / 1023.0f;
            out[2] = static_cast<float>(p & 0x7FFu) / 2047.0f;
        };

        scene.splats.resize(vertexCount);
        const float invSqrt2 = 0.7071067811865475f;
        for (size_t v = 0; v < vertexCount; ++v) {
            size_t c = std::min(v / 256, chunkCount - 1);
            GaussianSplat& s = scene.splats[v];

            float np[3], ns[3];
            unpack111011(vertU32(v, iPackedPos), np);
            unpack111011(vertU32(v, iPackedScale), ns);

            for (int k = 0; k < 3; ++k) {
                float pmin = chunkFloat(c, k);
                float pmax = chunkFloat(c, 3 + k);
                s.pos[k] = pmin + np[k] * (pmax - pmin);

                float smin = chunkFloat(c, 6 + k);
                float smax = chunkFloat(c, 9 + k);
                s.scale[k] = std::exp(smin + ns[k] * (smax - smin));
            }

            uint32_t pr = vertU32(v, iPackedRot);
            int largest = static_cast<int>((pr >> 30) & 0x3u);
            float q[4] = {0, 0, 0, 0};
            float sumSq = 0.0f;
            int shift = 20;
            for (int k = 0; k < 4; ++k) {
                if (k == largest) continue;
                uint32_t bits = (pr >> shift) & 0x3FFu;
                float val = ((static_cast<float>(bits) / 1023.0f) * 2.0f - 1.0f) * invSqrt2;
                q[k] = val;
                sumSq += val * val;
                shift -= 10;
            }
            q[largest] = std::sqrt(std::max(0.0f, 1.0f - sumSq));
            s.rot[0] = q[0]; s.rot[1] = q[1]; s.rot[2] = q[2]; s.rot[3] = q[3];
            normalizeQuat(s.rot);

            uint32_t pc = vertU32(v, iPackedCol);
            float nr = static_cast<float>((pc >> 24) & 0xFFu) / 255.0f;
            float ng = static_cast<float>((pc >> 16) & 0xFFu) / 255.0f;
            float nb = static_cast<float>((pc >> 8)  & 0xFFu) / 255.0f;
            float na = static_cast<float>(pc & 0xFFu) / 255.0f;

            if (chunkProps.size() >= 18) {
                s.color[0] = std::clamp(chunkFloat(c, 12) + nr * (chunkFloat(c, 15) - chunkFloat(c, 12)), 0.0f, 1.0f);
                s.color[1] = std::clamp(chunkFloat(c, 13) + ng * (chunkFloat(c, 16) - chunkFloat(c, 13)), 0.0f, 1.0f);
                s.color[2] = std::clamp(chunkFloat(c, 14) + nb * (chunkFloat(c, 17) - chunkFloat(c, 14)), 0.0f, 1.0f);
            } else {
                s.color[0] = nr; s.color[1] = ng; s.color[2] = nb;
            }
            s.opacity = na;
        }
        scene.formatName = "COMPRESSED PLY";
        return true;
    }

    int ix = idxOf("x"), iy = idxOf("y"), iz = idxOf("z");
    int if0 = idxOf("f_dc_0"), if1 = idxOf("f_dc_1"), if2 = idxOf("f_dc_2");
    int iop = idxOf("opacity");
    int is0 = idxOf("scale_0"), is1 = idxOf("scale_1"), is2 = idxOf("scale_2");
    int ir0 = idxOf("rot_0"), ir1 = idxOf("rot_1"), ir2 = idxOf("rot_2"), ir3 = idxOf("rot_3");

    if (ix < 0 || iy < 0 || iz < 0 || if0 < 0 || iop < 0 || is0 < 0 || ir0 < 0) {
        err = "PLY missing 3DGS attributes.";
        return false;
    }

    scene.splats.resize(vertexCount);

    if (isBinary) {
        std::vector<uint8_t> buf(vertexCount * stride);
        if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
            err = "Truncated binary PLY data.";
            return false;
        }
        auto val = [&](size_t v, int pIdx) -> float {
            if (pIdx < 0) return 0.0f;
            const PlyProp& pr = props[pIdx];
            return readPlyFloat(buf.data() + v * stride + pr.offset, pr.type);
        };
        for (size_t v = 0; v < vertexCount; ++v) {
            GaussianSplat& s = scene.splats[v];
            s.pos[0] = val(v, ix); s.pos[1] = val(v, iy); s.pos[2] = val(v, iz);
            s.color[0] = std::clamp(0.5f + SH_C0 * val(v, if0), 0.0f, 1.0f);
            s.color[1] = std::clamp(0.5f + SH_C0 * val(v, if1), 0.0f, 1.0f);
            s.color[2] = std::clamp(0.5f + SH_C0 * val(v, if2), 0.0f, 1.0f);
            s.opacity  = sigmoid(val(v, iop));
            s.scale[0] = std::exp(val(v, is0));
            s.scale[1] = std::exp(val(v, is1));
            s.scale[2] = std::exp(val(v, is2));
            s.rot[0] = val(v, ir0);
            s.rot[1] = val(v, ir1);
            s.rot[2] = val(v, ir2);
            s.rot[3] = val(v, ir3);
            normalizeQuat(s.rot);
        }
    } else {
        std::vector<float> row(props.size(), 0.0f);
        for (size_t v = 0; v < vertexCount; ++v) {
            if (!std::getline(ifs, line)) break;
            std::istringstream iss(line);
            for (size_t k = 0; k < props.size(); ++k) iss >> row[k];
            GaussianSplat& s = scene.splats[v];
            s.pos[0] = row[ix]; s.pos[1] = row[iy]; s.pos[2] = row[iz];
            s.color[0] = std::clamp(0.5f + SH_C0 * row[if0], 0.0f, 1.0f);
            s.color[1] = std::clamp(0.5f + SH_C0 * row[if1], 0.0f, 1.0f);
            s.color[2] = std::clamp(0.5f + SH_C0 * row[if2], 0.0f, 1.0f);
            s.opacity  = sigmoid(row[iop]);
            s.scale[0] = std::exp(row[is0]);
            s.scale[1] = std::exp(row[is1]);
            s.scale[2] = std::exp(row[is2]);
            s.rot[0] = row[ir0]; s.rot[1] = row[ir1]; s.rot[2] = row[ir2]; s.rot[3] = row[ir3];
            normalizeQuat(s.rot);
        }
    }

    scene.formatName = "PLY (3DGS)";
    return true;
}

} // namespace

bool isGaussianSplatPly(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::string line;
    bool hasFdc = false;
    bool hasScale = false;
    bool hasOpacity = false;
    bool hasChunk = false;
    bool hasPackedPos = false;
    int lines = 0;
    while (std::getline(ifs, line) && lines < 120) {
        lines++;
        if (line.find("end_header") != std::string::npos) break;
        if (line.find("f_dc_0") != std::string::npos) hasFdc = true;
        if (line.find("scale_0") != std::string::npos) hasScale = true;
        if (line.find("opacity") != std::string::npos) hasOpacity = true;
        if (line.find("element chunk") != std::string::npos) hasChunk = true;
        if (line.find("packed_position") != std::string::npos) hasPackedPos = true;
    }
    return (hasFdc && hasScale && hasOpacity) || (hasChunk && hasPackedPos);
}

bool loadSplatScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    outScene.filePath = path;
    bool ok = false;
    if (ext == ".splat") ok = loadDotSplat(path, outScene, outError);
    else if (ext == ".spz") ok = loadSpz(path, outScene, outError);
    else if (ext == ".ksplat") ok = loadKsplat(path, outScene, outError);
    else if (ext == ".sog") ok = loadSog(path, outScene, outError);
    else if (ext == ".ply") ok = loadPlySplat(path, outScene, outError);
    else {
        outError = "Unsupported Gaussian splat extension: " + ext;
        return false;
    }

    if (ok) {
        computeSplatBounds(outScene);
    }
    return ok;
}
