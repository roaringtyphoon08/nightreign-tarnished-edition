// Original ER-based coefficient calculation. No engine calls or game hooks.
// Input values are prepared from the user's installations by the Python tool.
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
constexpr size_t G = 50, A = 30, T = 50;
constexpr size_t Min = 0, Max = 128, Geo = 256;
constexpr size_t Asym = Geo + 61 * G, Tex = Asym + 26 * A;
constexpr size_t AgeG = Tex + 36 * T, GenderG = AgeG + G + 1;
constexpr size_t AgeT = GenderG + G + 1, GenderT = AgeT + T + 1;
constexpr size_t Mean = GenderT + T + 1, Density = Mean + G;
constexpr size_t Limits = Density + G * G, Count = Limits + 9;
template<size_t N> using Vector = std::array<float, N>;
void Require(bool ok) { if (!ok) throw std::invalid_argument("Invalid FaceGen input"); }
float Finite(float x) { Require(std::isfinite(x)); return x; }
template<size_t N> Vector<N> Read(const float* p) {
    Vector<N> v{};
    std::copy_n(p, N, v.begin());
    return v;
}
template<size_t N> float Dot(const Vector<N>& a, const Vector<N>& b) {
    float sum = 0;
    for (size_t i = 0; i < N; ++i) sum = Finite(sum + Finite(a[i] * b[i]));
    return sum;
}
template<size_t N> float Norm(const Vector<N>& a) {
    double sum = 0;
    for (float value : a) sum += static_cast<double>(Finite(value * value));
    return std::sqrt(Finite(static_cast<float>(sum)));
}
template<size_t N> Vector<N> Normalize(Vector<N> a) {
    float magnitude = Norm(a);
    Require(magnitude > 0);
    float scale = Finite(1.0f / magnitude);
    for (float& value : a) value = Finite(value * scale);
    return a;
}
template<size_t N> void Project(Vector<N>& x, const float* axis, float target) {
    auto a = Read<N>(axis);
    float residual = Finite(target - Dot(a, x));
    for (size_t i = 0; i < N; ++i) x[i] = Finite(Finite(a[i] * residual) + x[i]);
}
template<size_t N> void Pair(Vector<N>& x, const float* age, const float* gender,
                             float ageTarget, float genderTarget, const float* limits) {
    auto a = Read<N>(age), g = Read<N>(gender);
    float aa = Dot(a, a), ag = Dot(a, g), ga = Dot(g, a), gg = Dot(g, g);
    float determinant = Finite(Finite(aa * gg) - Finite(ag * ga));
    Require(determinant > 0);
    float inverse = Finite(1.0f / determinant);
    float m00 = Finite(gg * inverse), m01 = Finite(-ag * inverse);
    float m10 = Finite(-ga * inverse), m11 = Finite(aa * inverse);
    float r0 = Finite(std::clamp(ageTarget, limits[0], limits[1]) - Finite(Dot(a, x) + age[N]));
    float r1 = Finite(std::clamp(genderTarget, limits[2], limits[3]) - Finite(Dot(g, x) + gender[N]));
    float d0 = Finite(Finite(r1 * m01) + Finite(r0 * m00));
    float d1 = Finite(Finite(r1 * m11) + Finite(r0 * m10));
    for (size_t i = 0; i < N; ++i) x[i] = Finite(x[i] + Finite(a[i] * d0));
    for (size_t i = 0; i < N; ++i) x[i] = Finite(x[i] + Finite(g[i] * d1));
}
template<size_t N> void AgeGender(Vector<N>& x, const float* a, const float* g,
                                  float age, float gender, const float* limits) {
    float measured = Finite(Dot(Read<N>(g), x) + g[N]);
    Pair(x, a, g, age, measured, limits);
    measured = Finite(Dot(Read<N>(a), x) + a[N]);
    Pair(x, a, g, measured, gender, limits);
}
void Caricature(Vector<G>& x, const float* data, float target) {
    auto u = Normalize(Read<G>(data + AgeG));
    auto v = Read<G>(data + GenderG);
    float overlap = Dot(v, u);
    for (size_t i = 0; i < G; ++i) v[i] = Finite(v[i] - Finite(u[i] * overlap));
    v = Normalize(v);
    Vector<G> centered{}, preserved{}, measured{}, transformed{};
    for (size_t i = 0; i < G; ++i) centered[i] = Finite(x[i] - data[Mean + i]);
    measured = centered;
    for (const auto& axis : {u, v}) {
        float amount = Dot(axis, measured);
        for (size_t i = 0; i < G; ++i) measured[i] = Finite(measured[i] - Finite(axis[i] * amount));
        amount = Dot(axis, centered);
        for (size_t i = 0; i < G; ++i) preserved[i] = Finite(preserved[i] + Finite(axis[i] * amount));
    }
    for (size_t i = 0; i < G; ++i) transformed[i] = Dot(Read<G>(data + Density + i * G), measured);
    float magnitude = Finite(Norm(transformed) / std::sqrt(static_cast<float>(G - 2)));
    if (magnitude <= 0) return;
    float scale = Finite(std::max(data[Limits + 4], target) / magnitude);
    for (size_t i = 0; i < G; ++i) {
        float residual = Finite(centered[i] - preserved[i]);
        x[i] = Finite(Finite(Finite(residual * scale) + preserved[i]) + data[Mean + i]);
    }
}
}

