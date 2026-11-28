#include "mesh_loader.hpp"

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/config.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

Matrix aiToRaylibMatrix(const aiMatrix4x4& m) {
    Matrix out{};
    out.m0 = m.a1; out.m4 = m.a2; out.m8  = m.a3; out.m12 = m.a4;
    out.m1 = m.b1; out.m5 = m.b2; out.m9  = m.b3; out.m13 = m.b4;
    out.m2 = m.c1; out.m6 = m.c2; out.m10 = m.c3; out.m14 = m.c4;
    out.m3 = m.d1; out.m7 = m.d2; out.m11 = m.d3; out.m15 = m.d4;
    return out;
}

Matrix matMul(const Matrix& a, const Matrix& b) {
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

Vector3 transformPos(const Matrix& m, Vector3 v) {
    return {
        m.m0 * v.x + m.m4 * v.y + m.m8  * v.z + m.m12,
        m.m1 * v.x + m.m5 * v.y + m.m9  * v.z + m.m13,
        m.m2 * v.x + m.m6 * v.y + m.m10 * v.z + m.m14
    };
}

Vector3 transformDir(const Matrix& m, Vector3 v) {
    return {
        m.m0 * v.x + m.m4 * v.y + m.m8  * v.z,
        m.m1 * v.x + m.m5 * v.y + m.m9  * v.z,
        m.m2 * v.x + m.m6 * v.y + m.m10 * v.z
    };
}

Matrix composeTRS(Vector3 pos, Quaternion rot, Vector3 scale) {
    Matrix t = MatrixTranslate(pos.x, pos.y, pos.z);
    Matrix r = QuaternionToMatrix(rot);
    Matrix s = MatrixScale(scale.x, scale.y, scale.z);
    return matMul(t, matMul(r, s));
}

int buildNodeHierarchy(
    const aiNode* node,
    int parentIdx,
    ViewerScene& scene,
    std::unordered_map<const aiNode*, int>& nodePtrMap,
    std::unordered_map<std::string, int>& nodeNameMap
) {
    int idx = static_cast<int>(scene.nodes.size());
    scene.nodes.emplace_back();
    SceneNode& sn = scene.nodes[idx];
    sn.name = node->mName.C_Str();
    sn.parentIndex = parentIdx;
    sn.localTransform = aiToRaylibMatrix(node->mTransformation);
    sn.globalTransform = (parentIdx >= 0)
        ? matMul(scene.nodes[parentIdx].globalTransform, sn.localTransform)
        : sn.localTransform;

    nodePtrMap[node] = idx;
    if (!sn.name.empty() && nodeNameMap.find(sn.name) == nodeNameMap.end()) {
        nodeNameMap[sn.name] = idx;
    }

    for (unsigned int i = 0; i < node->mNumChildren; ++i) {
        int childIdx = buildNodeHierarchy(node->mChildren[i], idx, scene, nodePtrMap, nodeNameMap);
        scene.nodes[idx].children.push_back(childIdx);
    }
    return idx;
}

Texture2D loadEmbeddedTexture(const aiTexture* tex) {
    if (!tex) return Texture2D{};
    if (tex->mHeight == 0) {
        std::string ext = ".";
        if (tex->achFormatHint[0] != '\0') {
            ext += tex->achFormatHint;
        } else {
            ext += "png";
        }
        Image img = LoadImageFromMemory(
            ext.c_str(),
            reinterpret_cast<const unsigned char*>(tex->pcData),
            static_cast<int>(tex->mWidth)
        );
        if (img.data) {
            Texture2D t = LoadTextureFromImage(img);
            UnloadImage(img);
            return t;
        }
    } else {
        int w = static_cast<int>(tex->mWidth);
        int h = static_cast<int>(tex->mHeight);
        unsigned char* rgba = static_cast<unsigned char*>(MemAlloc(w * h * 4));
        for (int i = 0; i < w * h; ++i) {
            rgba[i * 4 + 0] = tex->pcData[i].r;
            rgba[i * 4 + 1] = tex->pcData[i].g;
            rgba[i * 4 + 2] = tex->pcData[i].b;
            rgba[i * 4 + 3] = tex->pcData[i].a;
        }
        Image img{};
        img.data = rgba;
        img.width = w;
        img.height = h;
        img.mipmaps = 1;
        img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
        Texture2D t = LoadTextureFromImage(img);
        UnloadImage(img);
        return t;
    }
    return Texture2D{};
}

Vector3 interpVec3(const std::vector<std::pair<double, Vector3>>& keys, double t, Vector3 fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().first) return keys.front().second;
    if (t >= keys.back().first) return keys.back().second;

    auto it = std::upper_bound(
        keys.begin(), keys.end(), t,
        [](double val, const std::pair<double, Vector3>& k) { return val < k.first; }
    );
    size_t i1 = static_cast<size_t>(std::distance(keys.begin(), it));
    size_t i0 = i1 - 1;
    double dt = keys[i1].first - keys[i0].first;
    float alpha = (dt > 1e-9) ? static_cast<float>((t - keys[i0].first) / dt) : 0.0f;
    return Vector3Lerp(keys[i0].second, keys[i1].second, alpha);
}

