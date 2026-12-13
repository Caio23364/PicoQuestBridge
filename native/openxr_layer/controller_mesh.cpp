#include "controller_mesh.hpp"
#include "logger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <utility>

namespace pqb {

namespace {

constexpr const char* TAG = "ControllerMesh";

constexpr const char* kLeftObjPaths[] = {
    "/system/pre_resource/data/misc/user/controller/OPTICS_PNG/l.obj",
    "/data/misc/user/controller/OPTICS_PNG/l.obj",
    "/system/pre_resource/data/misc/user/controller/Neo2/40.obj",
};

constexpr const char* kRightObjPaths[] = {
    "/system/pre_resource/data/misc/user/controller/OPTICS_PNG/r.obj",
    "/data/misc/user/controller/OPTICS_PNG/r.obj",
    "/system/pre_resource/data/misc/user/controller/Neo2/41.obj",
};

void append_box(std::vector<ControllerVertex>& out, float cx, float cy, float cz,
                float hx, float hy, float hz) {
    const float x0 = cx - hx, x1 = cx + hx;
    const float y0 = cy - hy, y1 = cy + hy;
    const float z0 = cz - hz, z1 = cz + hz;
    auto quad = [&](float ax, float ay, float az,
                    float bx, float by, float bz,
                    float dx, float dy, float dz,
                    float ex, float ey, float ez,
                    float nx, float ny, float nz) {
        out.push_back({ax, ay, az, nx, ny, nz});
        out.push_back({bx, by, bz, nx, ny, nz});
        out.push_back({dx, dy, dz, nx, ny, nz});
        out.push_back({ax, ay, az, nx, ny, nz});
        out.push_back({dx, dy, dz, nx, ny, nz});
        out.push_back({ex, ey, ez, nx, ny, nz});
    };
    quad(x0,y0,z1, x1,y0,z1, x1,y1,z1, x0,y1,z1,  0, 0, 1);
    quad(x1,y0,z0, x0,y0,z0, x0,y1,z0, x1,y1,z0,  0, 0,-1);
    quad(x0,y1,z1, x1,y1,z1, x1,y1,z0, x0,y1,z0,  0, 1, 0);
    quad(x0,y0,z0, x1,y0,z0, x1,y0,z1, x0,y0,z1,  0,-1, 0);
    quad(x1,y0,z1, x1,y0,z0, x1,y1,z0, x1,y1,z1,  1, 0, 0);
    quad(x0,y0,z0, x0,y0,z1, x0,y1,z1, x0,y1,z0, -1, 0, 0);
}

void build_fallback_mesh(std::vector<ControllerVertex>& out) {
    out.clear();
    append_box(out, 0.0f, -0.040f, 0.030f, 0.017f, 0.052f, 0.017f);
    append_box(out, 0.0f,  0.010f, 0.005f, 0.025f, 0.012f, 0.030f);
    append_box(out,  0.0f,   0.050f, -0.028f, 0.038f, 0.006f, 0.006f);
    append_box(out,  0.0f,  -0.010f, -0.028f, 0.038f, 0.006f, 0.006f);
    append_box(out, -0.036f, 0.020f, -0.028f, 0.006f, 0.030f, 0.006f);
    append_box(out,  0.036f, 0.020f, -0.028f, 0.006f, 0.030f, 0.006f);
}

bool parse_float_ascii(const char* p, const char** end_out, float& out) {
    if (!p) return false;
    while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    if (!((*p >= '0' && *p <= '9') || *p == '.')) {
        return false;
    }
    double val = 0.0;
    bool has_digit = false;
    while (*p >= '0' && *p <= '9') {
        val = val * 10.0 + (*p - '0');
        has_digit = true;
        ++p;
    }
    if (*p == '.') {
        ++p;
        double frac = 0.1;
        while (*p >= '0' && *p <= '9') {
            val += (*p - '0') * frac;
            frac *= 0.1;
            has_digit = true;
            ++p;
        }
    }
    if (!has_digit) return false;
    if (*p == 'e' || *p == 'E') {
        ++p;
        bool exp_neg = false;
        if (*p == '-') {
            exp_neg = true;
            ++p;
        } else if (*p == '+') {
            ++p;
        }
        int exp_val = 0;
        bool has_exp = false;
        while (*p >= '0' && *p <= '9') {
            if (exp_val < 1000) exp_val = exp_val * 10 + (*p - '0');
            has_exp = true;
            ++p;
        }
        if (has_exp) {
            val *= std::pow(10.0, exp_neg ? -exp_val : exp_val);
        }
    }
    out = static_cast<float>(neg ? -val : val);
    if (end_out) *end_out = p;
    return true;
}

bool parse_three_floats_ascii(const char* p, float& a, float& b, float& c) {
    const char* next = nullptr;
    return parse_float_ascii(p, &next, a) &&
           parse_float_ascii(next, &next, b) &&
           parse_float_ascii(next, &next, c);
}

void append_fixed5_ascii(std::string& out, float val) {
    if (!std::isfinite(val)) {
        out += "0.00000";
        return;
    }
    const double scaled_d = std::round(static_cast<double>(val) * 100000.0);
    if (scaled_d == 0.0) {
        out += "0.00000";
        return;
    }
    const bool neg = scaled_d < 0.0;
    const uint64_t mag = static_cast<uint64_t>(neg ? -scaled_d : scaled_d);
    const uint64_t whole = mag / 100000ULL;
    const uint64_t frac = mag % 100000ULL;

    char buf[48];
    const int n = std::snprintf(
        buf, sizeof(buf), "%s%llu.%05llu",
        neg ? "-" : "",
        static_cast<unsigned long long>(whole),
        static_cast<unsigned long long>(frac));
    if (n > 0) {
        out.append(buf, static_cast<size_t>(n));
    }
}

bool parse_obj_index(const char* p, const char** end_out, int& v_idx, int& vn_idx) {
    v_idx = 0;
    vn_idx = 0;
    if (!p || !*p) return false;
    char* end1 = nullptr;
    v_idx = static_cast<int>(std::strtol(p, &end1, 10));
    if (end1 == p) return false;
    const char* cur = end1;
    if (*cur == '/') {
        ++cur;
        // Skip optional vt index
        while (*cur != '\0' && *cur != '/' && *cur != ' ' && *cur != '\t' && *cur != '\r') {
            ++cur;
        }
        if (*cur == '/') {
            ++cur;
            char* end2 = nullptr;
            vn_idx = static_cast<int>(std::strtol(cur, &end2, 10));
            cur = end2;
        }
    }
    while (*cur != '\0' && *cur != ' ' && *cur != '\t' && *cur != '\r') {
        ++cur;
    }
    if (end_out) *end_out = cur;
    return true;
}

bool parse_obj_file(const char* path, std::vector<ControllerVertex>& out) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return false;

    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    positions.reserve(2048);
    normals.reserve(2560);
    out.clear();
    out.reserve(11000);

