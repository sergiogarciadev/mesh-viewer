#include "extra_loaders.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_set>
#include <vector>

namespace {

Matrix matMulExtra(const Matrix& a, const Matrix& b) {
    Matrix r{};
    r.m0  = a.m0*b.m0  + a.m4*b.m1  + a.m8*b.m2   + a.m12*b.m3;
    r.m4  = a.m0*b.m4  + a.m4*b.m5  + a.m8*b.m6   + a.m12*b.m7;
    r.m8  = a.m0*b.m8  + a.m4*b.m9  + a.m8*b.m10  + a.m12*b.m11;
    r.m12 = a.m0*b.m12 + a.m4*b.m13 + a.m8*b.m14  + a.m12*b.m15;
    r.m1  = a.m1*b.m0  + a.m5*b.m1  + a.m9*b.m2   + a.m13*b.m3;
    r.m5  = a.m1*b.m4  + a.m5*b.m5  + a.m9*b.m6   + a.m13*b.m7;
    r.m9  = a.m1*b.m8  + a.m5*b.m9  + a.m9*b.m10  + a.m13*b.m11;
    r.m13 = a.m1*b.m12 + a.m5*b.m13 + a.m9*b.m14  + a.m13*b.m15;
    r.m2  = a.m2*b.m0  + a.m6*b.m1  + a.m10*b.m2  + a.m14*b.m3;
    r.m6  = a.m2*b.m4  + a.m6*b.m5  + a.m10*b.m6  + a.m14*b.m7;
    r.m10 = a.m2*b.m8  + a.m6*b.m9  + a.m10*b.m10 + a.m14*b.m11;
    r.m14 = a.m2*b.m12 + a.m6*b.m13 + a.m10*b.m14 + a.m14*b.m15;
    r.m3  = a.m3*b.m0  + a.m7*b.m1  + a.m11*b.m2  + a.m15*b.m3;
    r.m7  = a.m3*b.m4  + a.m7*b.m5  + a.m11*b.m6  + a.m15*b.m7;
    r.m11 = a.m3*b.m8  + a.m7*b.m9  + a.m11*b.m10 + a.m15*b.m11;
    r.m15 = a.m3*b.m12 + a.m7*b.m13 + a.m11*b.m14 + a.m15*b.m15;
    return r;
}

Vector3 xformPos(const Matrix& m, Vector3 v) {
    return {
        m.m0 * v.x + m.m4 * v.y + m.m8  * v.z + m.m12,
        m.m1 * v.x + m.m5 * v.y + m.m9  * v.z + m.m13,
        m.m2 * v.x + m.m6 * v.y + m.m10 * v.z + m.m14
    };
}

// ============================================================
// VRML97 / VRML 2.0 Parser (.wrl, .vrml)
// ============================================================

struct VrmlTri {
    Vector3 p[3];
    Vector3 n;
    Color c;
};

struct VrmlLexer {
    std::vector<std::string> tokens;
    size_t pos = 0;

    explicit VrmlLexer(const std::string& src) {
        size_t i = 0, n = src.size();
        while (i < n) {
            char ch = src[i];
            if (std::isspace(static_cast<unsigned char>(ch)) || ch == ',') {
                ++i;
            } else if (ch == '#') {
                while (i < n && src[i] != '\n') ++i;
            } else if (ch == '"') {
                size_t start = ++i;
                while (i < n && src[i] != '"') {
                    if (src[i] == '\\' && i + 1 < n) i += 2;
                    else ++i;
                }
                tokens.push_back(src.substr(start, i - start));
                if (i < n) ++i;
            } else if (ch == '{' || ch == '}' || ch == '[' || ch == ']') {
                tokens.emplace_back(1, ch);
                ++i;
            } else {
                size_t start = i;
                while (i < n) {
                    char c = src[i];
                    if (std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == '#' ||
                        c == '{' || c == '}' || c == '[' || c == ']' || c == '"') break;
                    ++i;
                }
                tokens.push_back(src.substr(start, i - start));
            }
        }
    }