// Synchronous caller-owned input/output. Failed calls do not modify output.
// Layout v1 supports the inspected 50/30/50/0 CTL basis only. A future cache
// loader must check the basis identity before preparing this bounded layout.
extern "C" __declspec(dllexport) int ChrFaceGenCalculateV1(
    const float* data, size_t dataCount, const uint16_t* order, size_t orderCount,
    const uint8_t* face, size_t faceSize, int byteMinimum, int byteMaximum,
    float* output, size_t outputCount) noexcept {
    try {
        Require(data && order && face && output && dataCount == Count && outputCount == G + A + T);
        Require(orderCount > 0 && orderCount <= 4096 && faceSize == 0x120);
        Require(byteMinimum >= 0 && byteMinimum < byteMaximum && byteMaximum <= 255);
        uint32_t version, size;
        std::memcpy(&version, face + 4, 4); std::memcpy(&size, face + 8, 4);
        Require(std::memcmp(face, "FACE", 4) == 0 && version == 4 && size == 0x120);
        for (size_t i = 0; i < Count; ++i) Require(std::isfinite(data[i]));
        const float* limits = data + Limits;
        Require(limits[0] <= limits[1] && limits[2] <= limits[3] && limits[4] > 0);
        Require(limits[5] <= limits[6] && limits[7] <= limits[8]);
        Vector<128> controls{};
        for (size_t i = 0; i < controls.size(); ++i) {
            int value = face[0x2c + i];
            Require(value >= byteMinimum && value <= byteMaximum);
            float range = Finite(data[Max + i] - data[Min + i]);
            float numerator = Finite(static_cast<float>(value - byteMinimum) * range);
            controls[i] = Finite(Finite(numerator / static_cast<float>(byteMaximum - byteMinimum)) + data[Min + i]);
        }
        Vector<G> geometry{}; Vector<A> asymmetry{}; Vector<T> texture{};
        for (size_t i = 0; i < 26; ++i) Project(asymmetry, data + Asym + i * A, controls[101 + i]);
        AgeGender(geometry, data + AgeG, data + GenderG, controls[0], controls[1], limits);
        AgeGender(texture, data + AgeT, data + GenderT, controls[0], controls[1], limits);
        Caricature(geometry, data, controls[2]);
        for (size_t i = 0; i < orderCount; ++i) {
            unsigned index = order[i] & 0xffu, group = order[i] & 0xff00u;
            if (index == 255) continue;
            switch (group) {
            case 0x300: Require(index < 61); Project(geometry, data + Geo + index * G, controls[4 + index]); break;
            case 0x400: Require(index < 26); Project(asymmetry, data + Asym + index * A, controls[101 + index]); break;
            case 0x500: Require(index < 36); Project(texture, data + Tex + index * T, controls[65 + index]); break;
            default: throw std::invalid_argument("Unsupported control group");
            }
        }
        for (float& value : geometry) value = std::clamp(value, limits[5], limits[6]);
        for (float& value : texture) value = std::clamp(value, limits[7], limits[8]);
        std::copy(geometry.begin(), geometry.end(), output);
        std::copy(asymmetry.begin(), asymmetry.end(), output + G);
        std::copy(texture.begin(), texture.end(), output + G + A);
        return 0;
    } catch (...) { return 1; }
}

