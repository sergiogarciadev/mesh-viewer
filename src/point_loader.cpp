#include "point_loader.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace {

void computePointBounds(ViewerScene& scene) {
    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};
    bool any = false;
    for (const auto& p : scene.points) {
        if (!std::isfinite(p.pos[0]) || !std::isfinite(p.pos[1]) || !std::isfinite(p.pos[2])) continue;
        bMin.x = std::min(bMin.x, p.pos[0]); bMin.y = std::min(bMin.y, p.pos[1]); bMin.z = std::min(bMin.z, p.pos[2]);
        bMax.x = std::max(bMax.x, p.pos[0]); bMax.y = std::max(bMax.y, p.pos[1]); bMax.z = std::max(bMax.z, p.pos[2]);
        any = true;
    }
    scene.bounds = any ? BoundingBox{bMin, bMax} : BoundingBox{{-1, -1, -1}, {1, 1, 1}};
    scene.hasBounds = true;
    scene.totalVertices = scene.points.size();
}

// 1. ASCII point clouds: .xyz, .pts, .asc
bool loadAsciiPoints(const std::string& path, const std::string& ext, ViewerScene& scene, std::string& err) {
    std::ifstream ifs(path);
    if (!ifs) { err = "Cannot open point cloud file."; return false; }

    std::string line;
    bool firstLine = true;
    while (std::getline(ifs, line)) {
        if (line.empty() || line[0] == '#' || line[0] == '/' || line[0] == ';') continue;
        std::istringstream iss(line);
        std::vector<double> vals;
        double v;
        while (iss >> v) vals.push_back(v);

        if (firstLine && vals.size() == 1) {
            // .pts files often start with a single line containing the point count
            firstLine = false;
            continue;
        }
        firstLine = false;
        if (vals.size() < 3) continue;

        PointVertex pt{};
        pt.pos[0] = static_cast<float>(vals[0]);
        pt.pos[1] = static_cast<float>(vals[1]);
        pt.pos[2] = static_cast<float>(vals[2]);
        pt.color[0] = 210; pt.color[1] = 220; pt.color[2] = 235; pt.color[3] = 255;

        auto toU8 = [](double c, bool norm01) -> unsigned char {
            if (norm01) c *= 255.0;
            return static_cast<unsigned char>(std::clamp(c, 0.0, 255.0));
        };

        if (vals.size() >= 7) {
            // x y z intensity r g b
            bool norm01 = (vals[4] <= 1.0 && vals[5] <= 1.0 && vals[6] <= 1.0);
            pt.color[0] = toU8(vals[4], norm01);
            pt.color[1] = toU8(vals[5], norm01);
            pt.color[2] = toU8(vals[6], norm01);
        } else if (vals.size() == 6) {
            // x y z r g b
            bool norm01 = (vals[3] <= 1.0 && vals[4] <= 1.0 && vals[5] <= 1.0);
            pt.color[0] = toU8(vals[3], norm01);
            pt.color[1] = toU8(vals[4], norm01);
            pt.color[2] = toU8(vals[5], norm01);
        } else if (vals.size() == 4) {
            // x y z intensity
            unsigned char g = toU8(vals[3], vals[3] <= 1.0);
            pt.color[0] = g; pt.color[1] = g; pt.color[2] = g;
        }
        scene.points.push_back(pt);
    }

    if (scene.points.empty()) {
        err = "No valid points found in " + ext + " file.";
        return false;
    }
    scene.formatName = ext.substr(1);
    for (char& c : scene.formatName) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return true;
}