    bool eof() const { return pos >= tokens.size(); }
    const std::string& peek() const {
        static const std::string empty;
        return eof() ? empty : tokens[pos];
    }
    std::string next() { return eof() ? std::string() : tokens[pos++]; }
    float nextFloat() {
        if (eof()) return 0.0f;
        try { return std::stof(next()); } catch (...) { return 0.0f; }
    }
    int nextInt() {
        if (eof()) return 0;
        try { return std::stoi(next()); } catch (...) { return 0; }
    }
    void skipBlock(const std::string& openTok, const std::string& closeTok) {
        if (peek() != openTok) return;
        next();
        int depth = 1;
        while (!eof() && depth > 0) {
            std::string t = next();
            if (t == openTok) depth++;
            else if (t == closeTok) depth--;
        }
    }
};

struct VrmlGeomContext {
    std::vector<Vector3> coords;
    std::vector<Color> colors;
    Color shapeColor{210, 215, 225, 255};
};

void parseVrmlNode(VrmlLexer& lex, const Matrix& parentXform, std::vector<VrmlTri>& outTris, VrmlGeomContext& ctx) {
    if (lex.eof()) return;
    std::string type = lex.next();
    if (type == "DEF") {
        lex.next(); // def name
        if (lex.eof()) return;
        type = lex.next();
    } else if (type == "USE") {
        lex.next();
        return;
    }

    if (lex.peek() != "{") return;
    lex.next(); // consume '{'

    Vector3 tr{0, 0, 0};
    Vector3 rotAxis{0, 1, 0};
    float rotAngle = 0.0f;
    Vector3 scl{1, 1, 1};
    bool hasTransform = (type == "Transform");

    std::vector<int> coordIndices;
    std::vector<int> colorIndices;
    bool colorPerVertex = true;
    (void)colorPerVertex;

    VrmlGeomContext localShapeCtx;
    VrmlGeomContext& activeCtx = (type == "Shape") ? localShapeCtx : ctx;
    if (type == "Shape") {
        localShapeCtx.shapeColor = ctx.shapeColor;
    }

    auto currentXform = [&]() -> Matrix {
        if (!hasTransform) return parentXform;
        Matrix m = matMulExtra(
            MatrixTranslate(tr.x, tr.y, tr.z),
            matMulExtra(MatrixRotate(rotAxis, rotAngle), MatrixScale(scl.x, scl.y, scl.z))
        );
        return matMulExtra(parentXform, m);
    };

    while (!lex.eof() && lex.peek() != "}") {
        std::string field = lex.next();
        if (field == "translation" && hasTransform) {
            tr.x = lex.nextFloat(); tr.y = lex.nextFloat(); tr.z = lex.nextFloat();
        } else if (field == "rotation" && hasTransform) {
            rotAxis.x = lex.nextFloat(); rotAxis.y = lex.nextFloat(); rotAxis.z = lex.nextFloat();
            rotAngle = lex.nextFloat();
        } else if (field == "scale" && hasTransform) {
            scl.x = lex.nextFloat(); scl.y = lex.nextFloat(); scl.z = lex.nextFloat();
        } else if (field == "diffuseColor" && type == "Material") {
            float r = std::clamp(lex.nextFloat(), 0.0f, 1.0f);
            float g = std::clamp(lex.nextFloat(), 0.0f, 1.0f);
            float b = std::clamp(lex.nextFloat(), 0.0f, 1.0f);
            activeCtx.shapeColor = {
                static_cast<unsigned char>(r * 255.0f),
                static_cast<unsigned char>(g * 255.0f),
                static_cast<unsigned char>(b * 255.0f),
                255
            };
        } else if (field == "point" && type == "Coordinate") {
            if (lex.peek() == "[") {
                lex.next();
                while (!lex.eof() && lex.peek() != "]") {
                    float x = lex.nextFloat();
                    float y = lex.nextFloat();
                    float z = lex.nextFloat();
                    activeCtx.coords.push_back({x, y, z});
                }
                if (lex.peek() == "]") lex.next();
            }
        } else if (field == "coordIndex" && type == "IndexedFaceSet") {
            if (lex.peek() == "[") {
                lex.next();
                while (!lex.eof() && lex.peek() != "]") {
                    coordIndices.push_back(lex.nextInt());
                }
                if (lex.peek() == "]") lex.next();
            }
        } else if (field == "color" && type == "Color") {
            if (lex.peek() == "[") {
                lex.next();
                while (!lex.eof() && lex.peek() != "]") {
                    float r = std::clamp(lex.nextFloat(), 0.0f, 1.0f);
                    float g = std::clamp(lex.nextFloat(), 0.0f, 1.0f);
                    float b = std::clamp(lex.nextFloat(), 0.0f, 1.0f);
                    activeCtx.colors.push_back({
                        static_cast<unsigned char>(r * 255.0f),
                        static_cast<unsigned char>(g * 255.0f),
                        static_cast<unsigned char>(b * 255.0f),
                        255
                    });
                }
                if (lex.peek() == "]") lex.next();
            }
        } else if (field == "colorIndex" && type == "IndexedFaceSet") {
            if (lex.peek() == "[") {
                lex.next();
                while (!lex.eof() && lex.peek() != "]") {
                    colorIndices.push_back(lex.nextInt());
                }
                if (lex.peek() == "]") lex.next();
            }
        } else if (field == "colorPerVertex") {
            std::string b = lex.next();
            colorPerVertex = (b != "FALSE");
        } else if (field == "children" || field == "appearance" || field == "material" ||
                   field == "geometry" || field == "coord" || field == "color") {
            if (lex.peek() == "[") {
                lex.next();
                Matrix xf = currentXform();
                while (!lex.eof() && lex.peek() != "]") {
                    parseVrmlNode(lex, xf, outTris, activeCtx);
                }
                if (lex.peek() == "]") lex.next();
            } else {
                parseVrmlNode(lex, currentXform(), outTris, activeCtx);
            }
        } else {
            // Skip unknown field value
            if (lex.peek() == "{") lex.skipBlock("{", "}");
            else if (lex.peek() == "[") lex.skipBlock("[", "]");
        }
    }
    if (lex.peek() == "}") lex.next();

    if (type == "IndexedFaceSet" && !activeCtx.coords.empty() && !coordIndices.empty()) {
        std::vector<int> face;
        for (size_t i = 0; i <= coordIndices.size(); ++i) {
            int idx = (i < coordIndices.size()) ? coordIndices[i] : -1;
            if (idx < 0) {
                if (face.size() >= 3) {
                    for (size_t k = 1; k + 1 < face.size(); ++k) {
                        int i0 = face[0], i1 = face[k], i2 = face[k + 1];
                        if (i0 < 0 || i1 < 0 || i2 < 0 ||
                            static_cast<size_t>(i0) >= activeCtx.coords.size() ||
                            static_cast<size_t>(i1) >= activeCtx.coords.size() ||
                            static_cast<size_t>(i2) >= activeCtx.coords.size()) continue;
                        Vector3 p0 = xformPos(parentXform, activeCtx.coords[i0]);
                        Vector3 p1 = xformPos(parentXform, activeCtx.coords[i1]);
                        Vector3 p2 = xformPos(parentXform, activeCtx.coords[i2]);
                        Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p1, p0), Vector3Subtract(p2, p0)));
                        if (Vector3Length(n) < 1e-6f) n = {0, 1, 0};
                        outTris.push_back({{p0, p1, p2}, n, activeCtx.shapeColor});
                    }
                }
                face.clear();
            } else {
                face.push_back(idx);
            }
        }
    }
}

