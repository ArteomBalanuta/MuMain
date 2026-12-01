// doctest unit tests for the bounds of BMD::Open2: a model body is read through Render::Models::BmdBodyReader,
// which never passes the body's end, and a body whose counts or indices do not fit what they index is refused,
// logged with the file's name, and leaves the BMD unloaded. Every model shipped in src/bin/Data still opens with
// the counts it stores.
//
// Run: ctest --test-dir <build directory> -R "bmd_open_bounds"

#include "stdafx.h"

#include <doctest.h>

#include "BmdModulusTestEncryption.h"
#include "Core/Utilities/Log/MuLogger.h"
#include "Render/Models/BmdBodyReader.h"
#include "Render/Models/BmdModulusCipher.h"
#include "Render/Models/ZzzBMD.h"
#include "Render/Terrain/MapFileCipher.h"

#include <spdlog/sinks/ringbuffer_sink.h>

#include <algorithm>
#include <cwctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
using Render::Models::BmdBodyReader;

constexpr std::uint8_t Version10 = 0x0A;
constexpr std::uint8_t Version12 = 0x0C;
constexpr std::uint8_t Version14 = 0x0E;
constexpr std::size_t NameSize = 32;
constexpr char FaceCorners = 3;
constexpr std::size_t SecondAlgorithm = 2;
constexpr std::size_t FirstAlgorithm = 5;

// ---------------------------------------------------------------- crafted models

struct MeshSpec
{
    short vertices = 3;
    short normals = 3;
    short texCoords = 3;
    short texture = 0;
    std::vector<Triangle_t2> faces;
};

struct ActionSpec
{
    short keys = 2;
    bool lockPositions = false;
};

struct BoneSpec
{
    bool dummy = false;
    short parent = -1;
};

// A face whose corner k uses vertex, normal and texture coordinate k.
Triangle_t2 MakeFace()
{
    Triangle_t2 face{};
    face.Polygon = FaceCorners;
    for (short k = 0; k < FaceCorners; ++k)
    {
        face.VertexIndex[k] = k;
        face.NormalIndex[k] = k;
        face.TexCoordIndex[k] = k;
    }
    return face;
}

MeshSpec MakeMesh()
{
    MeshSpec mesh;
    mesh.faces = {MakeFace(), MakeFace()};
    return mesh;
}

// A model the way the files store it. The stored counts default to what follows; a case may make them lie.
struct ModelSpec
{
    std::vector<MeshSpec> meshes{MakeMesh()};
    std::vector<ActionSpec> actions{{2, true}, {1, false}};
    std::vector<BoneSpec> bones{{false, -1}, {false, 0}, {true, 0}};
    std::optional<short> storedMeshes;
    std::optional<short> storedBones;
    std::optional<short> storedActions;
    std::optional<short> storedFaces;
};

class BodyWriter
{
public:
    template <class T> void Put(const T& value)
    {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
        bytes_.insert(bytes_.end(), bytes, bytes + sizeof(T));
    }

    void PutName(const char* name)
    {
        char stored[NameSize] = {};
        std::strncpy(stored, name, NameSize - 1);
        Put(stored);
    }

    template <class T> void PutZeros(std::size_t count)
    {
        bytes_.insert(bytes_.end(), count * sizeof(T), std::uint8_t{0});
    }

    [[nodiscard]] std::size_t Size() const
    {
        return bytes_.size();
    }

    std::vector<std::uint8_t> Take()
    {
        return std::move(bytes_);
    }

private:
    std::vector<std::uint8_t> bytes_;
};

short StoredCount(std::optional<short> stored, std::size_t actual)
{
    return stored.value_or(static_cast<short>(actual));
}

std::size_t ItemsOf(short count)
{
    return static_cast<std::size_t>(std::max<short>(count, 0));
}

void PutMesh(BodyWriter& body, const MeshSpec& mesh, std::optional<short> storedFaces)
{
    body.Put(mesh.vertices);
    body.Put(mesh.normals);
    body.Put(mesh.texCoords);
    body.Put(StoredCount(storedFaces, mesh.faces.size()));
    body.Put(mesh.texture);
    body.PutZeros<Vertex_t>(ItemsOf(mesh.vertices));
    body.PutZeros<Normal_t>(ItemsOf(mesh.normals));
    body.PutZeros<TexCoord_t>(ItemsOf(mesh.texCoords));
    for (const Triangle_t2& face : mesh.faces)
    {
        body.Put(face);
    }
    body.PutName("skin.jpg");
}