Quaternion interpQuat(const std::vector<std::pair<double, Quaternion>>& keys, double t, Quaternion fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().first) return keys.front().second;
    if (t >= keys.back().first) return keys.back().second;

    auto it = std::upper_bound(
        keys.begin(), keys.end(), t,
        [](double val, const std::pair<double, Quaternion>& k) { return val < k.first; }
    );
    size_t i1 = static_cast<size_t>(std::distance(keys.begin(), it));
    size_t i0 = i1 - 1;
    double dt = keys[i1].first - keys[i0].first;
    float alpha = (dt > 1e-9) ? static_cast<float>((t - keys[i0].first) / dt) : 0.0f;
    return QuaternionNormalize(QuaternionSlerp(keys[i0].second, keys[i1].second, alpha));
}

void updateGlobalTransforms(ViewerScene& scene, int nodeIdx) {
    SceneNode& node = scene.nodes[nodeIdx];
    if (node.parentIndex >= 0) {
        node.globalTransform = matMul(scene.nodes[node.parentIndex].globalTransform, node.localTransform);
    } else {
        node.globalTransform = node.localTransform;
    }
    for (int childIdx : node.children) {
        updateGlobalTransforms(scene, childIdx);
    }
}

} // namespace

bool loadAssimpScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    Assimp::Importer importer;
    importer.SetPropertyInteger(AI_CONFIG_PP_SLM_VERTEX_LIMIT, 65000);
    importer.SetPropertyInteger(AI_CONFIG_PP_SLM_TRIANGLE_LIMIT, 65000);

    unsigned int flags =
        aiProcess_Triangulate |
        aiProcess_GenSmoothNormals |
        aiProcess_JoinIdenticalVertices |
        aiProcess_SplitLargeMeshes |
        aiProcess_LimitBoneWeights |
        aiProcess_FlipUVs |
        aiProcess_SortByPType;

    const aiScene* aiSc = importer.ReadFile(path, flags);
    if (!aiSc || !aiSc->mRootNode || (aiSc->mFlags & AI_SCENE_FLAGS_INCOMPLETE && aiSc->mNumMeshes == 0)) {
        outError = importer.GetErrorString();
        if (outError.empty()) outError = "Failed to parse 3D model file.";
        return false;
    }

    outScene.filePath = path;
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    outScene.formatName = ext.empty() ? "3D MESH" : ext.substr(1);

    if (outScene.formatName == "GLB" || outScene.formatName == "GLTF") {
        outScene.hasMetricUnits = true;
        outScene.metersPerUnit = 1.0f;
    } else if (outScene.formatName == "FBX" && aiSc->mMetaData) {
        double unitScale = 0.0;
        float unitScaleF = 0.0f;
        if (aiSc->mMetaData->Get("UnitScaleFactor", unitScale) && unitScale > 0.0) {
            outScene.hasMetricUnits = true;
            outScene.metersPerUnit = static_cast<float>(unitScale * 0.01);
        } else if (aiSc->mMetaData->Get("UnitScaleFactor", unitScaleF) && unitScaleF > 0.0f) {
            outScene.hasMetricUnits = true;
            outScene.metersPerUnit = unitScaleF * 0.01f;
        }
    }

    // 1. Node hierarchy
    std::unordered_map<const aiNode*, int> nodePtrMap;
    std::unordered_map<std::string, int> nodeNameMap;
    buildNodeHierarchy(aiSc->mRootNode, -1, outScene, nodePtrMap, nodeNameMap);

    aiMatrix4x4 invRoot = aiSc->mRootNode->mTransformation;
    invRoot.Inverse();
    outScene.globalInverseTransform = aiToRaylibMatrix(invRoot);

    // Map each aiMesh index -> owning nodeIndex
    std::vector<int> meshOwnerNode(aiSc->mNumMeshes, 0);
    for (const auto& [aiN, nIdx] : nodePtrMap) {
        for (unsigned int i = 0; i < aiN->mNumMeshes; ++i) {
            unsigned int mIdx = aiN->mMeshes[i];
            if (mIdx < aiSc->mNumMeshes) {
                meshOwnerNode[mIdx] = nIdx;
            }
        }
    }

    // 2. Materials
    fs::path modelDir = fs::path(path).parent_path();
    outScene.materials.resize(aiSc->mNumMaterials);
    for (unsigned int i = 0; i < aiSc->mNumMaterials; ++i) {
        aiMaterial* aim = aiSc->mMaterials[i];
        MaterialData& md = outScene.materials[i];
        md.raylibMat = LoadMaterialDefault();

        aiColor4D col(1.0f, 1.0f, 1.0f, 1.0f);
        if (aim->Get(AI_MATKEY_BASE_COLOR, col) != AI_SUCCESS) {
            aim->Get(AI_MATKEY_COLOR_DIFFUSE, col);
        }
        md.baseColor = {
            static_cast<unsigned char>(std::clamp(col.r, 0.0f, 1.0f) * 255.0f),
            static_cast<unsigned char>(std::clamp(col.g, 0.0f, 1.0f) * 255.0f),
            static_cast<unsigned char>(std::clamp(col.b, 0.0f, 1.0f) * 255.0f),
            static_cast<unsigned char>(std::clamp(col.a, 0.0f, 1.0f) * 255.0f)
        };
        md.raylibMat.maps[MATERIAL_MAP_DIFFUSE].color = md.baseColor;

        aiString texPath;
        if (aim->GetTexture(aiTextureType_BASE_COLOR, 0, &texPath) != AI_SUCCESS) {
            aim->GetTexture(aiTextureType_DIFFUSE, 0, &texPath);
        }
        if (texPath.length > 0) {
            const aiTexture* emb = aiSc->GetEmbeddedTexture(texPath.C_Str());
            Texture2D tex{};
            if (emb) {
                tex = loadEmbeddedTexture(emb);
            } else {
                fs::path resolved = modelDir / texPath.C_Str();
                if (!fs::exists(resolved)) {
                    resolved = modelDir / fs::path(texPath.C_Str()).filename();
                }
                if (fs::exists(resolved)) {
                    tex = LoadTexture(resolved.string().c_str());
                }
            }
            if (tex.id > 0) {
                GenTextureMipmaps(&tex);
                SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
                md.diffuseTex = tex;
                md.hasTexture = true;
                md.raylibMat.maps[MATERIAL_MAP_DIFFUSE].texture = tex;
            }
        }
    }

    if (outScene.materials.empty()) {
        MaterialData md{};
        md.raylibMat = LoadMaterialDefault();
        outScene.materials.push_back(md);
    }

    // 3. Meshes
    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};
    bool anyVert = false;

    for (unsigned int m = 0; m < aiSc->mNumMeshes; ++m) {
        const aiMesh* am = aiSc->mMeshes[m];
        if (!am || am->mNumVertices == 0 || am->mNumFaces == 0) continue;

        // Count valid triangles
        std::vector<unsigned short> indices;
        indices.reserve(am->mNumFaces * 3);
        for (unsigned int f = 0; f < am->mNumFaces; ++f) {
            const aiFace& face = am->mFaces[f];
            if (face.mNumIndices == 3) {
                indices.push_back(static_cast<unsigned short>(face.mIndices[0]));
                indices.push_back(static_cast<unsigned short>(face.mIndices[1]));
                indices.push_back(static_cast<unsigned short>(face.mIndices[2]));
            }
        }
        if (indices.empty()) continue;

        MeshPart part;
        part.materialIndex = static_cast<int>(am->mMaterialIndex);
        if (part.materialIndex < 0 || part.materialIndex >= static_cast<int>(outScene.materials.size())) {
            part.materialIndex = 0;
        }
        part.nodeIndex = meshOwnerNode[m];
        part.isSkinned = (am->mNumBones > 0);

        int vCount = static_cast<int>(am->mNumVertices);
        int tCount = static_cast<int>(indices.size() / 3);

        Mesh rMesh{};
        rMesh.vertexCount = vCount;
        rMesh.triangleCount = tCount;
        rMesh.vertices = static_cast<float*>(MemAlloc(vCount * 3 * sizeof(float)));
        rMesh.normals = static_cast<float*>(MemAlloc(vCount * 3 * sizeof(float)));
        rMesh.texcoords = static_cast<float*>(MemAlloc(vCount * 2 * sizeof(float)));
        rMesh.indices = static_cast<unsigned short*>(MemAlloc(indices.size() * sizeof(unsigned short)));
        std::memcpy(rMesh.indices, indices.data(), indices.size() * sizeof(unsigned short));

        if (am->HasVertexColors(0)) {
            rMesh.colors = static_cast<unsigned char*>(MemAlloc(vCount * 4 * sizeof(unsigned char)));
        }

        if (part.isSkinned) {
            part.restPositions.resize(vCount);
            part.restNormals.resize(vCount);
            part.deformedPositions.resize(vCount);
            part.deformedNormals.resize(vCount);
            part.skinData.resize(vCount);
        }

        const Matrix& nodeMat = outScene.nodes[part.nodeIndex].globalTransform;

        for (int v = 0; v < vCount; ++v) {
            aiVector3D p = am->mVertices[v];
            rMesh.vertices[v * 3 + 0] = p.x;
            rMesh.vertices[v * 3 + 1] = p.y;
            rMesh.vertices[v * 3 + 2] = p.z;

            Vector3 wp = part.isSkinned ? Vector3{p.x, p.y, p.z} : transformPos(nodeMat, {p.x, p.y, p.z});
            bMin.x = std::min(bMin.x, wp.x); bMin.y = std::min(bMin.y, wp.y); bMin.z = std::min(bMin.z, wp.z);
            bMax.x = std::max(bMax.x, wp.x); bMax.y = std::max(bMax.y, wp.y); bMax.z = std::max(bMax.z, wp.z);
            anyVert = true;

            aiVector3D n = am->HasNormals() ? am->mNormals[v] : aiVector3D(0, 1, 0);
            rMesh.normals[v * 3 + 0] = n.x;
            rMesh.normals[v * 3 + 1] = n.y;
            rMesh.normals[v * 3 + 2] = n.z;

            if (part.isSkinned) {
                part.restPositions[v] = {p.x, p.y, p.z};
                part.restNormals[v] = {n.x, n.y, n.z};
            }

            if (am->HasTextureCoords(0)) {
                rMesh.texcoords[v * 2 + 0] = am->mTextureCoords[0][v].x;
                rMesh.texcoords[v * 2 + 1] = am->mTextureCoords[0][v].y;
            } else {
                rMesh.texcoords[v * 2 + 0] = 0.0f;
                rMesh.texcoords[v * 2 + 1] = 0.0f;
            }

            if (rMesh.colors) {
                const aiColor4D& vc = am->mColors[0][v];
                rMesh.colors[v * 4 + 0] = static_cast<unsigned char>(std::clamp(vc.r, 0.0f, 1.0f) * 255.0f);
                rMesh.colors[v * 4 + 1] = static_cast<unsigned char>(std::clamp(vc.g, 0.0f, 1.0f) * 255.0f);
                rMesh.colors[v * 4 + 2] = static_cast<unsigned char>(std::clamp(vc.b, 0.0f, 1.0f) * 255.0f);
                rMesh.colors[v * 4 + 3] = static_cast<unsigned char>(std::clamp(vc.a, 0.0f, 1.0f) * 255.0f);
            }
        }

        if (part.isSkinned) {
            part.bones.reserve(am->mNumBones);
            for (unsigned int b = 0; b < am->mNumBones; ++b) {
                const aiBone* ab = am->mBones[b];
                SkinBone bi;
                bi.name = ab->mName.C_Str();
                bi.offsetMatrix = aiToRaylibMatrix(ab->mOffsetMatrix);
                auto it = nodeNameMap.find(bi.name);
                bi.nodeIndex = (it != nodeNameMap.end()) ? it->second : -1;
                int boneIdx = static_cast<int>(part.bones.size());
                part.bones.push_back(std::move(bi));

                for (unsigned int w = 0; w < ab->mNumWeights; ++w) {
                    unsigned int vid = ab->mWeights[w].mVertexId;
                    float weight = ab->mWeights[w].mWeight;
                    if (vid < static_cast<unsigned int>(vCount) && weight > 0.0f) {
                        VertexSkin& vs = part.skinData[vid];
                        for (int slot = 0; slot < 4; ++slot) {
                            if (vs.weights[slot] == 0.0f) {
                                vs.boneIds[slot] = boneIdx;
                                vs.weights[slot] = weight;
                                break;
                            }
                        }
                    }
                }
            }
            // Normalize bone weights
            for (auto& vs : part.skinData) {
                float sum = vs.weights[0] + vs.weights[1] + vs.weights[2] + vs.weights[3];
                if (sum > 1e-6f) {
                    for (int slot = 0; slot < 4; ++slot) vs.weights[slot] /= sum;
                } else {
                    vs.weights[0] = 1.0f;
                    vs.boneIds[0] = 0;
                }
            }
        }

        UploadMesh(&rMesh, part.isSkinned);
        part.raylibMesh = rMesh;

        outScene.totalVertices += vCount;
        outScene.totalTriangles += tCount;
        outScene.meshes.push_back(std::move(part));
    }

    if (!anyVert) {
        outError = "No renderable geometry found in file.";
        return false;
    }

    outScene.bounds = {bMin, bMax};
    outScene.hasBounds = true;

    // 4. Animations
    for (unsigned int a = 0; a < aiSc->mNumAnimations; ++a) {
        const aiAnimation* anim = aiSc->mAnimations[a];
        AnimationClip clip;
        clip.name = anim->mName.C_Str();
        if (clip.name.empty()) {
            clip.name = "Animation " + std::to_string(a + 1);
        }
        clip.durationTicks = anim->mDuration;
        clip.ticksPerSecond = (anim->mTicksPerSecond > 0.0) ? anim->mTicksPerSecond : 25.0;

        for (unsigned int c = 0; c < anim->mNumChannels; ++c) {
            const aiNodeAnim* ch = anim->mChannels[c];
            auto it = nodeNameMap.find(ch->mNodeName.C_Str());
            if (it == nodeNameMap.end()) continue;

            AnimationChannel ac;
            ac.nodeIndex = it->second;

            ac.posKeys.reserve(ch->mNumPositionKeys);
            for (unsigned int k = 0; k < ch->mNumPositionKeys; ++k) {
                const auto& kv = ch->mPositionKeys[k];
                ac.posKeys.emplace_back(kv.mTime, Vector3{kv.mValue.x, kv.mValue.y, kv.mValue.z});
            }

            ac.rotKeys.reserve(ch->mNumRotationKeys);
            for (unsigned int k = 0; k < ch->mNumRotationKeys; ++k) {
                const auto& kv = ch->mRotationKeys[k];
                ac.rotKeys.emplace_back(kv.mTime, Quaternion{kv.mValue.x, kv.mValue.y, kv.mValue.z, kv.mValue.w});
            }

            ac.scaleKeys.reserve(ch->mNumScalingKeys);
            for (unsigned int k = 0; k < ch->mNumScalingKeys; ++k) {
                const auto& kv = ch->mScalingKeys[k];
                ac.scaleKeys.emplace_back(kv.mTime, Vector3{kv.mValue.x, kv.mValue.y, kv.mValue.z});
            }

            clip.channels.push_back(std::move(ac));
        }

        if (!clip.channels.empty()) {
            outScene.animations.push_back(std::move(clip));
        }
    }

    return true;
}

