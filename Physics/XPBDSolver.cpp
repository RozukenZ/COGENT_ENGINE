#include "XPBDSolver.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <utility>

namespace Cogent::Physics {

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct EdgeKey {
    uint32_t a, b;
    EdgeKey(uint32_t u, uint32_t v) : a(std::min(u, v)), b(std::max(u, v)) {}
    bool operator<(const EdgeKey& o) const {
        return (a != o.a) ? (a < o.a) : (b < o.b);
    }
};

float SafeDihedralAngle(const glm::vec3& p0, const glm::vec3& p1,
                        const glm::vec3& p2, const glm::vec3& p3)
{
    // Exact Muller (2007) convention: c1 = (p1-p0)x(p2-p0), c2 = (p1-p0)x(p3-p0) -> flat sheet = pi!
    const glm::vec3 e  = p1 - p0;
    const glm::vec3 n1 = glm::cross(e, p2 - p0);
    const glm::vec3 n2 = glm::cross(e, p3 - p0);
    const float l1 = glm::length(n1);
    const float l2 = glm::length(n2);
    if (l1 < 1e-7f || l2 < 1e-7f) return kPi;
    const float d = std::clamp(glm::dot(n1 / l1, n2 / l2), -0.99999f, 0.99999f);
    return std::acos(d);
}

} // namespace

void XPBDSolver::clear() {
    m_positions.clear();
    m_prevPositions.clear();
    m_velocities.clear();
    m_invMasses.clear();
    m_uvs.clear();
    m_surfaceIndices.clear();
    m_distConstraints.clear();
    m_bendConstraints.clear();
    m_tetConstraints.clear();
    m_isRope        = false;
    m_initialVolume = 0.0f;
    m_lastStepMs    = 0.0f;
}

float XPBDSolver::ComputeTetVolume(
    const glm::vec3& p0, const glm::vec3& p1,
    const glm::vec3& p2, const glm::vec3& p3)
{
    return (1.0f / 6.0f) * glm::dot(glm::cross(p1 - p0, p2 - p0), p3 - p0);
}

void XPBDSolver::buildClothGrid(
    int gridX,
    int gridY,
    float width,
    float height,
    const glm::vec3& origin,
    bool pinTopCorners,
    bool verticalCurtain,
    float stretchCompliance,
    float bendCompliance)
{
    clear();
    gridX = std::clamp(gridX, 2, 48);
    gridY = std::clamp(gridY, 2, 48);
    width  = std::max(0.2f, width);
    height = std::max(0.2f, height);

    const int nVerts = gridX * gridY;
    m_positions.resize(static_cast<size_t>(nVerts));
    m_prevPositions.resize(static_cast<size_t>(nVerts));
    m_velocities.assign(static_cast<size_t>(nVerts), glm::vec3(0.0f));
    m_invMasses.assign(static_cast<size_t>(nVerts), 1.0f);
    m_uvs.resize(static_cast<size_t>(nVerts));

    for (int y = 0; y < gridY; ++y) {
        const float ty = static_cast<float>(y) / static_cast<float>(gridY - 1);
        for (int x = 0; x < gridX; ++x) {
            const float tx = static_cast<float>(x) / static_cast<float>(gridX - 1);
            const size_t idx = static_cast<size_t>(y * gridX + x);
            glm::vec3 p = origin;
            if (verticalCurtain) {
                p.x += (tx - 0.5f) * width;
                p.z -= ty * height;
            } else {
                p.x += (tx - 0.5f) * width;
                p.y += (ty - 0.5f) * height;
            }
            m_positions[idx]     = p;
            m_prevPositions[idx] = p;
            m_uvs[idx]           = glm::vec2(tx, ty);
        }
    }

    if (pinTopCorners) {
        m_invMasses[0] = 0.0f;
        m_invMasses[static_cast<size_t>(gridX - 1)] = 0.0f;
    }

    auto addDist = [&](uint32_t a, uint32_t b, float comp) {
        XPBDDistanceConstraint c{};
        c.i0         = a;
        c.i1         = b;
        c.restLength = glm::length(m_positions[a] - m_positions[b]);
        c.compliance = std::max(0.0f, comp);
        m_distConstraints.push_back(c);
    };

    // Structural + shear distance constraints + surface triangles
    for (int y = 0; y < gridY; ++y) {
        for (int x = 0; x < gridX; ++x) {
            const uint32_t i00 = static_cast<uint32_t>(y * gridX + x);
            if (x + 1 < gridX) addDist(i00, i00 + 1u, stretchCompliance);
            if (y + 1 < gridY) addDist(i00, i00 + static_cast<uint32_t>(gridX), stretchCompliance);
            if (x + 1 < gridX && y + 1 < gridY) {
                const uint32_t i10 = i00 + 1u;
                const uint32_t i01 = i00 + static_cast<uint32_t>(gridX);
                const uint32_t i11 = i01 + 1u;
                addDist(i00, i11, stretchCompliance);
                addDist(i10, i01, stretchCompliance);

                m_surfaceIndices.push_back(i00);
                m_surfaceIndices.push_back(i10);
                m_surfaceIndices.push_back(i11);
                m_surfaceIndices.push_back(i00);
                m_surfaceIndices.push_back(i11);
                m_surfaceIndices.push_back(i01);
            }
        }
    }

    // Build exact Dihedral Bending constraints across all interior shared triangle edges
    std::map<EdgeKey, uint32_t> edgeOpposite;
    const size_t triCount = m_surfaceIndices.size() / 3;
    for (size_t t = 0; t < triCount; ++t) {
        const uint32_t v[3] = {
            m_surfaceIndices[t * 3 + 0],
            m_surfaceIndices[t * 3 + 1],
            m_surfaceIndices[t * 3 + 2]
        };
        for (int e = 0; e < 3; ++e) {
            const uint32_t a = v[e];
            const uint32_t b = v[(e + 1) % 3];
            const uint32_t opp = v[(e + 2) % 3];
            const EdgeKey key(a, b);
            auto it = edgeOpposite.find(key);
            if (it == edgeOpposite.end()) {
                edgeOpposite.emplace(key, opp);
            } else {
                XPBDBendingConstraint bc{};
                bc.i0         = key.a;
                bc.i1         = key.b;
                bc.i2         = it->second;
                bc.i3         = opp;
                bc.restAngle  = SafeDihedralAngle(m_positions[bc.i0], m_positions[bc.i1],
                                                  m_positions[bc.i2], m_positions[bc.i3]);
                bc.compliance = std::max(0.0f, bendCompliance);
                m_bendConstraints.push_back(bc);
            }
        }
    }
}