void PutBone(BodyWriter& body, const BoneSpec& bone, const std::vector<ActionSpec>& actions)
{
    body.Put(static_cast<char>(bone.dummy ? 1 : 0));
    if (bone.dummy)
    {
        return;
    }
    body.PutName("Bip01");
    body.Put(bone.parent);
    for (const ActionSpec& action : actions)
    {
        // Positions, then rotations.
        body.PutZeros<vec3_t>(ItemsOf(action.keys) * 2);
    }
}

// The body, and where each of its parts ends (the points the truncation case cuts at).
struct Body
{
    std::vector<std::uint8_t> bytes;
    std::vector<std::size_t> partEnds;
};

Body BuildBody(const ModelSpec& model)
{
    BodyWriter body;
    Body built;
    body.PutName("crafted.smd");
    built.partEnds.push_back(body.Size());
    body.Put(StoredCount(model.storedMeshes, model.meshes.size()));
    body.Put(StoredCount(model.storedBones, model.bones.size()));
    body.Put(StoredCount(model.storedActions, model.actions.size()));
    built.partEnds.push_back(body.Size());
    for (const MeshSpec& mesh : model.meshes)
    {
        PutMesh(body, mesh, model.storedFaces);
        built.partEnds.push_back(body.Size());
    }
    for (const ActionSpec& action : model.actions)
    {
        body.Put(action.keys);
        body.Put(static_cast<std::uint8_t>(action.lockPositions ? 1 : 0));
        if (action.lockPositions)
        {
            body.PutZeros<vec3_t>(ItemsOf(action.keys));
        }
        built.partEnds.push_back(body.Size());
    }
    for (const BoneSpec& bone : model.bones)
    {
        PutBone(body, bone, model.actions);
        built.partEnds.push_back(body.Size());
    }
    built.bytes = body.Take();
    return built;
}

std::vector<std::uint8_t> MakeFile(std::uint8_t version, const std::vector<std::uint8_t>& body)
{
    std::vector<std::uint8_t> file{'B', 'M', 'D', version};
    const auto putSize = [&file](std::size_t size) {
        const auto stored = static_cast<std::int32_t>(size);
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&stored);
        file.insert(file.end(), bytes, bytes + sizeof(stored));
    };
    if (version == Version10)
    {
        file.insert(file.end(), body.begin(), body.end());
    }
    else if (version == Version12)
    {
        std::vector<std::uint8_t> encrypted(body.size());
        MapFileEncrypt(encrypted.data(), body.data(), static_cast<int>(body.size()));
        putSize(encrypted.size());
        file.insert(file.end(), encrypted.begin(), encrypted.end());
    }
    else
    {
        const std::vector<std::uint8_t> payload = BmdModulusTest::Encrypt(SecondAlgorithm, FirstAlgorithm, body);
        putSize(payload.size());
        file.insert(file.end(), payload.begin(), payload.end());
    }
    return file;
}

const char* VersionName(std::uint8_t version)
{
    return version == Version10 ? "10" : version == Version12 ? "12" : "14";
}

// The lines the "render" logger writes while it lives.
class RenderLogCapture
{
public:
    RenderLogCapture() : logger_(mu::log::Get("render")), sink_(std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(64))
    {
        sink_->set_pattern("%v");
        logger_->sinks().push_back(sink_);
    }
    ~RenderLogCapture()
    {
        auto& sinks = logger_->sinks();
        sinks.erase(std::remove(sinks.begin(), sinks.end(), sink_), sinks.end());
    }
    RenderLogCapture(const RenderLogCapture&) = delete;
    RenderLogCapture& operator=(const RenderLogCapture&) = delete;

    [[nodiscard]] bool Logged(const std::string& text) const
    {
        const auto lines = sink_->last_formatted();
        return std::any_of(lines.begin(), lines.end(),
                           [&text](const std::string& line) { return line.find(text) != std::string::npos; });
    }

private:
    std::shared_ptr<spdlog::logger> logger_;
    std::shared_ptr<spdlog::sinks::ringbuffer_sink_mt> sink_;
};