// 2. .pcd (Point Cloud Data)
bool loadPcd(const std::string& path, ViewerScene& scene, std::string& err) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) { err = "Cannot open PCD file."; return false; }

    std::vector<std::string> fields;
    std::vector<int> sizes;
    std::vector<std::string> types;
    std::vector<int> counts;
    size_t pointsCount = 0;
    std::string dataMode = "ascii";

    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream iss(line);
        std::string key;
        iss >> key;
        if (key == "FIELDS") {
            std::string f; while (iss >> f) fields.push_back(f);
        } else if (key == "SIZE") {
            int s; while (iss >> s) sizes.push_back(s);
        } else if (key == "TYPE") {
            std::string t; while (iss >> t) types.push_back(t);
        } else if (key == "COUNT") {
            int c; while (iss >> c) counts.push_back(c);
        } else if (key == "POINTS") {
            iss >> pointsCount;
        } else if (key == "DATA") {
            iss >> dataMode;
            break;
        }
    }

    if (fields.empty()) { err = "Invalid PCD header."; return false; }
    if (counts.size() != fields.size()) counts.assign(fields.size(), 1);
    if (sizes.size() != fields.size()) sizes.assign(fields.size(), 4);
    if (types.size() != fields.size()) types.assign(fields.size(), "F");

    int ix = -1, iy = -1, iz = -1, irgb = -1, irgba = -1;
    std::vector<size_t> offsets(fields.size(), 0);
    size_t stride = 0;
    for (size_t i = 0; i < fields.size(); ++i) {
        offsets[i] = stride;
        stride += static_cast<size_t>(sizes[i]) * static_cast<size_t>(counts[i]);
        if (fields[i] == "x") ix = static_cast<int>(i);
        else if (fields[i] == "y") iy = static_cast<int>(i);
        else if (fields[i] == "z") iz = static_cast<int>(i);
        else if (fields[i] == "rgb") irgb = static_cast<int>(i);
        else if (fields[i] == "rgba") irgba = static_cast<int>(i);
    }
    if (ix < 0 || iy < 0 || iz < 0) {
        err = "PCD missing x/y/z fields.";
        return false;
    }

    if (dataMode == "binary") {
        std::vector<uint8_t> buf(pointsCount * stride);
        if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
            err = "Truncated binary PCD data.";
            return false;
        }
        auto readF = [&](size_t p, int fi) -> float {
            const uint8_t* ptr = buf.data() + p * stride + offsets[fi];
            if (types[fi] == "F" && sizes[fi] == 4) { float v; std::memcpy(&v, ptr, 4); return v; }
            if (types[fi] == "F" && sizes[fi] == 8) { double v; std::memcpy(&v, ptr, 8); return static_cast<float>(v); }
            return 0.0f;
        };
        scene.points.resize(pointsCount);
        for (size_t p = 0; p < pointsCount; ++p) {
            PointVertex& pt = scene.points[p];
            pt.pos[0] = readF(p, ix);
            pt.pos[1] = readF(p, iy);
            pt.pos[2] = readF(p, iz);
            pt.color[0] = 210; pt.color[1] = 220; pt.color[2] = 235; pt.color[3] = 255;
            int cIdx = (irgb >= 0) ? irgb : irgba;
            if (cIdx >= 0) {
                uint32_t packed = 0;
                std::memcpy(&packed, buf.data() + p * stride + offsets[cIdx], 4);
                pt.color[0] = (packed >> 16) & 0xFFu;
                pt.color[1] = (packed >> 8)  & 0xFFu;
                pt.color[2] = packed & 0xFFu;
            }
        }
    } else if (dataMode == "ascii") {
        scene.points.reserve(pointsCount);
        while (std::getline(ifs, line)) {
            if (line.empty()) continue;
            std::istringstream iss(line);
            std::vector<double> vals;
            double v;
            while (iss >> v) vals.push_back(v);
            if (vals.size() < 3) continue;
            PointVertex pt{};
            pt.pos[0] = static_cast<float>(vals[ix]);
            pt.pos[1] = static_cast<float>(vals[iy]);
            pt.pos[2] = static_cast<float>(vals[iz]);
            pt.color[0] = 210; pt.color[1] = 220; pt.color[2] = 235; pt.color[3] = 255;
            int cIdx = (irgb >= 0) ? irgb : irgba;
            if (cIdx >= 0 && static_cast<size_t>(cIdx) < vals.size()) {
                uint32_t packed = 0;
                if (types[cIdx] == "F") {
                    float f = static_cast<float>(vals[cIdx]);
                    std::memcpy(&packed, &f, 4);
                } else {
                    packed = static_cast<uint32_t>(vals[cIdx]);
                }
                pt.color[0] = (packed >> 16) & 0xFFu;
                pt.color[1] = (packed >> 8)  & 0xFFu;
                pt.color[2] = packed & 0xFFu;
            }
            scene.points.push_back(pt);
        }
    } else {
        err = "Unsupported PCD DATA mode: " + dataMode + " (use ascii or binary).";
        return false;
    }

    if (scene.points.empty()) { err = "No points in PCD file."; return false; }
    scene.formatName = "PCD";
    return true;
}