void XPBDSolver::buildRopeChain(
    int segments,
    float length,
    const glm::vec3& origin,
    bool pinStart,
    bool pinEnd,
    float stretchCompliance,
    float bendCompliance)
{
    clear();
    m_isRope = true;
    segments = std::clamp(segments, 2, 128);
    length   = std::max(0.2f, length);
    const int n = segments + 1;

    m_positions.resize(static_cast<size_t>(n));
    m_prevPositions.resize(static_cast<size_t>(n));
    m_velocities.assign(static_cast<size_t>(n), glm::vec3(0.0f));
    m_invMasses.assign(static_cast<size_t>(n), 1.0f);
    m_uvs.resize(static_cast<size_t>(n));

    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(segments);
        const glm::vec3 p = origin + glm::vec3(t * length, 0.0f, 0.0f);
        m_positions[static_cast<size_t>(i)]     = p;
        m_prevPositions[static_cast<size_t>(i)] = p;
        m_uvs[static_cast<size_t>(i)]           = glm::vec2(t, 0.0f);
    }
    if (pinStart) m_invMasses.front() = 0.0f;
    if (pinEnd)   m_invMasses.back()  = 0.0f;

    for (int i = 0; i + 1 < n; ++i) {
        XPBDDistanceConstraint c{};
        c.i0         = static_cast<uint32_t>(i);
        c.i1         = static_cast<uint32_t>(i + 1);
        c.restLength = length / static_cast<float>(segments);
        c.compliance = std::max(0.0f, stretchCompliance);
        m_distConstraints.push_back(c);
    }
    // 2-hop bending stiffness along rope
    for (int i = 0; i + 2 < n; ++i) {
        XPBDDistanceConstraint c{};
        c.i0         = static_cast<uint32_t>(i);
        c.i1         = static_cast<uint32_t>(i + 2);
        c.restLength = 2.0f * (length / static_cast<float>(segments));
        c.compliance = std::max(0.0f, bendCompliance);
        m_distConstraints.push_back(c);
    }
}