void buildMeshPartsFromTris(const std::vector<VrmlTri>& tris, ViewerScene& outScene) {
    MaterialData md{};
    md.raylibMat = LoadMaterialDefault();
    md.baseColor = WHITE;
    md.raylibMat.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    outScene.materials.push_back(md);

    outScene.nodes.emplace_back();
    outScene.nodes[0].globalTransform = MatrixIdentity();

    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};

    const size_t maxTrisPerChunk = 20000;
    for (size_t offset = 0; offset < tris.size(); offset += maxTrisPerChunk) {
        size_t tCount = std::min(maxTrisPerChunk, tris.size() - offset);
        int vCount = static_cast<int>(tCount * 3);

        Mesh rMesh{};
        rMesh.vertexCount = vCount;
        rMesh.triangleCount = static_cast<int>(tCount);
        rMesh.vertices = static_cast<float*>(MemAlloc(vCount * 3 * sizeof(float)));
        rMesh.normals = static_cast<float*>(MemAlloc(vCount * 3 * sizeof(float)));
        rMesh.texcoords = static_cast<float*>(MemAlloc(vCount * 2 * sizeof(float)));
        rMesh.colors = static_cast<unsigned char*>(MemAlloc(vCount * 4 * sizeof(unsigned char)));
        rMesh.indices = static_cast<unsigned short*>(MemAlloc(vCount * sizeof(unsigned short)));

        for (size_t t = 0; t < tCount; ++t) {
            const VrmlTri& tri = tris[offset + t];
            for (int k = 0; k < 3; ++k) {
                int v = static_cast<int>(t * 3 + k);
                Vector3 p = tri.p[k];
                rMesh.vertices[v * 3 + 0] = p.x;
                rMesh.vertices[v * 3 + 1] = p.y;
                rMesh.vertices[v * 3 + 2] = p.z;
                rMesh.normals[v * 3 + 0] = tri.n.x;
                rMesh.normals[v * 3 + 1] = tri.n.y;
                rMesh.normals[v * 3 + 2] = tri.n.z;
                rMesh.texcoords[v * 2 + 0] = 0.0f;
                rMesh.texcoords[v * 2 + 1] = 0.0f;
                rMesh.colors[v * 4 + 0] = tri.c.r;
                rMesh.colors[v * 4 + 1] = tri.c.g;
                rMesh.colors[v * 4 + 2] = tri.c.b;
                rMesh.colors[v * 4 + 3] = tri.c.a;
                rMesh.indices[v] = static_cast<unsigned short>(v);

                bMin.x = std::min(bMin.x, p.x); bMin.y = std::min(bMin.y, p.y); bMin.z = std::min(bMin.z, p.z);
                bMax.x = std::max(bMax.x, p.x); bMax.y = std::max(bMax.y, p.y); bMax.z = std::max(bMax.z, p.z);
            }
        }

        UploadMesh(&rMesh, false);
        MeshPart part;
        part.raylibMesh = rMesh;
        part.materialIndex = 0;
        part.nodeIndex = 0;
        outScene.totalVertices += vCount;
        outScene.totalTriangles += tCount;
        outScene.meshes.push_back(std::move(part));
    }

    outScene.bounds = {bMin, bMax};
    outScene.hasBounds = true;
}