// 3. .las (ASPRS LAS 1.0 - 1.4 uncompressed)
bool loadLas(const std::string& path, ViewerScene& scene, std::string& err) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) { err = "Cannot open LAS file."; return false; }
    std::streamsize sz = ifs.tellg();
    if (sz < 227) { err = "Invalid LAS header."; return false; }

    std::vector<uint8_t> data(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(data.data()), sz);

    if (std::memcmp(data.data(), "LASF", 4) != 0) {
        err = "Invalid LAS signature.";
        return false;
    }

    uint32_t offsetToPoints = 0;
    uint8_t pointFormat = 0;
    uint16_t pointRecordLen = 0;
    uint32_t legacyCount = 0;
    std::memcpy(&offsetToPoints, data.data() + 96, 4);
    pointFormat = data[104];
    std::memcpy(&pointRecordLen, data.data() + 105, 2);
    std::memcpy(&legacyCount, data.data() + 107, 4);

    if (pointFormat >= 128) {
        err = "LAZ compressed point format is not supported (uncompressed LAS is supported).";
        return false;
    }

    double xScale, yScale, zScale, xOff, yOff, zOff;
    std::memcpy(&xScale, data.data() + 131, 8);
    std::memcpy(&yScale, data.data() + 139, 8);
    std::memcpy(&zScale, data.data() + 147, 8);
    std::memcpy(&xOff,   data.data() + 155, 8);
    std::memcpy(&yOff,   data.data() + 163, 8);
    std::memcpy(&zOff,   data.data() + 171, 8);

    uint64_t numPoints = legacyCount;
    uint8_t verMinor = data[25];
    if (verMinor >= 4 && sz >= 255) {
        uint64_t extCount = 0;
        std::memcpy(&extCount, data.data() + 247, 8);
        if (extCount > 0) numPoints = extCount;
    }

    if (pointRecordLen < 12 || offsetToPoints >= data.size()) {
        err = "Invalid LAS point record layout.";
        return false;
    }

    size_t maxPoints = (data.size() - offsetToPoints) / pointRecordLen;
    size_t count = std::min<size_t>(numPoints, maxPoints);
    if (count == 0) { err = "No points in LAS file."; return false; }

    int rgbOffset = -1;
    if (pointFormat == 2) rgbOffset = 20;
    else if (pointFormat == 3 || pointFormat == 5) rgbOffset = 28;
    else if (pointFormat == 7 || pointFormat == 8 || pointFormat == 10) rgbOffset = 30;

    scene.points.resize(count);
    // Center around first point to preserve float32 precision for georeferenced UTM coordinates
    double cx = 0, cy = 0, cz = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* rec = data.data() + offsetToPoints + i * pointRecordLen;
        int32_t ix, iy, iz;
        std::memcpy(&ix, rec + 0, 4);
        std::memcpy(&iy, rec + 4, 4);
        std::memcpy(&iz, rec + 8, 4);
        double wx = ix * xScale + xOff;
        double wy = iy * yScale + yOff;
        double wz = iz * zScale + zOff;
        if (i == 0) { cx = wx; cy = wy; cz = wz; }

        PointVertex& pt = scene.points[i];
        // LAS is typically Z-up -> convert to Y-up (x, z, -y)
        pt.pos[0] = static_cast<float>(wx - cx);
        pt.pos[1] = static_cast<float>(wz - cz);
        pt.pos[2] = static_cast<float>(-(wy - cy));
        pt.color[0] = 210; pt.color[1] = 220; pt.color[2] = 235; pt.color[3] = 255;

        if (rgbOffset >= 0 && rgbOffset + 6 <= pointRecordLen) {
            uint16_t r, g, b;
            std::memcpy(&r, rec + rgbOffset + 0, 2);
            std::memcpy(&g, rec + rgbOffset + 2, 2);
            std::memcpy(&b, rec + rgbOffset + 4, 2);
            pt.color[0] = static_cast<unsigned char>(r >> 8);
            pt.color[1] = static_cast<unsigned char>(g >> 8);
            pt.color[2] = static_cast<unsigned char>(b >> 8);
        }
    }

    scene.formatName = "LAS";
    return true;
}