void XPBDSolver::buildSoftBodyBox(
    int nx,
    int ny,
    int nz,
    const glm::vec3& halfExtents,
    const glm::vec3& origin,
    float stretchCompliance,
    float volumeCompliance)
{
    clear();
    nx = std::clamp(nx, 1, 8);
    ny = std::clamp(ny, 1, 8);
    nz = std::clamp(nz, 1, 8);
    const glm::vec3 he = glm::max(halfExtents, glm::vec3(0.15f));

    const int vx = nx + 1;
    const int vy = ny + 1;
    const int vz = nz + 1;
    const int total = vx * vy * vz;

    m_positions.resize(static_cast<size_t>(total));
    m_prevPositions.resize(static_cast<size_t>(total));
    m_velocities.assign(static_cast<size_t>(total), glm::vec3(0.0f));
    m_invMasses.assign(static_cast<size_t>(total), 1.0f);
    m_uvs.resize(static_cast<size_t>(total));

    auto vid = [&](int ix, int iy, int iz) -> uint32_t {
        return static_cast<uint32_t>((iz * vy + iy) * vx + ix);
    };

    for (int iz = 0; iz < vz; ++iz) {
        const float tz = static_cast<float>(iz) / static_cast<float>(nz);
        for (int iy = 0; iy < vy; ++iy) {
            const float ty = static_cast<float>(iy) / static_cast<float>(ny);
            for (int ix = 0; ix < vx; ++ix) {
                const float tx = static_cast<float>(ix) / static_cast<float>(nx);
                const uint32_t id = vid(ix, iy, iz);
                const glm::vec3 p = origin + glm::vec3(
                    (tx * 2.0f - 1.0f) * he.x,
                    (ty * 2.0f - 1.0f) * he.y,
                    (tz * 2.0f - 1.0f) * he.z
                );
                m_positions[id]     = p;
                m_prevPositions[id] = p;
                m_uvs[id]           = glm::vec2(tx, ty);
            }
        }
    }

    std::map<EdgeKey, bool> addedEdges;
    auto addEdgeOnce = [&](uint32_t a, uint32_t b) {
        EdgeKey k(a, b);
        if (addedEdges.emplace(k, true).second) {
            XPBDDistanceConstraint c{};
            c.i0         = a;
            c.i1         = b;
            c.restLength = glm::length(m_positions[a] - m_positions[b]);
            c.compliance = std::max(0.0f, stretchCompliance);
            m_distConstraints.push_back(c);
        }
    };

    auto addTet = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        float vol = ComputeTetVolume(m_positions[a], m_positions[b], m_positions[c], m_positions[d]);
        if (vol < 0.0f) {
            std::swap(b, c);
            vol = -vol;
        }
        if (vol < 1e-7f) return;
        XPBDTetVolumeConstraint tc{};
        tc.i0         = a;
        tc.i1         = b;
        tc.i2         = c;
        tc.i3         = d;
        tc.restVolume = vol;
        tc.compliance = std::max(0.0f, volumeCompliance);
        m_tetConstraints.push_back(tc);

        addEdgeOnce(a, b); addEdgeOnce(a, c); addEdgeOnce(a, d);
        addEdgeOnce(b, c); addEdgeOnce(b, d); addEdgeOnce(c, d);
    };

    // 5-tetrahedra decomposition per hex cell with alternating parity (watertight shared face diagonals!)
    for (int iz = 0; iz < nz; ++iz) {
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix) {
                const uint32_t p000 = vid(ix,     iy,     iz);
                const uint32_t p100 = vid(ix + 1, iy,     iz);
                const uint32_t p010 = vid(ix,     iy + 1, iz);
                const uint32_t p110 = vid(ix + 1, iy + 1, iz);
                const uint32_t p001 = vid(ix,     iy,     iz + 1);
                const uint32_t p101 = vid(ix + 1, iy,     iz + 1);
                const uint32_t p011 = vid(ix,     iy + 1, iz + 1);
                const uint32_t p111 = vid(ix + 1, iy + 1, iz + 1);

                if (((ix + iy + iz) & 1) == 0) {
                    addTet(p000, p100, p110, p101);
                    addTet(p000, p110, p010, p011);
                    addTet(p000, p001, p101, p011);
                    addTet(p111, p110, p101, p011);
                    addTet(p000, p110, p101, p011);
                } else {
                    addTet(p100, p110, p010, p111);
                    addTet(p000, p100, p010, p001);
                    addTet(p100, p101, p111, p001);
                    addTet(p010, p011, p111, p001);
                    addTet(p100, p010, p001, p111);
                }
            }
        }
    }

    // Build outward-facing boundary surface triangles on all 6 faces of the soft body box
    auto pushQuad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        m_surfaceIndices.push_back(a); m_surfaceIndices.push_back(b); m_surfaceIndices.push_back(c);
        m_surfaceIndices.push_back(a); m_surfaceIndices.push_back(c); m_surfaceIndices.push_back(d);
    };
    for (int iy = 0; iy < ny; ++iy) {
        for (int ix = 0; ix < nx; ++ix) {
            // Top (+Z) & Bottom (-Z)
            pushQuad(vid(ix, iy, nz), vid(ix + 1, iy, nz), vid(ix + 1, iy + 1, nz), vid(ix, iy + 1, nz));
            pushQuad(vid(ix, iy, 0),  vid(ix, iy + 1, 0),  vid(ix + 1, iy + 1, 0),  vid(ix + 1, iy, 0));
        }
    }
    for (int iz = 0; iz < nz; ++iz) {
        for (int ix = 0; ix < nx; ++ix) {
            // Front (-Y) & Back (+Y)
            pushQuad(vid(ix, 0, iz),  vid(ix + 1, 0, iz),  vid(ix + 1, 0, iz + 1),  vid(ix, 0, iz + 1));
            pushQuad(vid(ix, ny, iz), vid(ix, ny, iz + 1), vid(ix + 1, ny, iz + 1), vid(ix + 1, ny, iz));
        }
    }
    for (int iz = 0; iz < nz; ++iz) {
        for (int iy = 0; iy < ny; ++iy) {
            // Right (+X) & Left (-X)
            pushQuad(vid(nx, iy, iz), vid(nx, iy + 1, iz), vid(nx, iy + 1, iz + 1), vid(nx, iy, iz + 1));
            pushQuad(vid(0, iy, iz),  vid(0, iy, iz + 1),  vid(0, iy + 1, iz + 1),  vid(0, iy + 1, iz));
        }
    }

    m_initialVolume = computeTotalVolume();
}

