#include "cad_loader.hpp"

#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <IGESControl_Reader.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPControl_Reader.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

bool loadCadScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    TopoDS_Shape shape;
    if (ext == ".step" || ext == ".stp") {
        STEPControl_Reader reader;
        if (reader.ReadFile(path.c_str()) != IFSelect_RetDone) {
            outError = "Failed to read STEP file: " + path;
            return false;
        }
        reader.TransferRoots();
        shape = reader.OneShape();
        outScene.formatName = "STEP";
    } else if (ext == ".iges" || ext == ".igs") {
        IGESControl_Reader reader;
        if (reader.ReadFile(path.c_str()) != IFSelect_RetDone) {
            outError = "Failed to read IGES file: " + path;
            return false;
        }
        reader.TransferRoots();
        shape = reader.OneShape();
        outScene.formatName = "IGES";
    } else {
        outError = "Unsupported CAD extension: " + ext;
        return false;
    }

    if (shape.IsNull()) {
        outError = "CAD file produced an empty shape.";
        return false;
    }

    Bnd_Box bnd;
    BRepBndLib::Add(shape, bnd);
    double xmin = 0, ymin = 0, zmin = 0, xmax = 1, ymax = 1, zmax = 1;
    if (!bnd.IsVoid()) {
        bnd.Get(xmin, ymin, zmin, xmax, ymax, zmax);
    }
    double diag = std::sqrt((xmax - xmin)*(xmax - xmin) + (ymax - ymin)*(ymax - ymin) + (zmax - zmin)*(zmax - zmin));
    double deflection = std::max(diag * 0.002, 1e-4);

    BRepMesh_IncrementalMesh mesher(shape, deflection, Standard_False, 0.5, Standard_True);
    (void)mesher;

    struct Tri { Vector3 p[3]; Vector3 n; };
    std::vector<Tri> tris;

    for (TopExp_Explorer exp(shape, TopAbs_FACE); exp.More(); exp.Next()) {
        const TopoDS_Face& face = TopoDS::Face(exp.Current());
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull() || tri->NbTriangles() == 0) continue;

        gp_Trsf trsf = loc.Transformation();
        bool reverse = (face.Orientation() == TopAbs_REVERSED);

        for (Standard_Integer t = 1; t <= tri->NbTriangles(); ++t) {
            Standard_Integer n1, n2, n3;
            tri->Triangle(t).Get(n1, n2, n3);
            if (reverse) std::swap(n2, n3);

            gp_Pnt p1 = tri->Node(n1).Transformed(trsf);
            gp_Pnt p2 = tri->Node(n2).Transformed(trsf);
            gp_Pnt p3 = tri->Node(n3).Transformed(trsf);

            // CAD models are often Z-up, keep raw CAD units (mm -> usually mm, unitless unless scaled)
            Vector3 v1{static_cast<float>(p1.X()), static_cast<float>(p1.Y()), static_cast<float>(p1.Z())};
            Vector3 v2{static_cast<float>(p2.X()), static_cast<float>(p2.Y()), static_cast<float>(p2.Z())};
            Vector3 v3{static_cast<float>(p3.X()), static_cast<float>(p3.Y()), static_cast<float>(p3.Z())};
            Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(v2, v1), Vector3Subtract(v3, v1)));
            if (Vector3Length(n) < 1e-6f) n = {0, 1, 0};

            tris.push_back({{v1, v2, v3}, n});
        }
    }

    if (tris.empty()) {
        outError = "No tessellated triangles produced from CAD file.";
        return false;
    }

    outScene.filePath = path;
    MaterialData md{};
    md.raylibMat = LoadMaterialDefault();
    md.baseColor = {195, 208, 224, 255};
    md.raylibMat.maps[MATERIAL_MAP_DIFFUSE].color = md.baseColor;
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
        rMesh.indices = static_cast<unsigned short*>(MemAlloc(vCount * sizeof(unsigned short)));

        for (size_t t = 0; t < tCount; ++t) {
            const Tri& tr = tris[offset + t];
            for (int k = 0; k < 3; ++k) {
                int v = static_cast<int>(t * 3 + k);
                Vector3 p = tr.p[k];
                rMesh.vertices[v * 3 + 0] = p.x;
                rMesh.vertices[v * 3 + 1] = p.y;
                rMesh.vertices[v * 3 + 2] = p.z;
                rMesh.normals[v * 3 + 0] = tr.n.x;
                rMesh.normals[v * 3 + 1] = tr.n.y;
                rMesh.normals[v * 3 + 2] = tr.n.z;
                rMesh.texcoords[v * 2 + 0] = 0.0f;
                rMesh.texcoords[v * 2 + 1] = 0.0f;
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
    return true;
}