// Input modes are already expanded float32 xyz arrays, in symmetric then
// asymmetric order. This is the position stage only: no normals or upload.
extern "C" __declspec(dllexport) int ChrFaceGenEvaluateGeometryV1(
    const float* base, size_t baseCount, const float* modes, size_t modesCount,
    const float* coefficients, size_t coefficientCount, size_t vertexCount,
    float* output, size_t outputCount) noexcept {
    try {
        Require(base && modes && coefficients && output);
        Require(vertexCount > 0 && vertexCount <= 1000000);
        Require(coefficientCount > 0 && coefficientCount <= 4096);
        Require(vertexCount * coefficientCount <= 8000000);
        const size_t components = vertexCount * 3;
        Require(baseCount == components && outputCount == components);
        Require(modesCount == coefficientCount * components);
        for (size_t i = 0; i < components; ++i) Finite(base[i]);
        for (size_t i = 0; i < modesCount; ++i) Finite(modes[i]);
        for (size_t i = 0; i < coefficientCount; ++i) Finite(coefficients[i]);
        std::vector<float> delta(components, 0.0f);
        for (size_t mode = 0; mode < coefficientCount; ++mode) {
            const float coefficient = coefficients[mode];
            if (coefficient == 0) continue;
            for (size_t i = 0; i < components; ++i)
                delta[i] = Finite(Finite(coefficient * modes[mode * components + i]) + delta[i]);
        }
        for (size_t i = 0; i < components; ++i) delta[i] = Finite(delta[i] + base[i]);
        std::copy(delta.begin(), delta.end(), output);
        return 0;
    } catch (...) { return 1; }
}