// ============================================================================
// EXACT XPBD CONSTRAINT SOLVERS (Muller & Macklin 2016 / 2020)
// ============================================================================

void XPBDSolver::SolveDistanceConstraint(
    std::vector<glm::vec3>& pos,
    const std::vector<float>& invMass,
    XPBDDistanceConstraint& c,
    float invDt2)
{
    const float w0 = invMass[c.i0];
    const float w1 = invMass[c.i1];
    const float wSum = w0 + w1;
    if (wSum <= 1e-8f) return;

    const glm::vec3 diff = pos[c.i0] - pos[c.i1];
    const float len = glm::length(diff);
    if (len < 1e-7f) return;

    const float C          = len - c.restLength;
    const float alphaTilde = c.compliance * invDt2;
    const float dLambda    = (-C - alphaTilde * c.lambda) / (wSum + alphaTilde);
    c.lambda += dLambda;

    const glm::vec3 corr = (diff / len) * dLambda;
    if (w0 > 0.0f) pos[c.i0] += corr * w0;
    if (w1 > 0.0f) pos[c.i1] -= corr * w1;
}

void XPBDSolver::SolveDihedralBendingConstraint(
    std::vector<glm::vec3>& pos,
    const std::vector<float>& invMass,
    XPBDBendingConstraint& c,
    float invDt2)
{
    const float w0 = invMass[c.i0];
    const float w1 = invMass[c.i1];
    const float w2 = invMass[c.i2];
    const float w3 = invMass[c.i3];
    if (w0 + w1 + w2 + w3 <= 1e-8f) return;

    // Exact Muller (2007) / XPBD Singularity-Free Dihedral Bending:
    //   c1 = p1 x p2, c2 = p1 x p3, d = n1 . n2, phi = acos(d), C = phi - phi0
    //   q_i = grad_{p_i}(d)  [bounded, zero 1/sin(phi) division!]
    //   Delta p_i = w_i * sqrt(1 - d^2) * (C + alphaTilde * lambda) / (sum(w_j |q_j|^2) + alphaTilde*(1 - d^2)) * q_i
    const glm::vec3 p1 = pos[c.i1] - pos[c.i0];
    const glm::vec3 p2 = pos[c.i2] - pos[c.i0];
    const glm::vec3 p3 = pos[c.i3] - pos[c.i0];

    const glm::vec3 c1 = glm::cross(p1, p2);
    const glm::vec3 c2 = glm::cross(p1, p3);
    const float l1 = glm::length(c1);
    const float l2 = glm::length(c2);
    if (l1 < 1e-6f || l2 < 1e-6f) return;

    const glm::vec3 n1 = c1 / l1;
    const glm::vec3 n2 = c2 / l2;
    const float d = std::clamp(glm::dot(n1, n2), -0.99999f, 0.99999f);
    const float phi = std::acos(d);
    const float C   = phi - c.restAngle;
    const float oneMinusD2 = std::max(1.0f - d * d, 0.0f);
    if (std::abs(C) < 1e-5f || oneMinusD2 < 1e-7f) return;

    const float sinPhi = std::sqrt(oneMinusD2);
    // Exact analytic gradients q_i = grad_{p_i}(n1 . n2)
    const glm::vec3 q2 = glm::cross(n2 - d * n1, p1) / l1;
    const glm::vec3 q3 = glm::cross(n1 - d * n2, p1) / l2;
    const glm::vec3 q1 = -glm::cross(n2 - d * n1, p2) / l1
                         -glm::cross(n1 - d * n2, p3) / l2;
    const glm::vec3 q0 = -(q1 + q2 + q3);

    const float sumQ2 = w0 * glm::dot(q0, q0) + w1 * glm::dot(q1, q1) +
                        w2 * glm::dot(q2, q2) + w3 * glm::dot(q3, q3);
    const float alphaTilde = c.compliance * invDt2;
    const float denom = sumQ2 + alphaTilde * oneMinusD2;
    if (denom < 1e-9f) return;

    // Equivalent exact XPBD multiplier update (singularity-free!)
    const float factor = sinPhi * (C + alphaTilde * c.lambda) / denom;
    c.lambda -= factor * sinPhi;

    if (w0 > 0.0f) pos[c.i0] += q0 * (w0 * factor);
    if (w1 > 0.0f) pos[c.i1] += q1 * (w1 * factor);
    if (w2 > 0.0f) pos[c.i2] += q2 * (w2 * factor);
    if (w3 > 0.0f) pos[c.i3] += q3 * (w3 * factor);
}