// Default MagicaVoxel 256-color palette (subset/standard fallback)
const uint32_t kDefaultVoxPalette[256] = {
    0x00000000, 0xffffffff, 0xffccffff, 0xff99ffff, 0xff66ffff, 0xff33ffff, 0xff00ffff, 0xffffccff,
    0xffccccff, 0xff99ccff, 0xff66ccff, 0xff33ccff, 0xff00ccff, 0xffff99ff, 0xffcc99ff, 0xff9999ff,
    0xff6699ff, 0xff3399ff, 0xff0099ff, 0xffff66ff, 0xffcc66ff, 0xff9966ff, 0xff6666ff, 0xff3366ff,
    0xff0066ff, 0xffff33ff, 0xffcc33ff, 0xff9933ff, 0xff6633ff, 0xff3333ff, 0xff0033ff, 0xffff00ff,
    0xffcc00ff, 0xff9900ff, 0xff6600ff, 0xff3300ff, 0xff0000ff, 0xffffffcc, 0xffccffcc, 0xff99ffcc,
    0xff66ffcc, 0xff33ffcc, 0xff00ffcc, 0xffffcccc, 0xffcccccc, 0xff99cccc, 0xff66cccc, 0xff33cccc,
    0xff00cccc, 0xffff99cc, 0xffcc99cc, 0xff9999cc, 0xff6699cc, 0xff3399cc, 0xff0099cc, 0xffff66cc,
    0xffcc66cc, 0xff9966cc, 0xff6666cc, 0xff3366cc, 0xff0066cc, 0xffff33cc, 0xffcc33cc, 0xff9933cc
};

} // namespace

bool loadVrmlScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        outError = "Cannot open VRML file: " + path;
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string content = ss.str();

    VrmlLexer lex(content);
    std::vector<VrmlTri> tris;
    while (!lex.eof()) {
        std::string tok = lex.peek();
        if (tok == "Transform" || tok == "Group" || tok == "Shape" || tok == "DEF") {
            VrmlGeomContext rootCtx;
            parseVrmlNode(lex, MatrixIdentity(), tris, rootCtx);
        } else {
            lex.next();
        }
    }

    if (tris.empty()) {
        outError = "No IndexedFaceSet geometry found in VRML file.";
        return false;
    }

    outScene.filePath = path;
    outScene.formatName = "VRML";
    buildMeshPartsFromTris(tris, outScene);
    return true;
}