// 4. Point-cloud .ply (fallback when PLY has 0 faces)
bool loadPointPly(const std::string& path, ViewerScene& scene, std::string& err) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) { err = "Cannot open PLY file."; return false; }

    struct Prop { std::string name, type; size_t sz, off; };
    auto typeSize = [](const std::string& t) -> size_t {
        if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
        if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
        if (t == "double" || t == "float64") return 8;
        return 4;
    };

    std::string line;
    bool isBinary = false;
    bool inVertex = false;
    size_t vCount = 0;
    size_t stride = 0;
    std::vector<Prop> props;

    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "end_header") break;
        std::istringstream iss(line);
        std::string tok; iss >> tok;
        if (tok == "format") {
            std::string fmt; iss >> fmt;
            if (fmt == "binary_little_endian") isBinary = true;
            else if (fmt != "ascii") { err = "Unsupported PLY format."; return false; }
        } else if (tok == "element") {
            std::string name; size_t cnt = 0; iss >> name >> cnt;
            inVertex = (name == "vertex");
            if (inVertex) vCount = cnt;
        } else if (tok == "property" && inVertex) {
            std::string t, n; iss >> t >> n;
            size_t sz = typeSize(t);
            props.push_back({n, t, sz, stride});
            stride += sz;
        }
    }
    if (vCount == 0 || props.empty()) { err = "Empty PLY."; return false; }

    std::unordered_map<std::string, int> pmap;
    for (size_t i = 0; i < props.size(); ++i) pmap[props[i].name] = static_cast<int>(i);
    auto idx = [&](const std::string& k) -> int { auto it = pmap.find(k); return it != pmap.end() ? it->second : -1; };

    int ix = idx("x"), iy = idx("y"), iz = idx("z");
    int ir = (idx("red") >= 0) ? idx("red") : idx("r");
    int ig = (idx("green") >= 0) ? idx("green") : idx("g");
    int ib = (idx("blue") >= 0) ? idx("blue") : idx("b");
    if (ix < 0 || iy < 0 || iz < 0) { err = "PLY missing x/y/z."; return false; }

    scene.points.resize(vCount);
    if (isBinary) {
        std::vector<uint8_t> buf(vCount * stride);
        if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
            err = "Truncated binary PLY."; return false;
        }
        auto rdF = [&](size_t v, int pi) -> float {
            const uint8_t* p = buf.data() + v * stride + props[pi].off;
            if (props[pi].type == "double" || props[pi].type == "float64") { double d; std::memcpy(&d, p, 8); return static_cast<float>(d); }
            float f; std::memcpy(&f, p, 4); return f;
        };
        auto rdC = [&](size_t v, int pi) -> unsigned char {
            if (pi < 0) return 220;
            const uint8_t* p = buf.data() + v * stride + props[pi].off;
            if (props[pi].sz == 1) return *p;
            float f = rdF(v, pi);
            return static_cast<unsigned char>(std::clamp(f <= 1.0f ? f * 255.0f : f, 0.0f, 255.0f));
        };
        for (size_t v = 0; v < vCount; ++v) {
            scene.points[v] = {{rdF(v, ix), rdF(v, iy), rdF(v, iz)}, {rdC(v, ir), rdC(v, ig), rdC(v, ib), 255}};
        }
    } else {
        std::vector<double> row(props.size(), 0.0);
        for (size_t v = 0; v < vCount; ++v) {
            if (!std::getline(ifs, line)) break;
            std::istringstream iss(line);
            for (size_t k = 0; k < props.size(); ++k) iss >> row[k];
            auto c = [&](int pi) -> unsigned char {
                if (pi < 0) return 220;
                double val = row[pi];
                if (props[pi].type == "float" || props[pi].type == "float32" || val <= 1.0) val *= 255.0;
                return static_cast<unsigned char>(std::clamp(val, 0.0, 255.0));
            };
            scene.points[v] = {{static_cast<float>(row[ix]), static_cast<float>(row[iy]), static_cast<float>(row[iz])},
                               {c(ir), c(ig), c(ib), 255}};
        }
    }

    scene.formatName = "PLY (PTS)";
    return true;
}

} // namespace

bool loadPointCloudScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    outScene.filePath = path;
    bool ok = false;
    if (ext == ".xyz" || ext == ".pts" || ext == ".asc") {
        ok = loadAsciiPoints(path, ext, outScene, outError);
    } else if (ext == ".pcd") {
        ok = loadPcd(path, outScene, outError);
    } else if (ext == ".las" || ext == ".laz") {
        ok = loadLas(path, outScene, outError);
    } else if (ext == ".ply") {
        ok = loadPointPly(path, outScene, outError);
    } else {
        outError = "Unsupported point cloud extension: " + ext;
        return false;
    }

    if (ok) {
        computePointBounds(outScene);
    }
    return ok;
}