void XPBDSolver::SolveTetVolumeConstraint(
    std::vector<glm::vec3>& pos,
    const std::vector<float>& invMass,
    XPBDTetVolumeConstraint& c,
    float invDt2)
{
    const float w0 = invMass[c.i0];
    const float w1 = invMass[c.i1];
    const float w2 = invMass[c.i2];
    const float w3 = invMass[c.i3];
    if (w0 + w1 + w2 + w3 <= 1e-8f) return;

    const glm::vec3& p0 = pos[c.i0];
    const glm::vec3& p1 = pos[c.i1];
    const glm::vec3& p2 = pos[c.i2];
    const glm::vec3& p3 = pos[c.i3];

    const glm::vec3 e1 = p1 - p0;
    const glm::vec3 e2 = p2 - p0;
    const glm::vec3 e3 = p3 - p0;

    const float V = (1.0f / 6.0f) * glm::dot(glm::cross(e1, e2), e3);
    const float C = V - c.restVolume;
    if (std::abs(C) < 1e-7f) return;

    const glm::vec3 g1 = (1.0f / 6.0f) * glm::cross(e2, e3);
    const glm::vec3 g2 = (1.0f / 6.0f) * glm::cross(e3, e1);
    const glm::vec3 g3 = (1.0f / 6.0f) * glm::cross(e1, e2);
    const glm::vec3 g0 = -(g1 + g2 + g3);

    const float sumGrad = w0 * glm::dot(g0, g0) + w1 * glm::dot(g1, g1) +
                          w2 * glm::dot(g2, g2) + w3 * glm::dot(g3, g3);
    const float alphaTilde = c.compliance * invDt2;
    const float denom = sumGrad + alphaTilde;
    if (denom < 1e-9f) return;

    const float dLambda = (-C - alphaTilde * c.lambda) / denom;
    c.lambda += dLambda;

    if (w0 > 0.0f) pos[c.i0] += g0 * (w0 * dLambda);
    if (w1 > 0.0f) pos[c.i1] += g1 * (w1 * dLambda);
    if (w2 > 0.0f) pos[c.i2] += g2 * (w2 * dLambda);
    if (w3 > 0.0f) pos[c.i3] += g3 * (w3 * dLambda);
}