// Caller supplies TRI-order positions after named morphs, before Z reflection.
// Both outputs remain untouched unless the entire CPU calculation succeeds.
extern "C" __declspec(dllexport) int ChrFaceGenBuildSurfaceV1(
    const float* positions, size_t positionCount,
    const uint32_t* triangles, size_t triangleIndexCount,
    const uint32_t* quads, size_t quadIndexCount, size_t vertexCount,
    float* outputPositions, size_t outputPositionCount,
    uint8_t* outputNormals, size_t outputNormalBytes) noexcept {
    try {
        Require(positions && outputPositions && outputNormals);
        Require(vertexCount > 0 && vertexCount <= 1000000);
        Require(triangleIndexCount <= 6000000 && triangleIndexCount % 3 == 0);
        Require(quadIndexCount <= 8000000 && quadIndexCount % 4 == 0);
        Require(triangleIndexCount / 3 + quadIndexCount / 4 <= 2000000);
        Require((triangles || triangleIndexCount == 0) && (quads || quadIndexCount == 0));
        const size_t components = vertexCount * 3;
        Require(positionCount == components && outputPositionCount == components);
        Require(outputNormalBytes == vertexCount * 4);
        for (size_t i = 0; i < components; ++i) Finite(positions[i]);
        for (size_t i = 0; i < triangleIndexCount; ++i) Require(triangles[i] < vertexCount);
        for (size_t i = 0; i < quadIndexCount; ++i) Require(quads[i] < vertexCount);
        std::vector<float> result(positions, positions + components);
        std::vector<Vector<3>> accumulated(vertexCount, Vector<3>{0.0f, 0.0f, 1.0f});
        std::vector<uint8_t> packed(outputNormalBytes);
        for (size_t i = 0; i < vertexCount; ++i) result[i * 3 + 2] = Finite(result[i * 3 + 2] * -1.0f);

        auto crossAt = [&](uint32_t first, uint32_t second, uint32_t origin) {
            Vector<3> u{}, v{};
            for (size_t k = 0; k < 3; ++k) {
                u[k] = Finite(result[static_cast<size_t>(first) * 3 + k] - result[static_cast<size_t>(origin) * 3 + k]);
                v[k] = Finite(result[static_cast<size_t>(second) * 3 + k] - result[static_cast<size_t>(origin) * 3 + k]);
            }
            return Vector<3>{Finite(Finite(u[1] * v[2]) - Finite(v[1] * u[2])),
                             Finite(Finite(u[2] * v[0]) - Finite(u[0] * v[2])),
                             Finite(Finite(v[1] * u[0]) - Finite(u[1] * v[0]))};
        };
        auto faceLength = [](const Vector<3>& v) {
            return Finite(std::sqrt(Finite(Finite(Finite(v[1] * v[1]) + Finite(v[0] * v[0])) + Finite(v[2] * v[2]))));
        };
        auto accumulate = [&](const Vector<3>& cross, float length, uint32_t a, uint32_t b, uint32_t c) {
            if (length <= 0.0f) return;
            const float inverse = Finite(1.0f / length);
            Vector<3> contribution{};
            for (size_t k = 0; k < 3; ++k) contribution[k] = Finite(cross[k] * inverse);
            for (uint32_t index : {a, b, c})
                for (size_t k = 0; k < 3; ++k)
                    accumulated[index][k] = Finite(contribution[k] + accumulated[index][k]);
        };
        for (size_t i = 0; i < triangleIndexCount; i += 3) {
            const uint32_t a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            auto cross = crossAt(b, a, c);
            accumulate(cross, faceLength(cross), a, b, c);
        }
        for (size_t i = 0; i < quadIndexCount; i += 4) {
            const uint32_t a = quads[i], b = quads[i + 1], c = quads[i + 2], d = quads[i + 3];
            auto first = crossAt(b, a, c);
            const float firstLength = faceLength(first);
            accumulate(first, firstLength, a, b, c);
            // Observed ER behavior: second cross uses a/b/d but adds to b/c/d,
            // and reuses the first length rather than normalizing separately.
            accumulate(crossAt(b, a, d), firstLength, b, c, d);
        }
        const uint32_t scaleBits = 0x3efeff19;
        float packScale;
        std::memcpy(&packScale, &scaleBits, sizeof(packScale));
        for (size_t i = 0; i < vertexCount; ++i) {
            const auto& v = accumulated[i];
            const float squared = Finite(Finite(Finite(v[0] * v[0]) + Finite(v[2] * v[2])) + Finite(Finite(v[1] * v[1]) + 0.0f));
            const float length = Finite(std::sqrt(squared));
            for (size_t k = 0; k < 3; ++k) {
                const float n = length == 0.0f ? 0.0f : Finite(v[k] / length);
                Require(n >= -1.0f && n <= 1.0f);
                const float encoded = Finite(Finite(Finite(n * packScale) + packScale) * 255.0f);
                packed[i * 4 + k] = static_cast<uint8_t>(encoded);
            }
            packed[i * 4 + 3] = 127;
        }
        std::copy(result.begin(), result.end(), outputPositions);
        std::copy(packed.begin(), packed.end(), outputNormals);
        return 0;
    } catch (...) { return 1; }
}

