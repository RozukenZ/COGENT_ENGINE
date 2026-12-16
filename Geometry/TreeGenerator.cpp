#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "TreeGenerator.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>

namespace Cogent::Geometry {

namespace {

struct TreeRng {
    uint32_t state;
    explicit TreeRng(uint32_t s) : state(s == 0u ? 0x6D2B79F5u : (s * 747796405u + 2891336453u)) {}
    uint32_t nextU32() {
        uint32_t x = state;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        state = x;
        return x;
    }
    float next01() {
        return static_cast<float>((nextU32() >> 8u) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    }
    float nextRange(float lo, float hi) {
        return lo + (hi - lo) * next01();
    }
};

inline void BuildOrthonormalBasis(const glm::vec3& dir, glm::vec3& outRight, glm::vec3& outUp) {
    const glm::vec3 d = glm::normalize(dir);
    const glm::vec3 ref = (std::abs(d.z) < 0.92f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    outRight = glm::normalize(glm::cross(d, ref));
    outUp    = glm::normalize(glm::cross(outRight, d));
}

// Emit a watertight tapered cylinder frustum from p0 (radius r0) to p1 (radius r1)
void AppendTaperedSegment(
    std::vector<Vertex>& verts,
    std::vector<uint32_t>& indices,
    const glm::vec3& p0,
    const glm::vec3& p1,
    float r0,
    float r1,
    int sides,
    const glm::vec3& col0,
    const glm::vec3& col1,
    float vBase)
{
    const glm::vec3 diff = p1 - p0;
    const float len = glm::length(diff);
    if (len < 1e-4f || r0 < 1e-4f || r1 < 1e-4f) return;

    const int S = std::clamp(sides, 5, 12);
    glm::vec3 right(1.0f, 0.0f, 0.0f), up(0.0f, 1.0f, 0.0f);
    BuildOrthonormalBasis(diff / len, right, up);

    const uint32_t base = static_cast<uint32_t>(verts.size());
    constexpr float kTwoPi = 6.28318530718f;

    for (int i = 0; i <= S; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(S);
        const float ang = u * kTwoPi;
        const glm::vec3 radial = right * std::cos(ang) + up * std::sin(ang);

        Vertex vb{};
        vb.pos      = p0 + radial * r0;
        vb.normal   = glm::normalize(radial);
        vb.color    = col0;
        vb.texCoord = glm::vec2(u, vBase);
        verts.push_back(vb);

        Vertex vt{};
        vt.pos      = p1 + radial * r1;
        vt.normal   = glm::normalize(radial);
        vt.color    = col1;
        vt.texCoord = glm::vec2(u, vBase + len);
        verts.push_back(vt);
    }

    for (int i = 0; i < S; ++i) {
        const uint32_t b0 = base + static_cast<uint32_t>(i * 2);
        const uint32_t t0 = b0 + 1u;
        const uint32_t b1 = b0 + 2u;
        const uint32_t t1 = b0 + 3u;

        indices.push_back(b0); indices.push_back(b1); indices.push_back(t1);
        indices.push_back(b0); indices.push_back(t1); indices.push_back(t0);
    }
}

// Emit an organic low-poly volumetric leaf canopy cluster (sculpted octahedron-icosahedron crown puff)
void AppendLeafCluster(
    std::vector<Vertex>& verts,
    std::vector<uint32_t>& indices,
    const glm::vec3& center,
    float radius,
    const glm::vec3& baseColor,
    TreeRng& rng)
{
    if (radius < 0.05f) return;

    // 12-vertex icosahedron-like sculpted foliage puff (20 crisp outward triangles, 0 degenerate!)
    const float phi = 1.61803398875f;
    const glm::vec3 rawPts[12] = {
        {-1,  phi, 0}, { 1,  phi, 0}, {-1, -phi, 0}, { 1, -phi, 0},
        { 0, -1,  phi}, { 0,  1,  phi}, { 0, -1, -phi}, { 0,  1, -phi},
        { phi, 0, -1}, { phi, 0,  1}, {-phi, 0, -1}, {-phi, 0,  1}
    };
    static constexpr uint32_t kIcoFaces[20][3] = {
        {0,11,5}, {0,5,1},  {0,1,7},   {0,7,10}, {0,10,11},
        {1,5,9},  {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
        {3,9,4},  {3,4,2},  {3,2,6},   {3,6,8},  {3,8,9},
        {4,9,5},  {2,4,11}, {6,2,10},  {8,6,7},  {9,8,1}
    };

    // Slight random anisotropic puff orientation & Z-squashing for natural botanical silhouette
    const float yaw = rng.nextRange(0.0f, 6.2831853f);
    const float cY = std::cos(yaw), sY = std::sin(yaw);
    const float sx = radius * rng.nextRange(0.88f, 1.18f);
    const float sy = radius * rng.nextRange(0.88f, 1.18f);
    const float sz = radius * rng.nextRange(0.68f, 0.95f);

    const uint32_t base = static_cast<uint32_t>(verts.size());
    for (int i = 0; i < 12; ++i) {
        const glm::vec3 n0 = glm::normalize(rawPts[i]);
        const glm::vec3 rotN(n0.x * cY - n0.y * sY, n0.x * sY + n0.y * cY, n0.z);
        const float jitter = rng.nextRange(0.86f, 1.12f);
        const glm::vec3 offset(rotN.x * sx * jitter, rotN.y * sy * jitter, rotN.z * sz * jitter);

        Vertex v{};
        v.pos    = center + offset;
        v.normal = glm::normalize(offset);
        // Sunlit top vs deeper shadowed underside canopy tinting!
        const float sunShade = 0.72f + 0.38f * std::clamp(v.normal.z * 0.5f + 0.5f, 0.0f, 1.0f);
        v.color    = glm::clamp(baseColor * sunShade, glm::vec3(0.02f), glm::vec3(1.0f));
        v.texCoord = glm::vec2(v.normal.x * 0.5f + 0.5f, v.normal.y * 0.5f + 0.5f);
        verts.push_back(v);
    }

    for (int f = 0; f < 20; ++f) {
        indices.push_back(base + kIcoFaces[f][0]);
        indices.push_back(base + kIcoFaces[f][1]);
        indices.push_back(base + kIcoFaces[f][2]);
    }
}

inline glm::vec3 SpeciesLeafColor(TreeSpeciesPreset sp, TreeRng& rng) {
    const float v = rng.nextRange(-0.06f, 0.06f);
    switch (sp) {
        case TreeSpeciesPreset::AlpinePine:
            return glm::clamp(glm::vec3(0.11f + v * 0.4f, 0.34f + v, 0.16f + v * 0.5f), glm::vec3(0.04f), glm::vec3(0.95f));
        case TreeSpeciesPreset::AutumnMaple:
            return glm::clamp(glm::vec3(0.82f + v, 0.36f + v * 1.4f, 0.09f), glm::vec3(0.04f), glm::vec3(0.98f));
        case TreeSpeciesPreset::SakuraBloom:
            return glm::clamp(glm::vec3(0.95f + v * 0.4f, 0.66f + v, 0.76f + v * 0.6f), glm::vec3(0.10f), glm::vec3(1.0f));
        case TreeSpeciesPreset::OakBroadleaf:
        default:
            return glm::clamp(glm::vec3(0.19f + v, 0.50f + v * 1.3f, 0.15f + v * 0.5f), glm::vec3(0.04f), glm::vec3(0.95f));
    }
}

} // namespace

float TreeGenerator::ComputePipeModelRadius(const std::vector<float>& childRadii, float exponent) {
    if (childRadii.empty()) return 0.0f;
    const double n = static_cast<double>(std::clamp(exponent, 1.5f, 3.5f));
    double sumPow = 0.0;
    for (float r : childRadii) {
        if (r > 0.0f) {
            sumPow += std::pow(static_cast<double>(r), n);
        }
    }
    if (sumPow <= 1e-18) return 0.0f;
    return static_cast<float>(std::pow(sumPow, 1.0 / n));
}

std::string TreeGenerator::ExpandLSystem(
    const std::string& axiom,
    int iterations,
    uint32_t seed,
    bool stochastic)
{
    TreeRng rng(seed ^ 0x51A7F00Du);
    std::string cur = axiom;
    const int iters = std::clamp(iterations, 0, 5);
    for (int it = 0; it < iters; ++it) {
        std::string next;
        next.reserve(std::min<size_t>(cur.size() * 6u, 32768u));
        for (char c : cur) {
            if (c == 'F') {
                if (!stochastic) {
                    next += "F[+F]F[-F]F";
                } else {
                    const float p = rng.next01();
                    if (p < 0.34f)      next += "F[+&F][/\\-F]F";
                    else if (p < 0.67f) next += "F[-^F][\\+F]F";
                    else                next += "F[+F][-^F][\\&F]F";
                }
            } else {
                next.push_back(c);
            }
            if (next.size() >= 24000u) break;
        }
        cur = std::move(next);
    }
    return cur;
}

glm::vec3 TreeGenerator::ComputeColonizationDirection(
    const glm::vec3& nodePos,
    const std::vector<glm::vec3>& attractors)
{
    glm::vec3 sumDir(0.0f);
    for (const auto& a : attractors) {
        const glm::vec3 diff = a - nodePos;
        const float len = glm::length(diff);
        if (len > 1e-6f) {
            sumDir += diff / len;
        }
    }
    const float totalLen = glm::length(sumDir);
    if (totalLen < 1e-6f) {
        return glm::vec3(0.0f, 0.0f, 1.0f);
    }
    return sumDir / totalLen;
}

std::vector<TreeBranchNode> TreeGenerator::buildSpaceColonizationSkeleton(const TreeConfig& cfg) {
    TreeRng rng(cfg.seed);

    const float H      = std::clamp(cfg.height, 2.5f, 24.0f);
    const float crownR = std::clamp(cfg.crownRadius, 1.0f, 10.0f);
    const int   nAttr  = std::clamp(cfg.attractorCount, 24, 500);
    const float segLen = std::clamp(cfg.segmentLength, 0.20f, 1.40f);
    const float dKill  = std::max(segLen * 1.15f, cfg.killRadius);
    const float dInf   = std::max(dKill * 2.4f, cfg.influenceRadius);

    // Crown envelope Z range (trunk occupies bottom ~30% of tree height)
    const float trunkTopZ = H * (cfg.species == TreeSpeciesPreset::AlpinePine ? 0.22f : 0.34f);
    const float crownMidZ = 0.5f * (trunkTopZ + H);
    const float crownHalfZ = std::max(0.8f, 0.5f * (H - trunkTopZ));

    // 1. Seed crown attraction points inside species-shaped 3D envelope
    std::vector<glm::vec3> attractors;
    attractors.reserve(static_cast<size_t>(nAttr));
    int guard = 0;
    while (static_cast<int>(attractors.size()) < nAttr && guard < nAttr * 16) {
        ++guard;
        const float ux = rng.nextRange(-1.0f, 1.0f);
        const float uy = rng.nextRange(-1.0f, 1.0f);
        const float uz = rng.nextRange(-1.0f, 1.0f);

        if (cfg.species == TreeSpeciesPreset::AlpinePine) {
            // Conical crown envelope tapering toward apex at Z = H
            const float zNorm = (uz + 1.0f) * 0.5f; // 0 at base, 1 at apex
            const float coneR = std::max(0.08f, 1.0f - zNorm * 0.92f);
            if (ux * ux + uy * uy <= coneR * coneR) {
                attractors.emplace_back(ux * crownR, uy * crownR, trunkTopZ + zNorm * (H - trunkTopZ));
            }
        } else {
            // Broad ellipsoidal canopy envelope
            if (ux * ux + uy * uy + uz * uz <= 1.0f) {
                attractors.emplace_back(ux * crownR, uy * crownR, crownMidZ + uz * crownHalfZ);
            }
        }
    }

    // 2. Grow main trunk from root (0,0,0) up into the influence zone of the crown
    std::vector<TreeBranchNode> nodes;
    nodes.reserve(static_cast<size_t>(nAttr * 3 + 32));
    {
        TreeBranchNode root{};
        root.position    = glm::vec3(0.0f, 0.0f, 0.0f);
        root.growDir     = glm::vec3(0.0f, 0.0f, 1.0f);
        root.parentIndex = -1;
        root.depth       = 0;
        nodes.push_back(root);
    }

    const int maxTrunkSteps = static_cast<int>(std::ceil(H / segLen));
    for (int step = 0; step < maxTrunkSteps; ++step) {
        const glm::vec3 curPos = nodes.back().position;
        bool inRange = false;
        for (const auto& a : attractors) {
            if (glm::length(a - curPos) <= dInf) {
                inRange = true;
                break;
            }
        }
        if (inRange && curPos.z >= trunkTopZ * 0.72f) break;

        TreeBranchNode next{};
        // Subtle organic trunk sway
        const glm::vec3 sway(rng.nextRange(-0.08f, 0.08f), rng.nextRange(-0.08f, 0.08f), 1.0f);
        next.growDir     = glm::normalize(sway);
        next.position    = curPos + next.growDir * segLen;
        next.parentIndex = static_cast<int32_t>(nodes.size()) - 1;
        next.depth       = nodes.back().depth + 1;
        nodes.back().isTip = false;
        nodes.push_back(next);
    }

    // 3. Space Colonization iterative growth (Runions et al., 2007)
    const int maxNodes = std::min(900, nAttr * 4 + 96);
    std::vector<glm::vec3> pullAccum;
    std::vector<int>       pullCount;
    std::vector<uint8_t>   attrAlive(attractors.size(), 1u);

    for (int iter = 0; iter < 90 && static_cast<int>(nodes.size()) < maxNodes; ++iter) {
        const size_t curCount = nodes.size();
        pullAccum.assign(curCount, glm::vec3(0.0f));
        pullCount.assign(curCount, 0);

        int aliveCount = 0;
        for (size_t ai = 0; ai < attractors.size(); ++ai) {
            if (!attrAlive[ai]) continue;
            ++aliveCount;

            int bestNode = -1;
            float bestDistSq = dInf * dInf;
            for (size_t ni = 0; ni < curCount; ++ni) {
                const glm::vec3 diff = attractors[ai] - nodes[ni].position;
                const float d2 = glm::dot(diff, diff);
                if (d2 < dKill * dKill) {
                    attrAlive[ai] = 0u;
                    bestNode = -1;
                    break;
                }
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    bestNode = static_cast<int>(ni);
                }
            }

            if (bestNode >= 0 && attrAlive[ai]) {
                const glm::vec3 diff = attractors[ai] - nodes[static_cast<size_t>(bestNode)].position;
                const float len = std::sqrt(std::max(1e-10f, bestDistSq));
                pullAccum[static_cast<size_t>(bestNode)] += diff / len;
                pullCount[static_cast<size_t>(bestNode)] += 1;
            }
        }

        if (aliveCount == 0) break;

        bool spawnedAny = false;
        for (size_t ni = 0; ni < curCount && static_cast<int>(nodes.size()) < maxNodes; ++ni) {
            if (pullCount[ni] == 0) continue;

            glm::vec3 avgDir = pullAccum[ni];
            const float aLen = glm::length(avgDir);
            if (aLen < 1e-5f) continue;
            avgDir /= aLen;

            // Small random organic perturbation prevents exact attractor ping-pong stalling
            avgDir = glm::normalize(avgDir + glm::vec3(
                rng.nextRange(-0.08f, 0.08f),
                rng.nextRange(-0.08f, 0.08f),
                rng.nextRange(0.02f, 0.12f) // gentle upward phototropism
            ));

            const glm::vec3 newPos = nodes[ni].position + avgDir * segLen;

            // Avoid duplicating an already-existing child in the exact same spot
            bool tooClose = false;
            for (size_t k = 0; k < nodes.size(); ++k) {
                if (glm::length(nodes[k].position - newPos) < segLen * 0.35f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) continue;

            TreeBranchNode child{};
            child.position    = newPos;
            child.growDir     = avgDir;
            child.parentIndex = static_cast<int32_t>(ni);
            child.depth       = nodes[ni].depth + 1;
            child.isTip       = true;
            nodes[ni].isTip   = false;
            nodes.push_back(child);
            spawnedAny = true;
        }

        if (!spawnedAny) break;
    }

    return nodes;
}

std::vector<TreeBranchNode> TreeGenerator::buildLSystemSkeleton(const TreeConfig& cfg) {
    TreeRng rng(cfg.seed ^ 0x13579BDFu);

    const int iters = std::clamp(cfg.lsystemIterations, 2, 4);
    const std::string grammar = ExpandLSystem("F", iters, cfg.seed, true);

    const float H = std::clamp(cfg.height, 2.5f, 24.0f);
    const float angleRad = glm::radians(std::clamp(cfg.branchAngleDeg, 12.0f, 55.0f));
    const float baseStep = H / std::pow(2.15f, static_cast<float>(iters));

    struct TurtleState {
        glm::vec3 pos{ 0.0f };
        glm::vec3 heading{ 0.0f, 0.0f, 1.0f }; // +Z up
        glm::vec3 left{ 0.0f, 1.0f, 0.0f };
        glm::vec3 up{ 1.0f, 0.0f, 0.0f };
        int32_t   nodeIdx = 0;
        int       depth   = 0;
        float     stepLen = 1.0f;
    };

    auto rotateAround = [](const glm::vec3& v, const glm::vec3& axis, float rad) -> glm::vec3 {
        const float c = std::cos(rad), s = std::sin(rad);
        return v * c + glm::cross(axis, v) * s + axis * glm::dot(axis, v) * (1.0f - c);
    };

    std::vector<TreeBranchNode> nodes;
    nodes.reserve(512);
    {
        TreeBranchNode root{};
        root.position    = glm::vec3(0.0f);
        root.growDir     = glm::vec3(0.0f, 0.0f, 1.0f);
        root.parentIndex = -1;
        root.depth       = 0;
        nodes.push_back(root);
    }

    // Add initial lower trunk before grammar branches kick in
    TurtleState cur{};
    cur.stepLen = std::clamp(baseStep, 0.25f, 1.6f);
    for (int t = 0; t < 2; ++t) {
        TreeBranchNode tr{};
        tr.position    = cur.pos + cur.heading * (cur.stepLen * 0.9f);
        tr.growDir     = cur.heading;
        tr.parentIndex = cur.nodeIdx;
        tr.depth       = cur.depth + 1;
        nodes[static_cast<size_t>(cur.nodeIdx)].isTip = false;
        cur.nodeIdx = static_cast<int32_t>(nodes.size());
        cur.pos     = tr.position;
        cur.depth   = tr.depth;
        nodes.push_back(tr);
    }

    std::vector<TurtleState> stack;
    stack.reserve(64);
    constexpr size_t kMaxNodes = 700u;

    for (char c : grammar) {
        if (nodes.size() >= kMaxNodes) break;
        const float a = angleRad * rng.nextRange(0.82f, 1.18f);

        if (c == 'F') {
            const glm::vec3 nextPos = cur.pos + cur.heading * cur.stepLen;
            TreeBranchNode nb{};
            nb.position    = nextPos;
            nb.growDir     = glm::normalize(cur.heading);
            nb.parentIndex = cur.nodeIdx;
            nb.depth       = cur.depth + 1;
            nb.isTip       = true;
            nodes[static_cast<size_t>(cur.nodeIdx)].isTip = false;
            cur.nodeIdx = static_cast<int32_t>(nodes.size());
            cur.pos     = nextPos;
            cur.depth   = nb.depth;
            cur.stepLen = std::max(0.22f, cur.stepLen * 0.90f);
            nodes.push_back(nb);
        } else if (c == '+') { // Yaw left around Up
            cur.heading = glm::normalize(rotateAround(cur.heading, cur.up, a));
            cur.left    = glm::normalize(rotateAround(cur.left,    cur.up, a));
        } else if (c == '-') { // Yaw right around Up
            cur.heading = glm::normalize(rotateAround(cur.heading, cur.up, -a));
            cur.left    = glm::normalize(rotateAround(cur.left,    cur.up, -a));
        } else if (c == '&') { // Pitch down around Left
            cur.heading = glm::normalize(rotateAround(cur.heading, cur.left, a));
            cur.up      = glm::normalize(rotateAround(cur.up,      cur.left, a));
        } else if (c == '^') { // Pitch up around Left
            cur.heading = glm::normalize(rotateAround(cur.heading, cur.left, -a));
            cur.up      = glm::normalize(rotateAround(cur.up,      cur.left, -a));
        } else if (c == '/') { // Roll CW around Heading
            cur.left = glm::normalize(rotateAround(cur.left, cur.heading, a * 1.4f));
            cur.up   = glm::normalize(rotateAround(cur.up,   cur.heading, a * 1.4f));
        } else if (c == '\\') { // Roll CCW around Heading
            cur.left = glm::normalize(rotateAround(cur.left, cur.heading, -a * 1.4f));
            cur.up   = glm::normalize(rotateAround(cur.up,   cur.heading, -a * 1.4f));
        } else if (c == '[') {
            stack.push_back(cur);
            cur.stepLen = std::max(0.20f, cur.stepLen * 0.84f);
        } else if (c == ']') {
            if (!stack.empty()) {
                cur = stack.back();
                stack.pop_back();
            }
        }
    }

    return nodes;
}

bool TreeGenerator::applyDaVinciPipeModel(std::vector<TreeBranchNode>& nodes, const TreeConfig& cfg) {
    if (nodes.empty()) return false;
    const size_t N = nodes.size();

    // Build children adjacency list (nodes are guaranteed topological: parentIndex < childIndex)
    std::vector<std::vector<int32_t>> children(N);
    for (size_t i = 1; i < N; ++i) {
        const int32_t p = nodes[i].parentIndex;
        if (p >= 0 && static_cast<size_t>(p) < N) {
            children[static_cast<size_t>(p)].push_back(static_cast<int32_t>(i));
        }
    }

    const float tipR = std::clamp(cfg.tipRadius, 0.015f, 0.12f);
    const float expN = std::clamp(cfg.pipeExponent, 1.8f, 3.0f);

    // Bottom-up pass: r_parent = (sum r_child^n)^(1/n), with subtle 1.04x trunk taper on single-child segments
    for (int i = static_cast<int>(N) - 1; i >= 0; --i) {
        auto& node = nodes[static_cast<size_t>(i)];
        const auto& ch = children[static_cast<size_t>(i)];
        if (ch.empty()) {
            node.radius = tipR;
            node.isTip  = true;
        } else {
            node.isTip = false;
            std::vector<float> childRadii;
            childRadii.reserve(ch.size());
            float maxChildR = 0.0f;
            for (int32_t cIdx : ch) {
                const float cr = nodes[static_cast<size_t>(cIdx)].radius;
                childRadii.push_back(cr);
                maxChildR = std::max(maxChildR, cr);
            }
            float rParent = ComputePipeModelRadius(childRadii, expN);
            // Ensure strictly monotonic root->tip decrease even along unbranched single-child trunk segments!
            const float minTaperR = maxChildR * 1.04f + 0.001f;
            node.radius = std::max(rParent, minTaperR);
        }
    }

    // Verify strict monotonicity on every single parent -> child edge
    bool monotonic = true;
    for (size_t i = 1; i < N; ++i) {
        const int32_t p = nodes[i].parentIndex;
        if (p >= 0 && static_cast<size_t>(p) < N) {
            if (nodes[static_cast<size_t>(p)].radius <= nodes[i].radius) {
                monotonic = false;
                break;
            }
        }
    }
    return monotonic;
}

TreeMeshOutput TreeGenerator::GenerateTree(const TreeConfig& cfg) {
    auto t0 = std::chrono::steady_clock::now();

    TreeMeshOutput out{};
    out.skeleton = (cfg.algorithm == TreeAlgorithm::LSystem)
        ? buildLSystemSkeleton(cfg)
        : buildSpaceColonizationSkeleton(cfg);

    const bool monotonic = applyDaVinciPipeModel(out.skeleton, cfg);

    TreeRng rng(cfg.seed ^ 0xCAFEBABEu);
    const glm::vec3 barkBase(0.24f, 0.17f, 0.11f);
    const glm::vec3 barkUpper(0.38f, 0.29f, 0.20f);
    const float maxZ = std::max(1.0f, cfg.height);

    out.vertices.reserve(out.skeleton.size() * 20u);
    out.indices.reserve(out.skeleton.size() * 48u);

    int branchCount = 0;
    int leafClusters = 0;
    float minTipR = std::numeric_limits<float>::max();

    for (size_t i = 1; i < out.skeleton.size(); ++i) {
        const auto& child = out.skeleton[i];
        if (child.parentIndex < 0 || static_cast<size_t>(child.parentIndex) >= out.skeleton.size()) continue;
        const auto& parent = out.skeleton[static_cast<size_t>(child.parentIndex)];

        const float h0 = std::clamp(parent.position.z / maxZ, 0.0f, 1.0f);
        const float h1 = std::clamp(child.position.z / maxZ, 0.0f, 1.0f);
        const glm::vec3 c0 = glm::mix(barkBase, barkUpper, h0);
        const glm::vec3 c1 = glm::mix(barkBase, barkUpper, h1);

        // Adapt radial sides down slightly on tiny twigs for high FPS while keeping thick trunks smooth
        const int sides = (parent.radius > 0.10f) ? cfg.radialSides : std::max(5, cfg.radialSides - 2);
        AppendTaperedSegment(
            out.vertices, out.indices,
            parent.position, child.position,
            parent.radius, child.radius,
            sides, c0, c1,
            static_cast<float>(parent.depth) * 0.5f
        );
        ++branchCount;

        if (child.isTip) {
            minTipR = std::min(minTipR, child.radius);
            if (cfg.includeLeaves) {
                const float leafR = std::clamp(cfg.crownRadius * 0.24f * rng.nextRange(0.75f, 1.25f), 0.35f, 1.25f);
                AppendLeafCluster(out.vertices, out.indices, child.position, leafR, SpeciesLeafColor(cfg.species, rng), rng);
                ++leafClusters;
            }
        }
    }

    // Validate 0 NaN & 0 degenerate triangles
    uint32_t nanCnt = 0;
    uint32_t degCnt = 0;
    for (const auto& v : out.vertices) {
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z) ||
            !std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z))
        {
            ++nanCnt;
        }
    }
    for (size_t i = 0; i + 2 < out.indices.size(); i += 3) {
        const glm::vec3& a = out.vertices[out.indices[i + 0]].pos;
        const glm::vec3& b = out.vertices[out.indices[i + 1]].pos;
        const glm::vec3& c = out.vertices[out.indices[i + 2]].pos;
        if (glm::length(glm::cross(b - a, c - a)) < 1e-7f) {
            ++degCnt;
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    out.stats.branchCount      = branchCount;
    out.stats.nodeCount        = static_cast<int>(out.skeleton.size());
    out.stats.leafClusterCount = leafClusters;
    out.stats.rootRadius       = out.skeleton.empty() ? 0.0f : out.skeleton[0].radius;
    out.stats.minTipRadius     = (minTipR < 1e8f) ? minTipR : 0.0f;
    out.stats.monotonicTaper   = monotonic;
    out.stats.vertexCount      = static_cast<uint32_t>(out.vertices.size());
    out.stats.triangleCount    = static_cast<uint32_t>(out.indices.size() / 3u);
    out.stats.nanCount         = nanCnt;
    out.stats.degenerateCount  = degCnt;
    out.stats.genTimeMs        = std::chrono::duration<float, std::milli>(t1 - t0).count();

    return out;
}

} // namespace Cogent::Geometry