bool loadVoxScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        outError = "Cannot open VOX file: " + path;
        return false;
    }
    std::streamsize sz = ifs.tellg();
    if (sz < 8) {
        outError = "Invalid VOX file.";
        return false;
    }
    std::vector<uint8_t> data(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(data.data()), sz);

    if (std::memcmp(data.data(), "VOX ", 4) != 0) {
        outError = "Invalid VOX magic header.";
        return false;
    }

    struct Voxel { uint8_t x, y, z, ci; };
    std::vector<Voxel> voxels;
    uint32_t sizeX = 0, sizeY = 0, sizeZ = 0;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) {
        palette[i] = (i < 64) ? kDefaultVoxPalette[i] : 0xFFB4B4B4u;
    }

    size_t cursor = 8;
    while (cursor + 12 <= data.size()) {
        char id[5] = {0};
        std::memcpy(id, data.data() + cursor, 4);
        uint32_t contentSize = 0, childrenSize = 0;
        std::memcpy(&contentSize, data.data() + cursor + 4, 4);
        std::memcpy(&childrenSize, data.data() + cursor + 8, 4);
        cursor += 12;

        if (std::strcmp(id, "MAIN") == 0) {
            cursor += contentSize;
            continue;
        }
        if (cursor + contentSize > data.size()) break;

        if (std::strcmp(id, "SIZE") == 0 && contentSize >= 12) {
            std::memcpy(&sizeX, data.data() + cursor + 0, 4);
            std::memcpy(&sizeY, data.data() + cursor + 4, 4);
            std::memcpy(&sizeZ, data.data() + cursor + 8, 4);
        } else if (std::strcmp(id, "XYZI") == 0 && contentSize >= 4 && voxels.empty()) {
            uint32_t numVoxels = 0;
            std::memcpy(&numVoxels, data.data() + cursor, 4);
            size_t avail = std::min<size_t>(numVoxels, (contentSize - 4) / 4);
            voxels.resize(avail);
            for (size_t i = 0; i < avail; ++i) {
                const uint8_t* p = data.data() + cursor + 4 + i * 4;
                voxels[i] = {p[0], p[1], p[2], p[3]};
            }
        } else if (std::strcmp(id, "RGBA") == 0 && contentSize >= 1024) {
            for (int i = 0; i < 255; ++i) {
                uint32_t col = 0;
                std::memcpy(&col, data.data() + cursor + i * 4, 4);
                palette[i + 1] = col;
            }
        }
        cursor += contentSize;
    }

    if (voxels.empty()) {
        outError = "No voxel data found in VOX file.";
        return false;
    }

    auto packKey = [](int x, int y, int z) -> uint32_t {
        return (static_cast<uint32_t>(x & 0x3FF)) |
               (static_cast<uint32_t>(y & 0x3FF) << 10) |
               (static_cast<uint32_t>(z & 0x3FF) << 20);
    };
    std::unordered_set<uint32_t> occ;
    occ.reserve(voxels.size() * 2);
    for (const auto& vx : voxels) {
        occ.insert(packKey(vx.x, vx.y, vx.z));
    }

    // MagicaVoxel is Z-up; convert to Y-up: (x, z, -y)
    static const int dirs[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };
    static const float faceQuads[6][4][3] = {
        {{1,0,0}, {1,1,0}, {1,1,1}, {1,0,1}}, // +X
        {{0,0,1}, {0,1,1}, {0,1,0}, {0,0,0}}, // -X
        {{0,1,0}, {0,1,1}, {1,1,1}, {1,1,0}}, // +Y
        {{0,0,1}, {0,0,0}, {1,0,0}, {1,0,1}}, // -Y
        {{0,0,1}, {1,0,1}, {1,1,1}, {0,1,1}}, // +Z
        {{1,0,0}, {0,0,0}, {0,1,0}, {1,1,0}}  // -Z
    };

    float cx = sizeX * 0.5f;
    float cy = sizeY * 0.5f;
    std::vector<VrmlTri> tris;
    tris.reserve(voxels.size() * 4);

    for (const auto& vx : voxels) {
        uint32_t rgba = palette[vx.ci];
        Color col{
            static_cast<unsigned char>(rgba & 0xFFu),
            static_cast<unsigned char>((rgba >> 8) & 0xFFu),
            static_cast<unsigned char>((rgba >> 16) & 0xFFu),
            255
        };

        for (int f = 0; f < 6; ++f) {
            int nx = vx.x + dirs[f][0];
            int ny = vx.y + dirs[f][1];
            int nz = vx.z + dirs[f][2];
            if (nx >= 0 && ny >= 0 && nz >= 0 && occ.count(packKey(nx, ny, nz))) {
                continue;
            }
            Vector3 q[4];
            for (int k = 0; k < 4; ++k) {
                float wx = (vx.x + faceQuads[f][k][0] - cx) * 0.1f;
                float wy = (vx.z + faceQuads[f][k][2]) * 0.1f;
                float wz = -(vx.y + faceQuads[f][k][1] - cy) * 0.1f;
                q[k] = {wx, wy, wz};
            }
            Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(q[1], q[0]), Vector3Subtract(q[2], q[0])));
            tris.push_back({{q[0], q[1], q[2]}, n, col});
            tris.push_back({{q[0], q[2], q[3]}, n, col});
        }
    }

    outScene.filePath = path;
    outScene.formatName = "VOX";
    buildMeshPartsFromTris(tris, outScene);
    return true;
}