void evaluateSceneAnimation(ViewerScene& scene, int animIndex, double timeSeconds) {
    if (animIndex < 0 || animIndex >= static_cast<int>(scene.animations.size())) return;
    if (scene.nodes.empty()) return;

    const AnimationClip& clip = scene.animations[animIndex];
    double tps = (clip.ticksPerSecond > 0.0) ? clip.ticksPerSecond : 25.0;
    double timeInTicks = timeSeconds * tps;
    if (clip.durationTicks > 0.0) {
        timeInTicks = std::fmod(timeInTicks, clip.durationTicks);
        if (timeInTicks < 0.0) timeInTicks += clip.durationTicks;
    }

    for (const auto& ch : clip.channels) {
        if (ch.nodeIndex < 0 || ch.nodeIndex >= static_cast<int>(scene.nodes.size())) continue;
        Vector3 pos = interpVec3(ch.posKeys, timeInTicks, {0, 0, 0});
        Quaternion rot = interpQuat(ch.rotKeys, timeInTicks, QuaternionIdentity());
        Vector3 scl = interpVec3(ch.scaleKeys, timeInTicks, {1, 1, 1});
        scene.nodes[ch.nodeIndex].localTransform = composeTRS(pos, rot, scl);
    }

    updateGlobalTransforms(scene, 0);

    // CPU skinning for skinned meshes
    std::vector<Matrix> boneMats;
    for (auto& part : scene.meshes) {
        if (!part.isSkinned || part.bones.empty()) continue;

        boneMats.resize(part.bones.size());
        for (size_t b = 0; b < part.bones.size(); ++b) {
            const SkinBone& bi = part.bones[b];
            Matrix nodeGlobal = (bi.nodeIndex >= 0) ? scene.nodes[bi.nodeIndex].globalTransform : MatrixIdentity();
            boneMats[b] = matMul(scene.globalInverseTransform, matMul(nodeGlobal, bi.offsetMatrix));
        }

        int vCount = part.raylibMesh.vertexCount;
        for (int v = 0; v < vCount; ++v) {
            const VertexSkin& vs = part.skinData[v];
            Vector3 rp = part.restPositions[v];
            Vector3 rn = part.restNormals[v];

            Vector3 dp{0, 0, 0};
            Vector3 dn{0, 0, 0};
            for (int slot = 0; slot < 4; ++slot) {
                float w = vs.weights[slot];
                if (w <= 0.0f) continue;
                const Matrix& bm = boneMats[vs.boneIds[slot]];
                Vector3 tp = transformPos(bm, rp);
                Vector3 tn = transformDir(bm, rn);
                dp.x += tp.x * w; dp.y += tp.y * w; dp.z += tp.z * w;
                dn.x += tn.x * w; dn.y += tn.y * w; dn.z += tn.z * w;
            }
            part.deformedPositions[v] = dp;
            float nLen = std::sqrt(dn.x*dn.x + dn.y*dn.y + dn.z*dn.z);
            if (nLen > 1e-6f) {
                part.deformedNormals[v] = {dn.x / nLen, dn.y / nLen, dn.z / nLen};
            } else {
                part.deformedNormals[v] = rn;
            }
        }

        UpdateMeshBuffer(part.raylibMesh, 0, part.deformedPositions.data(), vCount * sizeof(Vector3), 0);
        UpdateMeshBuffer(part.raylibMesh, 2, part.deformedNormals.data(), vCount * sizeof(Vector3), 0);
    }
}