    // Pico system OBJ files are in centimeters -> convert to OpenXR meters.
    constexpr float kCmToM = 0.01f;

    std::string line;
    std::vector<std::pair<int, int>> poly_overflow;
    while (std::getline(ifs, line)) {
        if (line.size() < 3) continue;
        if (line[0] == 'v' && line[1] == ' ') {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (parse_three_floats_ascii(line.c_str() + 2, x, y, z)) {
                positions.push_back({x * kCmToM, y * kCmToM, z * kCmToM});
            }
        } else if (line[0] == 'v' && line[1] == 'n' && line[2] == ' ') {
            float nx = 0.0f, ny = 1.0f, nz = 0.0f;
            if (parse_three_floats_ascii(line.c_str() + 3, nx, ny, nz)) {
                float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1e-6f) {
                    nx /= len; ny /= len; nz /= len;
                }
                normals.push_back({nx, ny, nz});
            }
        } else if (line[0] == 'f' && line[1] == ' ') {
            constexpr size_t kStackPolyCap = 16;
            std::pair<int, int> poly_stack[kStackPolyCap];
            size_t poly_count = 0;
            bool use_overflow = false;

            const char* p = line.c_str() + 2;
            while (*p != '\0') {
                while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
                if (*p == '\0' || *p == '#') break;
                int vi = 0, vni = 0;
                const char* next = nullptr;
                if (parse_obj_index(p, &next, vi, vni)) {
                    if (!use_overflow) {
                        if (poly_count < kStackPolyCap) {
                            poly_stack[poly_count++] = {vi, vni};
                        } else {
                            poly_overflow.assign(poly_stack, poly_stack + poly_count);
                            poly_overflow.emplace_back(vi, vni);
                            use_overflow = true;
                        }
                    } else {
                        poly_overflow.emplace_back(vi, vni);
                    }
                    p = next;
                } else {
                    while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r') ++p;
                }
            }

            const std::pair<int, int>* poly_data = use_overflow ? poly_overflow.data() : poly_stack;
            const size_t n_poly = use_overflow ? poly_overflow.size() : poly_count;
            if (n_poly < 3) continue;

            auto resolve = [](int idx, size_t count) -> int {
                if (idx > 0 && static_cast<size_t>(idx) <= count) return idx - 1;
                if (idx < 0 && static_cast<size_t>(-idx) <= count) return static_cast<int>(count) + idx;
                return -1;
            };

            for (size_t i = 1; i + 1 < n_poly; ++i) {
                const std::pair<int, int> tri[3] = {poly_data[0], poly_data[i], poly_data[i + 1]};
                int pi[3];
                bool ok = true;
                for (int k = 0; k < 3; ++k) {
                    pi[k] = resolve(tri[k].first, positions.size());
                    if (pi[k] < 0) { ok = false; break; }
                }
                if (!ok) continue;

                // Compute geometric fallback normal in case vn is missing
                const auto& p0 = positions[pi[0]];
                const auto& p1 = positions[pi[1]];
                const auto& p2 = positions[pi[2]];
                float e1x = p1[0] - p0[0], e1y = p1[1] - p0[1], e1z = p1[2] - p0[2];
                float e2x = p2[0] - p0[0], e2y = p2[1] - p0[1], e2z = p2[2] - p0[2];
                float fnx = e1y * e2z - e1z * e2y;
                float fny = e1z * e2x - e1x * e2z;
                float fnz = e1x * e2y - e1y * e2x;
                float flen = std::sqrt(fnx * fnx + fny * fny + fnz * fnz);
                if (flen > 1e-6f) {
                    fnx /= flen; fny /= flen; fnz /= flen;
                } else {
                    fnx = 0.0f; fny = 1.0f; fnz = 0.0f;
                }

                for (int k = 0; k < 3; ++k) {
                    const auto& pos = positions[pi[k]];
                    int ni = resolve(tri[k].second, normals.size());
                    float nx = fnx, ny = fny, nz = fnz;
                    if (ni >= 0) {
                        nx = normals[ni][0];
                        ny = normals[ni][1];
                        nz = normals[ni][2];
                    }
                    out.push_back({pos[0], pos[1], pos[2], nx, ny, nz});
                }
            }
        }
    }
    return !out.empty();
}