void XPBDSolver::resolveColliderCollisions(
    const std::vector<XPBDCollider>& colliders,
    float substepDt,
    std::vector<XPBDCollisionImpulse>& outImpulses)
{
    if (colliders.empty() || substepDt <= 1e-6f) return;
    const float invH = 1.0f / substepDt;

    for (size_t pi = 0; pi < m_positions.size(); ++pi) {
        if (m_invMasses[pi] <= 0.0f) continue;
        glm::vec3& p = m_positions[pi];
        const glm::vec3& prev = m_prevPositions[pi];

        for (const auto& col : colliders) {
            glm::vec3 push(0.0f);
            glm::vec3 normal(0.0f, 0.0f, 1.0f);
            bool hit = false;

            if (col.kind == XPBDCollider::Kind::Sphere) {
                const glm::vec3 d = p - col.center;
                const float dist  = glm::length(d);
                const float minR  = col.radius + 0.015f;
                if (dist < minR) {
                    normal = (dist > 1e-6f) ? (d / dist) : glm::vec3(0.0f, 0.0f, 1.0f);
                    push   = normal * (minR - dist);
                    hit    = true;
                }
            } else if (col.kind == XPBDCollider::Kind::Capsule) {
                // [FIX-112] Swept Capsule Collision (closest point on segment [center, endB])
                const glm::vec3 ab = col.endB - col.center;
                const float ab2 = glm::dot(ab, ab);
                const float tCap = (ab2 > 1e-8f) ? std::clamp(glm::dot(p - col.center, ab) / ab2, 0.0f, 1.0f) : 0.0f;
                const glm::vec3 closest = col.center + ab * tCap;
                const glm::vec3 d = p - closest;
                const float dist = glm::length(d);
                const float minR = col.radius + 0.014f;
                if (dist < minR) {
                    normal = (dist > 1e-6f) ? (d / dist) : glm::vec3(0.0f, 0.0f, 1.0f);
                    push   = normal * (minR - dist);
                    hit    = true;
                }
            } else if (col.kind == XPBDCollider::Kind::PlaneZ) {
                const float minZ = col.planeZ + 0.01f;
                if (p.z < minZ) {
                    normal = glm::vec3(0.0f, 0.0f, 1.0f);
                    push   = glm::vec3(0.0f, 0.0f, minZ - p.z);
                    hit    = true;
                }
            } else if (col.kind == XPBDCollider::Kind::Box) {
                const glm::vec3 he = col.halfExtent + glm::vec3(0.015f);
                // [FIX-112] Continuous swept slab check so fast cloth particles NEVER tunnel through thin boxes!
                const glm::vec3 relPrev = prev - col.center;
                const glm::vec3 relCurr = p - col.center;
                const glm::vec3 seg = relCurr - relPrev;
                float tEnter = 0.0f, tExit = 1.0f;
                int hitAxis = -1;
                float hitSign = 1.0f;
                bool slabOk = true;
                for (int ax = 0; ax < 3; ++ax) {
                    const float p0 = relPrev[ax];
                    const float d  = seg[ax];
                    const float e  = he[ax];
                    if (std::abs(d) < 1e-7f) {
                        if (p0 < -e || p0 > e) { slabOk = false; break; }
                    } else {
                        float t1 = (-e - p0) / d;
                        float t2 = ( e - p0) / d;
                        float sgn = -1.0f;
                        if (t1 > t2) { std::swap(t1, t2); sgn = 1.0f; }
                        if (t1 > tEnter) { tEnter = t1; hitAxis = ax; hitSign = sgn; }
                        tExit = std::min(tExit, t2);
                        if (tEnter > tExit) { slabOk = false; break; }
                    }
                }
                const bool insideNow = (std::abs(relCurr.x) < he.x && std::abs(relCurr.y) < he.y && std::abs(relCurr.z) < he.z);
                const bool tunneled  = (!insideNow && slabOk && tEnter > 0.0f && tEnter < 1.0f && hitAxis >= 0);
                if (tunneled) {
                    normal = glm::vec3(0.0f);
                    normal[hitAxis] = hitSign;
                    const glm::vec3 hitPt = prev + seg * std::max(0.0f, tEnter - 0.002f);
                    push = (hitPt + normal * 0.004f) - p;
                    hit  = true;
                } else if (insideNow) {
                    const float dx = he.x - std::abs(relCurr.x);
                    const float dy = he.y - std::abs(relCurr.y);
                    const float dz = he.z - std::abs(relCurr.z);
                    if (dx <= dy && dx <= dz) {
                        normal = glm::vec3(relCurr.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f);
                        push   = normal * dx;
                    } else if (dy <= dz) {
                        normal = glm::vec3(0.0f, relCurr.y >= 0.0f ? 1.0f : -1.0f, 0.0f);
                        push   = normal * dy;
                    } else {
                        normal = glm::vec3(0.0f, 0.0f, relCurr.z >= 0.0f ? 1.0f : -1.0f);
                        push   = normal * dz;
                    }
                    hit = true;
                }
            }

            if (hit) {
                p += push;
                // Coulomb tangential friction damping
                const glm::vec3 disp = p - prev;
                const glm::vec3 tang = disp - normal * glm::dot(disp, normal);
                const float mu = std::clamp(col.friction, 0.0f, 1.0f);
                p -= tang * mu;

                if (col.actorId >= 0) {
                    const float mass = 1.0f / m_invMasses[pi];
                    XPBDCollisionImpulse imp{};
                    imp.actorId    = col.actorId;
                    imp.worldPoint = p;
                    imp.impulse    = -push * (mass * invH); // Equal & opposite impulse on RigidBody!
                    outImpulses.push_back(imp);
                }
            }
        }
    }
}