// Original CPU attachment stage. No actor, bone, matrix or engine calls.
// Groups are triples: identifier (0..4), first record, record count.
// Output is five translation float4s followed by five scale float4s.
// Missing/empty groups and disabled calls leave corresponding output untouched.
extern "C" __declspec(dllexport) int ChrFaceGenEvaluateAttachmentsV1(
    const float* positions, size_t positionCount,
    const float* baselines, size_t baselineCount,
    const uint32_t* indices, size_t indexCount,
    const uint32_t* groups, size_t groupWordCount,
    const float* sumSeed, size_t sumSeedCount,
    const float* scaleSeed, size_t scaleSeedCount,
    uint32_t disabled, float* output, size_t outputCount) noexcept {
    try {
        Require(output && outputCount == 40 && disabled <= 1);
        if (disabled == 1) return 0;
        Require(groupWordCount <= 15 && groupWordCount % 3 == 0);
        Require(groups || groupWordCount == 0);
        Require(indexCount <= 5 * 65535 && baselineCount == indexCount * 3);
        std::array<bool, 5> seen{}, active{};
        for (size_t g = 0; g < groupWordCount; g += 3) {
            const uint32_t id = groups[g], first = groups[g + 1], count = groups[g + 2];
            Require(id < 5 && !seen[id]);
            seen[id] = true;
            Require(count <= 65535 && first <= indexCount && count <= indexCount - first);
            active[id] = count != 0;
        }
        if (std::none_of(active.begin(), active.end(), [](bool x) { return x; })) return 0;
        Require(positions && positionCount > 0 && positionCount <= 3000000 && positionCount % 3 == 0);
        Require(baselines && indices && sumSeed && scaleSeed && sumSeedCount == 4 && scaleSeedCount == 4);
        for (size_t i = 0; i < positionCount; ++i) Finite(positions[i]);
        for (size_t i = 0; i < baselineCount; ++i) Finite(baselines[i]);
        for (size_t i = 0; i < indexCount; ++i) Require(indices[i] < positionCount / 3);
        for (size_t i = 0; i < 4; ++i) {
            Finite(sumSeed[i]);
            Require(std::isfinite(scaleSeed[i]) || (std::isinf(scaleSeed[i]) && scaleSeed[i] < 0));
        }
        const uint32_t epsilonBits = 0x3a83126f;
        float epsilon;
        std::memcpy(&epsilon, &epsilonBits, sizeof(epsilon));
        Vector<40> result{};
        for (size_t g = 0; g < groupWordCount; g += 3) {
            const size_t id = groups[g], first = groups[g + 1], count = groups[g + 2];
            if (count == 0) continue;
            float x = sumSeed[0], y = sumSeed[1], z = 0.0f;
            Vector<3> scale = Read<3>(scaleSeed);
            for (size_t r = first; r < first + count; ++r) {
                const float* base = baselines + r * 3;
                const float* current = positions + static_cast<size_t>(indices[r]) * 3;
                x = Finite(x + Finite(current[0] - base[0]));
                y = Finite(y + Finite(current[1] - base[1]));
                const float dz = Finite(current[2] - base[2]);
                z = dz > z ? dz : z; // Equal values retain previous peak.
                for (size_t axis = 0; axis < 3; ++axis) {
                    const float ratio = std::abs(base[axis]) > epsilon ? Finite(current[axis] / base[axis]) : 1.0f;
                    scale[axis] = scale[axis] > ratio ? scale[axis] : ratio; // Tie takes new ratio.
                }
            }
            const float n = static_cast<float>(count);
            result[id * 4] = Finite(x / n);
            result[id * 4 + 1] = Finite(y / n);
            result[id * 4 + 2] = Finite(-z);
            result[id * 4 + 3] = 0.0f;
            for (size_t axis = 0; axis < 3; ++axis) result[20 + id * 4 + axis] = Finite(scale[axis]);
            result[20 + id * 4 + 3] = 1.0f;
        }
        // No output (including earlier groups) is committed until every group succeeds.
        for (size_t id = 0; id < 5; ++id) if (active[id]) {
            std::copy_n(result.data() + id * 4, 4, output + id * 4);
            std::copy_n(result.data() + 20 + id * 4, 4, output + 20 + id * 4);
        }
        return 0;
    } catch (...) { return 1; }
}