void write_u32_le(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

} // namespace

bool load_system_controller_vertices(bool is_right, std::vector<ControllerVertex>& out_vertices) {
    const char* const* paths = is_right ? kRightObjPaths : kLeftObjPaths;
    const size_t count = is_right
        ? (sizeof(kRightObjPaths) / sizeof(kRightObjPaths[0]))
        : (sizeof(kLeftObjPaths) / sizeof(kLeftObjPaths[0]));

    for (size_t i = 0; i < count; ++i) {
        if (parse_obj_file(paths[i], out_vertices)) {
            PQB_INFO(TAG, "Loaded original Pico system %s controller mesh from %s (%zu verts / %zu tris)",
                     is_right ? "right" : "left", paths[i], out_vertices.size(), out_vertices.size() / 3);
            return true;
        }
    }

    PQB_INFO(TAG, "System controller OBJ unavailable for %s hand; using fallback mesh",
             is_right ? "right" : "left");
    build_fallback_mesh(out_vertices);
    return false;
}

bool build_system_controller_glb(bool is_right, std::vector<uint8_t>& out_glb) {
    std::vector<ControllerVertex> verts;
    load_system_controller_vertices(is_right, verts);
    if (verts.empty()) return false;

    const uint32_t vcount = static_cast<uint32_t>(verts.size());
    float min_p[3] = {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()
    };
    float max_p[3] = {
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest()
    };

    std::vector<float> pos_data;
    std::vector<float> norm_data;
    pos_data.reserve(vcount * 3);
    norm_data.reserve(vcount * 3);
    for (const auto& v : verts) {
        pos_data.push_back(v.px);
        pos_data.push_back(v.py);
        pos_data.push_back(v.pz);
        norm_data.push_back(v.nx);
        norm_data.push_back(v.ny);
        norm_data.push_back(v.nz);
        min_p[0] = std::min(min_p[0], v.px);
        min_p[1] = std::min(min_p[1], v.py);
        min_p[2] = std::min(min_p[2], v.pz);
        max_p[0] = std::max(max_p[0], v.px);
        max_p[1] = std::max(max_p[1], v.py);
        max_p[2] = std::max(max_p[2], v.pz);
    }

    const uint32_t pos_bytes = static_cast<uint32_t>(pos_data.size() * sizeof(float));
    const uint32_t norm_bytes = static_cast<uint32_t>(norm_data.size() * sizeof(float));
    const uint32_t bin_len = pos_bytes + norm_bytes;
    const uint32_t bin_padded = (bin_len + 3u) & ~3u;

    char json_prefix[768];
    std::snprintf(
        json_prefix, sizeof(json_prefix),
        "{\"asset\":{\"version\":\"2.0\",\"generator\":\"PicoQuestBridge\"},"
        "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"mesh\":0,\"name\":\"%s\"}],"
        "\"materials\":[{\"name\":\"PicoNeo3\",\"pbrMetallicRoughness\":{"
        "\"baseColorFactor\":[0.86,0.88,0.91,1.0],\"metallicFactor\":0.15,\"roughnessFactor\":0.55}}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1},\"material\":0}]}],"
        "\"buffers\":[{\"byteLength\":%u}],"
        "\"bufferViews\":["
        "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":%u,\"target\":34962},"
        "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34962}],"
        "\"accessors\":["
        "{\"bufferView\":0,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\",\"min\":[",
        is_right ? "controller_right" : "controller_left",
        bin_len, pos_bytes, pos_bytes, norm_bytes, vcount);

    std::string json;
    json.reserve(896);
    json += json_prefix;
    append_fixed5_ascii(json, min_p[0]); json.push_back(',');
    append_fixed5_ascii(json, min_p[1]); json.push_back(',');
    append_fixed5_ascii(json, min_p[2]); json += "],\"max\":[";
    append_fixed5_ascii(json, max_p[0]); json.push_back(',');
    append_fixed5_ascii(json, max_p[1]); json.push_back(',');
    append_fixed5_ascii(json, max_p[2]);

    char json_suffix[128];
    std::snprintf(
        json_suffix, sizeof(json_suffix),
        "]},{\"bufferView\":1,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\"}]}",
        vcount);
    json += json_suffix;

    while ((json.size() & 3u) != 0) json.push_back(' ');

    const uint32_t json_len = static_cast<uint32_t>(json.size());
    const uint32_t total_len = 12u + 8u + json_len + 8u + bin_padded;

    out_glb.clear();
    out_glb.reserve(total_len);
    // GLB header
    out_glb.insert(out_glb.end(), {'g', 'l', 'T', 'F'});
    write_u32_le(out_glb, 2u);
    write_u32_le(out_glb, total_len);
    // JSON chunk
    write_u32_le(out_glb, json_len);
    out_glb.insert(out_glb.end(), {'J', 'S', 'O', 'N'});
    out_glb.insert(out_glb.end(), json.begin(), json.end());
    // BIN chunk
    write_u32_le(out_glb, bin_padded);
    out_glb.insert(out_glb.end(), {'B', 'I', 'N', '\0'});
    const auto* pb = reinterpret_cast<const uint8_t*>(pos_data.data());
    const auto* nb = reinterpret_cast<const uint8_t*>(norm_data.data());
    out_glb.insert(out_glb.end(), pb, pb + pos_bytes);
    out_glb.insert(out_glb.end(), nb, nb + norm_bytes);
    while (out_glb.size() < total_len) out_glb.push_back(0);
    return true;
}

} // namespace pqb
