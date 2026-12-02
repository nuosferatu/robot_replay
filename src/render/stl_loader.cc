#include "render/stl_loader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace robot_replay {

namespace {

std::filesystem::path ResolveStlPath(const std::string& raw_path) {
    if (raw_path.empty()) {
        return {};
    }
    std::error_code ec;
    std::filesystem::path p(raw_path);
    if (p.is_absolute()) {
        return p.lexically_normal();
    }
    if (std::filesystem::exists(p, ec)) {
        return std::filesystem::absolute(p, ec).lexically_normal();
    }
#ifdef ROBOT_REPLAY_SOURCE_DIR
    const std::filesystem::path from_src = std::filesystem::path(ROBOT_REPLAY_SOURCE_DIR) / p;
    if (std::filesystem::exists(from_src, ec)) {
        return from_src.lexically_normal();
    }
#endif
    return p.lexically_normal();
}

std::array<float, 3> ComputeOrValidateNormal(const std::array<float, 3>& file_n,
                                             const std::array<float, 3>& v0,
                                             const std::array<float, 3>& v1,
                                             const std::array<float, 3>& v2) {
    const float ux = v1[0] - v0[0];
    const float uy = v1[1] - v0[1];
    const float uz = v1[2] - v0[2];
    const float vx = v2[0] - v0[0];
    const float vy = v2[1] - v0[1];
    const float vz = v2[2] - v0[2];
    const float cx = uy * vz - uz * vy;
    const float cy = uz * vx - ux * vz;
    const float cz = ux * vy - uy * vx;
    const float clen = std::sqrt(cx * cx + cy * cy + cz * cz);
    if (clen > 1e-8f) {
        return {cx / clen, cy / clen, cz / clen};
    }
    const float flen =
        std::sqrt(file_n[0] * file_n[0] + file_n[1] * file_n[1] + file_n[2] * file_n[2]);
    if (flen > 1e-8f && std::isfinite(flen)) {
        return {file_n[0] / flen, file_n[1] / flen, file_n[2] / flen};
    }
    return {0.0f, 0.0f, 1.0f};
}

float ReadFloatLe(const uint8_t* ptr) {
    float val = 0.0f;
    std::memcpy(&val, ptr, sizeof(float));
    return val;
}

bool ParseBinaryStl(const std::vector<uint8_t>& bytes,
                    uint32_t tri_count,
                    std::vector<StlTriangle>& out_triangles) {
    out_triangles.clear();
    out_triangles.reserve(tri_count);
    for (uint32_t i = 0; i < tri_count; ++i) {
        const uint8_t* rec = bytes.data() + 84 + static_cast<size_t>(i) * 50;
        const std::array<float, 3> file_n{
            ReadFloatLe(rec + 0), ReadFloatLe(rec + 4), ReadFloatLe(rec + 8)};
        const std::array<float, 3> v0{
            ReadFloatLe(rec + 12), ReadFloatLe(rec + 16), ReadFloatLe(rec + 20)};
        const std::array<float, 3> v1{
            ReadFloatLe(rec + 24), ReadFloatLe(rec + 28), ReadFloatLe(rec + 32)};
        const std::array<float, 3> v2{
            ReadFloatLe(rec + 36), ReadFloatLe(rec + 40), ReadFloatLe(rec + 44)};
        if (!std::isfinite(v0[0]) || !std::isfinite(v0[1]) || !std::isfinite(v0[2]) ||
            !std::isfinite(v1[0]) || !std::isfinite(v1[1]) || !std::isfinite(v1[2]) ||
            !std::isfinite(v2[0]) || !std::isfinite(v2[1]) || !std::isfinite(v2[2])) {
            continue;
        }
        StlTriangle tri;
        tri.v0 = v0;
        tri.v1 = v1;
        tri.v2 = v2;
        tri.normal = ComputeOrValidateNormal(file_n, v0, v1, v2);
        out_triangles.push_back(tri);
    }
    return true;
}

bool ParseAsciiStl(const std::vector<uint8_t>& bytes,
                   std::vector<StlTriangle>& out_triangles,
                   std::string& out_error) {
    out_triangles.clear();
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::istringstream iss(text);
    std::string word;
    std::array<float, 3> cur_normal{0.0f, 0.0f, 1.0f};
    std::array<std::array<float, 3>, 3> verts{};
    int vert_idx = 0;

    while (iss >> word) {
        std::string lower = word;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower == "normal") {
            iss >> cur_normal[0] >> cur_normal[1] >> cur_normal[2];
        } else if (lower == "vertex") {
            if (vert_idx < 3) {
                iss >> verts[vert_idx][0] >> verts[vert_idx][1] >> verts[vert_idx][2];
                ++vert_idx;
            }
        } else if (lower == "endfacet") {
            if (vert_idx == 3) {
                StlTriangle tri;
                tri.v0 = verts[0];
                tri.v1 = verts[1];
                tri.v2 = verts[2];
                tri.normal = ComputeOrValidateNormal(cur_normal, tri.v0, tri.v1, tri.v2);
                out_triangles.push_back(tri);
            }
            vert_idx = 0;
            cur_normal = {0.0f, 0.0f, 1.0f};
        }
    }

    if (out_triangles.empty()) {
        out_error = "No triangles found in STL file";
        return false;
    }
    return true;
}

}  // namespace

bool LoadStlTriangles(const std::string& path_str,
                      std::vector<StlTriangle>& out_triangles,
                      std::string& out_error) {
    out_triangles.clear();
    out_error.clear();

    const std::filesystem::path resolved = ResolveStlPath(path_str);
    if (resolved.empty()) {
        out_error = "STL file path is empty";
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::is_regular_file(resolved, ec)) {
        out_error = "STL file not found: " + resolved.string();
        return false;
    }

    std::ifstream ifs(resolved, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        out_error = "Failed to open STL file: " + resolved.string();
        return false;
    }

    const std::streamsize file_size = ifs.tellg();
    if (file_size <= 0) {
        out_error = "STL file is empty: " + resolved.string();
        return false;
    }
    ifs.seekg(0, std::ios::beg);

    std::vector<uint8_t> bytes(static_cast<size_t>(file_size));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), file_size)) {
        out_error = "Failed to read STL file: " + resolved.string();
        return false;
    }

    if (bytes.size() >= 84) {
        uint32_t tri_count = 0;
        std::memcpy(&tri_count, bytes.data() + 80, sizeof(uint32_t));
        const uint64_t expected_size = 84ULL + static_cast<uint64_t>(tri_count) * 50ULL;
        if (expected_size == bytes.size()) {
            return ParseBinaryStl(bytes, tri_count, out_triangles);
        }
    }

    return ParseAsciiStl(bytes, out_triangles, out_error);
}

}  // namespace robot_replay