// A folder of crafted model files, removed with the object.
class CraftedFolder
{
public:
    CraftedFolder() : path_(std::filesystem::temp_directory_path() / "mu_bmd_open_bounds")
    {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~CraftedFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    CraftedFolder(const CraftedFolder&) = delete;
    CraftedFolder& operator=(const CraftedFolder&) = delete;

    // Writes `bytes` as `fileName` and opens it into `model`.
    bool Open(const std::string& fileName, const std::vector<std::uint8_t>& bytes, BMD& model) const
    {
        {
            std::ofstream out(path_ / fileName, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        const std::wstring folder = path_.wstring() + L"/";
        return model.Open2(folder.c_str(), std::filesystem::path(fileName).wstring().c_str());
    }

private:
    std::filesystem::path path_;
};

// The state every failed open leaves a BMD in: nothing loaded.
void CheckUnloaded(const BMD& model)
{
    CHECK_FALSE(model.m_bCompletedAlloc);
    CHECK(model.Meshs == nullptr);
    CHECK(model.Bones == nullptr);
    CHECK(model.Actions == nullptr);
    CHECK(model.NumMeshs == 0);
    CHECK(model.NumBones == 0);
    CHECK(model.NumActions == 0);
}

// Opening `body` stored as `version` in a fresh BMD is refused, logged with the file's name, and loads nothing.
void CheckRefusedAs(const CraftedFolder& folder, const std::string& fileName, std::uint8_t version,
                    const std::vector<std::uint8_t>& body)
{
    CAPTURE(fileName);
    const RenderLogCapture log;
    auto model = std::make_unique<BMD>();
    CHECK_FALSE(folder.Open(fileName, MakeFile(version, body), *model));
    CHECK(log.Logged(fileName));
    CheckUnloaded(*model);
}

// `model` is refused in every version.
void CheckRefused(const std::string& name, const ModelSpec& model)
{
    const CraftedFolder folder;
    const std::vector<std::uint8_t> body = BuildBody(model).bytes;
    for (const std::uint8_t version : {Version10, Version12, Version14})
    {
        CheckRefusedAs(folder, name + "_v" + VersionName(version) + ".bmd", version, body);
    }
}

// ---------------------------------------------------------------- shipped models

struct StoredCounts
{
    short meshes = 0;
    short bones = 0;
    short actions = 0;
};

std::vector<std::uint8_t> ReadFile(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The body of a model file with the "BMD" header of a version the client reads; empty for other files.
std::vector<std::uint8_t> DecryptedBody(std::vector<std::uint8_t> file)
{
    constexpr std::size_t HeaderSize = 4;
    constexpr std::size_t SizeField = sizeof(std::int32_t);
    if (file.size() < HeaderSize || file[0] != 'B' || file[1] != 'M' || file[2] != 'D')
    {
        return {};
    }
    const std::uint8_t version = file[3];
    if (version == Version10)
    {
        return {file.begin() + HeaderSize, file.end()};
    }
    if (version != Version12 && version != Version14)
    {
        return {};
    }
    std::int32_t size = 0;
    REQUIRE(file.size() >= HeaderSize + SizeField);
    std::memcpy(&size, file.data() + HeaderSize, SizeField);
    REQUIRE(size >= 0);
    REQUIRE(static_cast<std::size_t>(size) <= file.size() - HeaderSize - SizeField);
    std::uint8_t* stored = file.data() + HeaderSize + SizeField;
    if (version == Version12)
    {
        std::vector<std::uint8_t> body(static_cast<std::size_t>(size));
        MapFileDecrypt(body.data(), stored, size);
        return body;
    }
    REQUIRE(Render::Models::BmdModulusCipher::DecryptInPlace(stored, static_cast<std::size_t>(size)));
    return {stored + BmdModulusTest::BodyOffset, stored + size};
}

// The counts a model's body stores after its name.
StoredCounts ReadStoredCounts(const std::vector<std::uint8_t>& body)
{
    StoredCounts counts;
    REQUIRE(body.size() >= NameSize + 3 * sizeof(short));
    std::memcpy(&counts.meshes, body.data() + NameSize, sizeof(short));
    std::memcpy(&counts.bones, body.data() + NameSize + sizeof(short), sizeof(short));
    std::memcpy(&counts.actions, body.data() + NameSize + 2 * sizeof(short), sizeof(short));
    return counts;
}

bool IsModelFile(const std::filesystem::directory_entry& entry)
{
    std::wstring extension = entry.path().extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return entry.is_regular_file() && extension == L".bmd";
}
} // namespace

// ---------------------------------------------------------------- the reader

TEST_CASE("bmd_open_bounds: the body reader reads up to the body's end and no further")
{
    const std::uint8_t bytes[] = {1, 2, 3, 4, 5, 6};
    BmdBodyReader body(bytes, sizeof(bytes));

    std::uint16_t first = 0;
    REQUIRE(body.Read(first));
    CHECK(first == 0x0201);
    std::uint8_t rest[4] = {};
    REQUIRE(body.ReadBytes(rest, sizeof(rest)));
    CHECK(rest[3] == 6);
    CHECK(body.Remaining() == 0);
    CHECK_FALSE(body.Failed());

    std::uint8_t past = 0xAB;
    CHECK_FALSE(body.Read(past));
    CHECK(past == 0xAB);
    CHECK(body.Failed());
}

TEST_CASE("bmd_open_bounds: a read that does not fit fails, leaves its destination, and every later read fails")
{
    const std::uint8_t bytes[] = {1, 2, 3};
    BmdBodyReader body(bytes, sizeof(bytes));

    std::uint32_t tooLarge = 0xDEADBEEF;
    CHECK_FALSE(body.Read(tooLarge));
    CHECK(tooLarge == 0xDEADBEEF);
    std::uint8_t one = 0;
    CHECK_FALSE(body.Read(one));
    CHECK(one == 0);
    CHECK(body.Remaining() == 0);
}

TEST_CASE("bmd_open_bounds: an array whose byte size overflows is refused before it is read")
{
    const std::uint8_t bytes[16] = {};
    BmdBodyReader body(bytes, sizeof(bytes));

    vec3_t values[1] = {};
    CHECK_FALSE(body.ReadArray(values, SIZE_MAX / sizeof(vec3_t) + 2));
    CHECK(body.Failed());
}

// ---------------------------------------------------------------- crafted models

TEST_CASE("bmd_open_bounds: the crafted model opens in every version with its counts")
{
    const CraftedFolder folder;
    const std::vector<std::uint8_t> body = BuildBody(ModelSpec{}).bytes;
    for (const std::uint8_t version : {Version10, Version12, Version14})
    {
        CAPTURE(VersionName(version));
        auto model = std::make_unique<BMD>();
        REQUIRE(folder.Open(std::string("valid_v") + VersionName(version) + ".bmd", MakeFile(version, body), *model));
        CHECK(model->NumMeshs == 1);
        CHECK(model->NumBones == 3);
        CHECK(model->NumActions == 2);
        CHECK(model->Meshs[0].NumTriangles == 2);
        CHECK(model->Bones[1].Parent == 0);
    }
}

TEST_CASE("bmd_open_bounds: a body cut short anywhere is refused and logged with the file")
{
    const CraftedFolder folder;
    const Body full = BuildBody(ModelSpec{});
    // Nothing, then in the middle of each part, one byte before its end and at its end (but the last).
    std::vector<std::size_t> cuts{0};
    std::size_t start = 0;
    for (const std::size_t end : full.partEnds)
    {
        cuts.push_back(start + (end - start) / 2);
        cuts.push_back(end - 1);
        if (end != full.bytes.size())
        {
            cuts.push_back(end);
        }
        start = end;
    }

    for (const std::size_t cut : cuts)
    {
        const std::vector<std::uint8_t> body(full.bytes.begin(), full.bytes.begin() + static_cast<std::ptrdiff_t>(cut));
        for (const std::uint8_t version : {Version10, Version12, Version14})
        {
            // A version 14 payload shorter than a model header fails at its decryption, before the body is read.
            if (version == Version14 && cut < Render::Models::BmdModulusCipher::ModelHeaderSize)
            {
                continue;
            }
            CheckRefusedAs(folder, "cut_" + std::to_string(cut) + "_v" + VersionName(version) + ".bmd", version,
                           body);
        }
    }
}

TEST_CASE("bmd_open_bounds: model counts beyond the renderer's tables or negative are refused")
{
    SUBCASE("more meshes than MAX_MESH")
    {
        ModelSpec model;
        model.meshes.assign(MAX_MESH + 1, MakeMesh());
        CheckRefused("meshes_over", model);
    }
    SUBCASE("more bones than MAX_BONES")
    {
        ModelSpec model;
        model.bones.assign(MAX_BONES + 1, BoneSpec{true, 0});
        CheckRefused("bones_over", model);
    }
    SUBCASE("a negative mesh count")
    {
        ModelSpec model;
        model.storedMeshes = -2;
        CheckRefused("meshes_negative", model);
    }
    SUBCASE("a negative bone count")
    {
        ModelSpec model;
        model.storedBones = -2;
        CheckRefused("bones_negative", model);
    }
    SUBCASE("a negative action count")
    {
        ModelSpec model;
        model.storedActions = -2;
        CheckRefused("actions_negative", model);
    }
}

TEST_CASE("bmd_open_bounds: mesh counts larger than the arrays they index or negative are refused")
{
    SUBCASE("more vertices than MAX_VERTICES")
    {
        ModelSpec model;
        model.meshes[0].vertices = MAX_VERTICES + 1;
        CheckRefused("vertices_over", model);
    }
    SUBCASE("more normals than MAX_VERTICES")
    {
        ModelSpec model;
        model.meshes[0].normals = MAX_VERTICES + 1;
        CheckRefused("normals_over", model);
    }
    SUBCASE("more texture coordinates than MAX_VERTICES")
    {
        ModelSpec model;
        model.meshes[0].texCoords = MAX_VERTICES + 1;
        CheckRefused("texcoords_over", model);
    }
    SUBCASE("more faces than MAX_VERTICES")
    {
        ModelSpec model;
        model.meshes[0].faces.assign(MAX_VERTICES + 1, MakeFace());
        CheckRefused("faces_over", model);
    }
    SUBCASE("a negative vertex count")
    {
        ModelSpec model;
        model.meshes[0].vertices = -1;
        model.meshes[0].faces.clear();
        CheckRefused("vertices_negative", model);
    }
    SUBCASE("a negative face count")
    {
        ModelSpec model;
        model.storedFaces = -3;
        model.meshes[0].faces.clear();
        CheckRefused("faces_negative", model);
    }
    SUBCASE("a texture outside the model's textures")
    {
        ModelSpec model;
        model.meshes[0].texture = 1;
        CheckRefused("texture_outside", model);
    }
    SUBCASE("a negative key count")
    {
        ModelSpec model;
        model.actions[1].keys = -1;
        CheckRefused("keys_negative", model);
    }
}

TEST_CASE("bmd_open_bounds: face indices outside their mesh's counts are refused")
{
    SUBCASE("a vertex index past the mesh's vertices")
    {
        ModelSpec model;
        model.meshes[0].faces[1].VertexIndex[2] = model.meshes[0].vertices;
        CheckRefused("vertex_index", model);
    }
    SUBCASE("a negative normal index")
    {
        ModelSpec model;
        model.meshes[0].faces[0].NormalIndex[1] = -1;
        CheckRefused("normal_index", model);
    }
    SUBCASE("a texture coordinate index past the mesh's texture coordinates")
    {
        ModelSpec model;
        model.meshes[0].faces[1].TexCoordIndex[0] = model.meshes[0].texCoords;
        CheckRefused("texcoord_index", model);
    }
    SUBCASE("a face with more corners than the renderer draws")
    {
        ModelSpec model;
        model.meshes[0].faces[0].Polygon = 4;
        model.meshes[0].faces[0].VertexIndex[3] = MAX_VERTICES;
        CheckRefused("face_corners", model);
    }
}

TEST_CASE("bmd_open_bounds: a bone parent other than -1 or one of the model's bones is refused")
{
    SUBCASE("a parent past the last bone")
    {
        ModelSpec model;
        model.bones[1].parent = static_cast<short>(model.bones.size());
        CheckRefused("parent_over", model);
    }
    SUBCASE("a parent below -1")
    {
        ModelSpec model;
        model.bones[1].parent = -2;
        CheckRefused("parent_negative", model);
    }
}

TEST_CASE("bmd_open_bounds: a refused file leaves a loaded BMD unloaded")
{
    const CraftedFolder folder;
    ModelSpec bad;
    bad.bones[1].parent = 7;
    auto model = std::make_unique<BMD>();
    REQUIRE(folder.Open("loaded.bmd", MakeFile(Version10, BuildBody(ModelSpec{}).bytes), *model));
    CHECK_FALSE(folder.Open("bad_parent.bmd", MakeFile(Version10, BuildBody(bad).bytes), *model));
    CheckUnloaded(*model);
}

// ---------------------------------------------------------------- shipped models

TEST_CASE("bmd_open_bounds: every shipped model opens with the counts it stores")
{
    const std::filesystem::path data(MU_TEST_DATA_DIR);
    REQUIRE(std::filesystem::is_directory(data));
    int opened = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(data))
    {
        if (!IsModelFile(entry))
        {
            continue;
        }
        const std::vector<std::uint8_t> body = DecryptedBody(ReadFile(entry.path()));
        if (body.empty())
        {
            continue;
        }
        const StoredCounts stored = ReadStoredCounts(body);
        // Some shipped names are not in the system's code page.
        const std::u8string utf8 = entry.path().u8string();
        const std::string file(utf8.begin(), utf8.end());
        CAPTURE(file);
        auto model = std::make_unique<BMD>();
        const std::wstring folder = entry.path().parent_path().wstring() + L"/";
        const bool open = model->Open2(folder.c_str(), entry.path().filename().wstring().c_str());
        CHECK(open);
        if (!open)
        {
            continue;
        }
        CHECK(model->NumMeshs == stored.meshes);
        CHECK(model->NumBones == stored.bones);
        CHECK(model->NumActions == stored.actions);
        ++opened;
    }
    // src/bin/Data holds thousands of models.
    constexpr int ShippedModelsAtLeast = 5000;
    CHECK(opened >= ShippedModelsAtLeast);
}