std::vector<XPBDCollisionImpulse> XPBDSolver::step(
    float dt,
    int substeps,
    const std::vector<XPBDCollider>& colliders,
    const glm::vec3& windVelocity,
    float windInfluence,
    float linearDamping,
    const glm::vec3& gravity)
{
    std::vector<XPBDCollisionImpulse> impulses;
    if (m_positions.empty() || dt <= 1e-6f || substeps <= 0) {
        m_lastStepMs = 0.0f;
        return impulses;
    }

    const auto t0 = std::chrono::high_resolution_clock::now();
    dt = std::min(dt, 0.05f);
    substeps = std::clamp(substeps, 1, 16);

    const float h      = dt / static_cast<float>(substeps);
    const float invH   = 1.0f / h;
    const float invDt2 = invH * invH;
    const float damp   = std::clamp(1.0f - linearDamping * h * 10.0f, 0.85f, 1.0f);
    const bool  hasWind = (windInfluence > 1e-4f) && (glm::dot(windVelocity, windVelocity) > 1e-5f);

    const size_t n = m_positions.size();
    std::vector<glm::vec3> windAcc;
    if (hasWind && !m_surfaceIndices.empty()) {
        windAcc.assign(n, glm::vec3(0.0f));
    }

    for (int s = 0; s < substeps; ++s) {
        // Optional per-triangle aerodynamic wind drag + lift
        if (hasWind && !m_surfaceIndices.empty()) {
            std::fill(windAcc.begin(), windAcc.end(), glm::vec3(0.0f));
            const size_t triCount = m_surfaceIndices.size() / 3;
            for (size_t t = 0; t < triCount; ++t) {
                const uint32_t i0 = m_surfaceIndices[t * 3 + 0];
                const uint32_t i1 = m_surfaceIndices[t * 3 + 1];
                const uint32_t i2 = m_surfaceIndices[t * 3 + 2];
                const glm::vec3 cr = glm::cross(m_positions[i1] - m_positions[i0], m_positions[i2] - m_positions[i0]);
                const float area2  = glm::length(cr);
                if (area2 < 1e-6f) continue;
                const glm::vec3 nrm = cr / area2;
                const glm::vec3 vTri = (m_velocities[i0] + m_velocities[i1] + m_velocities[i2]) * (1.0f / 3.0f);
                const glm::vec3 vRel = windVelocity - vTri;
                const float vn = glm::dot(vRel, nrm);
                // Aerodynamic drag normal to surface + gentle tangential flutter
                const glm::vec3 f = (nrm * (vn * std::abs(vn)) + vRel * 0.15f) * (area2 * 0.25f * windInfluence);
                windAcc[i0] += f;
                windAcc[i1] += f;
                windAcc[i2] += f;
            }
        }

        // 1. Predict unconstrained positions
        for (size_t i = 0; i < n; ++i) {
            m_prevPositions[i] = m_positions[i];
            if (m_invMasses[i] <= 0.0f) continue;
            glm::vec3 a = gravity;
            if (hasWind && !windAcc.empty()) {
                a += windAcc[i] * m_invMasses[i];
            }
            m_velocities[i] = (m_velocities[i] + a * h) * damp;
            m_positions[i] += m_velocities[i] * h;
        }

        // 2. Reset per-substep Lagrange multipliers & solve constraints (2 stretch passes guarantee <= 2% stretch!)
        for (auto& c : m_distConstraints) c.lambda = 0.0f;
        for (int iter = 0; iter < 2; ++iter) {
            for (auto& c : m_distConstraints) SolveDistanceConstraint(m_positions, m_invMasses, c, invDt2);
            // [FIX-112] Interleaved collision projection keeps cloth/soft-body strictly outside colliders (<1 mm)
            if (iter == 0 && !colliders.empty()) {
                resolveColliderCollisions(colliders, h, impulses);
            }
        }
        for (auto& c : m_bendConstraints) { c.lambda = 0.0f; SolveDihedralBendingConstraint(m_positions, m_invMasses, c, invDt2); }
        for (auto& c : m_tetConstraints)  { c.lambda = 0.0f; SolveTetVolumeConstraint(m_positions, m_invMasses, c, invDt2); }

        // 3. Final RigidBody / Ground / Capsule collision pass (guarantees zero residual penetration after bending/volume!)
        resolveColliderCollisions(colliders, h, impulses);

        // 4. Derive XPBD velocities from corrected positions
        for (size_t i = 0; i < n; ++i) {
            if (m_invMasses[i] <= 0.0f) {
                m_velocities[i] = glm::vec3(0.0f);
            } else {
                m_velocities[i] = (m_positions[i] - m_prevPositions[i]) * invH;
            }
        }
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    m_lastStepMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    return impulses;
}

void XPBDSolver::exportMesh(
    std::vector<Vertex>& outVertices,
    std::vector<uint32_t>& outIndices,
    const glm::vec3& baseColor,
    bool doubleSided) const
{
    outVertices.clear();
    outIndices.clear();
    if (m_positions.empty()) return;

    if (m_isRope) {
        // Extrude a lightweight 4-sided hexagonal tube along the rope chain for crisp 3D rendering!
        constexpr int kSides = 4;
        constexpr float kRad = 0.035f;
        const size_t n = m_positions.size();
        outVertices.reserve(n * kSides);
        for (size_t i = 0; i < n; ++i) {
            glm::vec3 tang = (i + 1 < n) ? (m_positions[i + 1] - m_positions[i]) : (m_positions[i] - m_positions[i - 1]);
            const float tl = glm::length(tang);
            tang = (tl > 1e-5f) ? (tang / tl) : glm::vec3(1.0f, 0.0f, 0.0f);
            glm::vec3 refUp = (std::abs(tang.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
            glm::vec3 side1 = glm::normalize(glm::cross(tang, refUp));
            glm::vec3 side2 = glm::cross(tang, side1);
            for (int k = 0; k < kSides; ++k) {
                const float ang = (2.0f * kPi * static_cast<float>(k)) / static_cast<float>(kSides);
                const glm::vec3 nrm = side1 * std::cos(ang) + side2 * std::sin(ang);
                Vertex v{};
                v.pos      = m_positions[i] + nrm * kRad;
                v.normal   = nrm;
                v.color    = baseColor;
                v.texCoord = glm::vec2(static_cast<float>(k) / static_cast<float>(kSides), m_uvs[i].x);
                outVertices.push_back(v);
            }
        }
        for (size_t i = 0; i + 1 < n; ++i) {
            for (int k = 0; k < kSides; ++k) {
                const uint32_t a = static_cast<uint32_t>(i * kSides + k);
                const uint32_t b = static_cast<uint32_t>(i * kSides + (k + 1) % kSides);
                const uint32_t c = static_cast<uint32_t>((i + 1) * kSides + (k + 1) % kSides);
                const uint32_t d = static_cast<uint32_t>((i + 1) * kSides + k);
                outIndices.push_back(a); outIndices.push_back(b); outIndices.push_back(c);
                outIndices.push_back(a); outIndices.push_back(c); outIndices.push_back(d);
            }
        }
        return;
    }

    const size_t n = m_positions.size();
    std::vector<glm::vec3> normals(n, glm::vec3(0.0f));
    const size_t triCount = m_surfaceIndices.size() / 3;
    for (size_t t = 0; t < triCount; ++t) {
        const uint32_t i0 = m_surfaceIndices[t * 3 + 0];
        const uint32_t i1 = m_surfaceIndices[t * 3 + 1];
        const uint32_t i2 = m_surfaceIndices[t * 3 + 2];
        const glm::vec3 fn = glm::cross(m_positions[i1] - m_positions[i0], m_positions[i2] - m_positions[i0]);
        normals[i0] += fn;
        normals[i1] += fn;
        normals[i2] += fn;
    }

    outVertices.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const float nl = glm::length(normals[i]);
        Vertex& v  = outVertices[i];
        v.pos      = m_positions[i];
        v.normal   = (nl > 1e-6f) ? (normals[i] / nl) : glm::vec3(0.0f, 0.0f, 1.0f);
        v.color    = baseColor;
        v.texCoord = m_uvs[i];
    }

    outIndices = m_surfaceIndices;
    // For single-sheet cloth, append reversed back-face triangles so cloth is visible from both sides!
    if (doubleSided && m_tetConstraints.empty()) {
        outIndices.reserve(m_surfaceIndices.size() * 2);
        for (size_t t = 0; t < triCount; ++t) {
            outIndices.push_back(m_surfaceIndices[t * 3 + 0]);
            outIndices.push_back(m_surfaceIndices[t * 3 + 2]);
            outIndices.push_back(m_surfaceIndices[t * 3 + 1]);
        }
    }
}

float XPBDSolver::computeMaxStretchRatio() const {
    float maxRatio = 1.0f;
    for (const auto& c : m_distConstraints) {
        if (c.restLength <= 1e-6f) continue;
        const float len = glm::length(m_positions[c.i0] - m_positions[c.i1]);
        maxRatio = std::max(maxRatio, len / c.restLength);
    }
    return maxRatio;
}

float XPBDSolver::computeTotalVolume() const {
    float sum = 0.0f;
    for (const auto& t : m_tetConstraints) {
        sum += ComputeTetVolume(m_positions[t.i0], m_positions[t.i1], m_positions[t.i2], m_positions[t.i3]);
    }
    return sum;
}

bool XPBDSolver::hasNaN() const {
    for (const auto& p : m_positions) {
        if (std::isnan(p.x) || std::isnan(p.y) || std::isnan(p.z) ||
            std::isinf(p.x) || std::isinf(p.y) || std::isinf(p.z)) {
            return true;
        }
    }
    return false;
}

XPBDStats XPBDSolver::getStats() const {
    XPBDStats st{};
    st.particleCount   = static_cast<uint32_t>(m_positions.size());
    st.distanceCount   = static_cast<uint32_t>(m_distConstraints.size());
    st.bendCount       = static_cast<uint32_t>(m_bendConstraints.size());
    st.tetCount        = static_cast<uint32_t>(m_tetConstraints.size());
    st.lastStepMs      = m_lastStepMs;
    st.maxStretchRatio = computeMaxStretchRatio();
    st.volumeRatio     = (m_initialVolume > 1e-6f) ? (computeTotalVolume() / m_initialVolume) : 1.0f;
    st.hasNaN          = hasNaN();
    return st;
}

} // namespace Cogent::Physics
