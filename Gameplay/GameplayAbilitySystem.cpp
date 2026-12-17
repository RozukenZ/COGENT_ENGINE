#include "GameplayAbilitySystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace Cogent::Gameplay {

namespace {
std::string toLowerCopy(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool isFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Closest point on segment [a, b] to point p, returns t in [0, 1]
float closestPointOnSegmentT(const glm::vec3& a, const glm::vec3& b, const glm::vec3& p) {
    const glm::vec3 ab = b - a;
    const float lenSq = glm::dot(ab, ab);
    if (lenSq < 1e-10f) return 0.0f;
    return std::clamp(glm::dot(p - a, ab) / lenSq, 0.0f, 1.0f);
}
} // namespace

// ============================================================================
// 1. Hierarchical GameplayTagContainer
// ============================================================================

void GameplayTagContainer::addTag(const std::string& tag) {
    if (tag.empty() || hasExactTag(tag)) return;
    m_tags.push_back(tag);
}

void GameplayTagContainer::removeTag(const std::string& tag) {
    m_tags.erase(std::remove(m_tags.begin(), m_tags.end(), tag), m_tags.end());
}

void GameplayTagContainer::clear() {
    m_tags.clear();
}

bool GameplayTagContainer::hasExactTag(const std::string& tag) const {
    return std::find(m_tags.begin(), m_tags.end(), tag) != m_tags.end();
}

bool GameplayTagContainer::hasTag(const std::string& query) const {
    if (query.empty()) return false;
    for (const auto& t : m_tags) {
        if (t == query) return true;
        // Hierarchical match: "Status.Stunned" matches parent query "Status" on '.' boundary
        if (t.size() > query.size() && t.compare(0, query.size(), query) == 0 && t[query.size()] == '.') {
            return true;
        }
    }
    return false;
}

bool GameplayTagContainer::hasAny(const std::vector<std::string>& tags) const {
    for (const auto& q : tags) {
        if (hasTag(q)) return true;
    }
    return false;
}

bool GameplayTagContainer::hasAll(const std::vector<std::string>& tags) const {
    for (const auto& q : tags) {
        if (!hasTag(q)) return false;
    }
    return true;
}

// ============================================================================
// 2. AttributeSet
// ============================================================================

AttributeSet::AttributeSet() {
    m_base.fill(0.0f);
    m_base[static_cast<size_t>(AttributeId::HP)]             = 100.0f;
    m_base[static_cast<size_t>(AttributeId::MaxHP)]          = 100.0f;
    m_base[static_cast<size_t>(AttributeId::MP)]             = 100.0f;
    m_base[static_cast<size_t>(AttributeId::MaxMP)]          = 100.0f;
    m_base[static_cast<size_t>(AttributeId::Stamina)]        = 100.0f;
    m_base[static_cast<size_t>(AttributeId::MaxStamina)]     = 100.0f;
    m_base[static_cast<size_t>(AttributeId::Armor)]          = 0.0f;
    m_base[static_cast<size_t>(AttributeId::AttackPower)]    = 25.0f;
    m_base[static_cast<size_t>(AttributeId::MoveSpeedScale)] = 1.0f;
    m_current = m_base;
}

float AttributeSet::getBase(AttributeId id) const {
    const size_t idx = static_cast<size_t>(id);
    return (idx < kCount) ? m_base[idx] : 0.0f;
}

void AttributeSet::setBase(AttributeId id, float val) {
    const size_t idx = static_cast<size_t>(id);
    if (idx < kCount && std::isfinite(val)) {
        m_base[idx] = val;
        m_current[idx] = val;
        clampVitals();
    }
}

float AttributeSet::getCurrent(AttributeId id) const {
    const size_t idx = static_cast<size_t>(id);
    return (idx < kCount) ? m_current[idx] : 0.0f;
}

void AttributeSet::setCurrent(AttributeId id, float val) {
    const size_t idx = static_cast<size_t>(id);
    if (idx < kCount && std::isfinite(val)) {
        m_current[idx] = val;
        clampVitals();
    }
}

void AttributeSet::modifyBase(AttributeId id, float delta) {
    const size_t idx = static_cast<size_t>(id);
    if (idx < kCount && std::isfinite(delta)) {
        m_base[idx] += delta;
        m_current[idx] += delta;
        clampVitals();
    }
}

void AttributeSet::clampVitals() {
    m_base[static_cast<size_t>(AttributeId::MaxHP)]      = std::max(1.0f, m_base[static_cast<size_t>(AttributeId::MaxHP)]);
    m_base[static_cast<size_t>(AttributeId::MaxMP)]      = std::max(0.0f, m_base[static_cast<size_t>(AttributeId::MaxMP)]);
    m_base[static_cast<size_t>(AttributeId::MaxStamina)] = std::max(0.0f, m_base[static_cast<size_t>(AttributeId::MaxStamina)]);

    m_current[static_cast<size_t>(AttributeId::MaxHP)]      = std::max(1.0f, m_current[static_cast<size_t>(AttributeId::MaxHP)]);
    m_current[static_cast<size_t>(AttributeId::MaxMP)]      = std::max(0.0f, m_current[static_cast<size_t>(AttributeId::MaxMP)]);
    m_current[static_cast<size_t>(AttributeId::MaxStamina)] = std::max(0.0f, m_current[static_cast<size_t>(AttributeId::MaxStamina)]);

    m_base[static_cast<size_t>(AttributeId::HP)]      = std::clamp(m_base[static_cast<size_t>(AttributeId::HP)], 0.0f, m_base[static_cast<size_t>(AttributeId::MaxHP)]);
    m_base[static_cast<size_t>(AttributeId::MP)]      = std::clamp(m_base[static_cast<size_t>(AttributeId::MP)], 0.0f, m_base[static_cast<size_t>(AttributeId::MaxMP)]);
    m_base[static_cast<size_t>(AttributeId::Stamina)] = std::clamp(m_base[static_cast<size_t>(AttributeId::Stamina)], 0.0f, m_base[static_cast<size_t>(AttributeId::MaxStamina)]);

    m_current[static_cast<size_t>(AttributeId::HP)]      = std::clamp(m_current[static_cast<size_t>(AttributeId::HP)], 0.0f, m_current[static_cast<size_t>(AttributeId::MaxHP)]);
    m_current[static_cast<size_t>(AttributeId::MP)]      = std::clamp(m_current[static_cast<size_t>(AttributeId::MP)], 0.0f, m_current[static_cast<size_t>(AttributeId::MaxMP)]);
    m_current[static_cast<size_t>(AttributeId::Stamina)] = std::clamp(m_current[static_cast<size_t>(AttributeId::Stamina)], 0.0f, m_current[static_cast<size_t>(AttributeId::MaxStamina)]);
}

void AttributeSet::recomputeModifiers(const std::vector<ActiveGameplayEffect>& activeEffects) {
    std::array<float, kCount> addSum{};
    std::array<float, kCount> mulProd{};
    std::array<bool,  kCount> hasOverride{};
    std::array<float, kCount> overrideVal{};
    addSum.fill(0.0f);
    mulProd.fill(1.0f);
    hasOverride.fill(false);

    for (const auto& eff : activeEffects) {
        if (eff.spec.periodSec > 0.0f) continue; // Periodic effects directly mutate base on tick
        const size_t idx = static_cast<size_t>(eff.spec.attribute);
        if (idx >= kCount) continue;
        if (eff.spec.op == EffectModifierOp::Add)           addSum[idx] += eff.spec.magnitude;
        else if (eff.spec.op == EffectModifierOp::Multiply) mulProd[idx] *= eff.spec.magnitude;
        else if (eff.spec.op == EffectModifierOp::Override) { hasOverride[idx] = true; overrideVal[idx] = eff.spec.magnitude; }
    }

    for (size_t i = 0; i < kCount; ++i) {
        m_current[i] = hasOverride[i] ? overrideVal[i] : ((m_base[i] + addSum[i]) * mulProd[i]);
    }
    clampVitals();
}

bool AttributeSet::ParseAttributeName(const std::string& name, AttributeId& outId) {
    const std::string k = toLowerCopy(name);
    if (k == "hp" || k == "health")                  { outId = AttributeId::HP; return true; }
    if (k == "maxhp" || k == "max_hp")               { outId = AttributeId::MaxHP; return true; }
    if (k == "mp" || k == "mana")                    { outId = AttributeId::MP; return true; }
    if (k == "maxmp" || k == "max_mp")               { outId = AttributeId::MaxMP; return true; }
    if (k == "stamina" || k == "sp")                 { outId = AttributeId::Stamina; return true; }
    if (k == "maxstamina" || k == "max_stamina")     { outId = AttributeId::MaxStamina; return true; }
    if (k == "armor" || k == "defense")              { outId = AttributeId::Armor; return true; }
    if (k == "attackpower" || k == "attack" || k == "atk") { outId = AttributeId::AttackPower; return true; }
    if (k == "movespeedscale" || k == "speed")       { outId = AttributeId::MoveSpeedScale; return true; }
    return false;
}

const char* AttributeSet::AttributeName(AttributeId id) {
    switch (id) {
        case AttributeId::HP:             return "HP";
        case AttributeId::MaxHP:          return "MaxHP";
        case AttributeId::MP:             return "MP";
        case AttributeId::MaxMP:          return "MaxMP";
        case AttributeId::Stamina:        return "Stamina";
        case AttributeId::MaxStamina:     return "MaxStamina";
        case AttributeId::Armor:          return "Armor";
        case AttributeId::AttackPower:    return "AttackPower";
        case AttributeId::MoveSpeedScale: return "MoveSpeedScale";
        default:                          return "Unknown";
    }
}

// ============================================================================
// 3. AbilitySystemComponent
// ============================================================================

AbilitySystemComponent::AbilitySystemComponent() {
    registerDefaultAbilities();
}

void AbilitySystemComponent::registerAbility(const GameplayAbilitySpec& spec) {
    if (spec.name.empty()) return;
    m_abilities[spec.name] = spec;
}

void AbilitySystemComponent::registerDefaultAbilities() {
    GameplayAbilitySpec fireball{};
    fireball.name            = "Fireball";
    fireball.abilityTag      = "Ability.Fireball";
    fireball.mpCost          = 20.0f;
    fireball.cooldownSec     = 2.0f;
    fireball.baseDamage      = 50.0f;
    fireball.rangeMeters     = 35.0f;
    fireball.projectileSpeed = 26.0f;
    fireball.blockedByTags   = { "Status.Stunned", "Status.Silenced" };
    registerAbility(fireball);

    GameplayAbilitySpec dash{};
    dash.name          = "Dash";
    dash.abilityTag    = "Ability.Dash";
    dash.staminaCost   = 15.0f;
    dash.cooldownSec   = 1.5f;
    dash.rangeMeters   = 6.0f;
    dash.blockedByTags = { "Status.Stunned", "Status.Rooted" };
    registerAbility(dash);

    GameplayAbilitySpec heal{};
    heal.name          = "Heal";
    heal.abilityTag    = "Ability.Heal";
    heal.mpCost        = 25.0f;
    heal.cooldownSec   = 4.0f;
    heal.baseDamage    = -35.0f; // Negative damage = heal
    heal.blockedByTags = { "Status.Stunned", "Status.Silenced" };
    registerAbility(heal);

    GameplayAbilitySpec strike{};
    strike.name          = "PowerStrike";
    strike.abilityTag    = "Ability.PowerStrike";
    strike.staminaCost   = 20.0f;
    strike.cooldownSec   = 3.0f;
    strike.baseDamage    = 80.0f;
    strike.rangeMeters   = 3.0f;
    strike.blockedByTags = { "Status.Stunned" };
    registerAbility(strike);
}

bool AbilitySystemComponent::hasAbility(const std::string& name) const {
    return m_abilities.find(name) != m_abilities.end();
}

const GameplayAbilitySpec* AbilitySystemComponent::findAbility(const std::string& name) const {
    auto it = m_abilities.find(name);
    return (it != m_abilities.end()) ? &it->second : nullptr;
}

AbilityActivationResult AbilitySystemComponent::tryActivateAbility(const std::string& name) {
    AbilityActivationResult res{};
    auto it = m_abilities.find(name);
    if (it == m_abilities.end()) {
        res.failReason = AbilityFailReason::UnknownAbility;
        return res;
    }
    const auto& spec = it->second;

    // 1. Tag Gating (BlockedByTags & RequiredTags)
    if (m_tags.hasAny(spec.blockedByTags)) {
        res.failReason = AbilityFailReason::BlockedByTag;
        return res;
    }
    if (!m_tags.hasAll(spec.requiredTags)) {
        res.failReason = AbilityFailReason::MissingRequiredTag;
        return res;
    }

    // 2. Cooldown Check
    const float cd = getCooldownRemaining(name);
    if (cd > 1e-4f) {
        res.failReason = AbilityFailReason::OnCooldown;
        res.remainingCooldown = cd;
        return res;
    }

    // 3. Resource Cost Check (MP / Stamina / HP)
    if (m_attributes.getCurrent(AttributeId::MP) + 1e-4f < spec.mpCost ||
        m_attributes.getCurrent(AttributeId::Stamina) + 1e-4f < spec.staminaCost ||
        m_attributes.getCurrent(AttributeId::HP) <= spec.hpCost) {
        res.failReason = AbilityFailReason::InsufficientResource;
        return res;
    }

    // 4. Commit Costs & Start Cooldown
    if (spec.mpCost > 0.0f)      m_attributes.modifyBase(AttributeId::MP, -spec.mpCost);
    if (spec.staminaCost > 0.0f) m_attributes.modifyBase(AttributeId::Stamina, -spec.staminaCost);
    if (spec.hpCost > 0.0f)      m_attributes.modifyBase(AttributeId::HP, -spec.hpCost);
    m_attributes.recomputeModifiers(m_activeEffects);

    if (spec.cooldownSec > 0.0f) {
        m_cooldowns[name] = spec.cooldownSec;
    }
    for (const auto& gt : spec.grantsTags) {
        m_tags.addTag(gt);
    }

    res.succeeded         = true;
    res.failReason        = AbilityFailReason::None;
    res.remainingCooldown = spec.cooldownSec;
    res.damageOutput      = spec.baseDamage;
    return res;
}

void AbilitySystemComponent::applyEffect(const GameplayEffectSpec& spec) {
    if (spec.durationSec == 0.0f) {
        // Instant effect mutates base directly
        if (spec.op == EffectModifierOp::Add) {
            m_attributes.modifyBase(spec.attribute, spec.magnitude);
        } else if (spec.op == EffectModifierOp::Multiply) {
            m_attributes.setBase(spec.attribute, m_attributes.getBase(spec.attribute) * spec.magnitude);
        } else if (spec.op == EffectModifierOp::Override) {
            m_attributes.setBase(spec.attribute, spec.magnitude);
        }
        m_attributes.recomputeModifiers(m_activeEffects);
        return;
    }

    // Timed or Infinite buff/debuff
    ActiveGameplayEffect act{};
    act.spec         = spec;
    act.remainingSec = spec.durationSec;
    act.periodAccum  = 0.0f;
    m_activeEffects.push_back(act);
    for (const auto& t : spec.grantedTags) {
        m_tags.addTag(t);
    }
    m_attributes.recomputeModifiers(m_activeEffects);
}

void AbilitySystemComponent::tick(float dt) {
    if (!std::isfinite(dt) || dt <= 0.0f) return;

    // 1. Tick Cooldowns
    for (auto it = m_cooldowns.begin(); it != m_cooldowns.end(); ) {
        it->second -= dt;
        if (it->second <= 0.0f) it = m_cooldowns.erase(it);
        else ++it;
    }

    // 2. Tick Active Timed Effects (Periodic DoT/HoT & Expiration)
    bool effectsChanged = false;
    std::vector<std::string> expiredTags;

    for (auto it = m_activeEffects.begin(); it != m_activeEffects.end(); ) {
        if (it->spec.periodSec > 0.0f) {
            it->periodAccum += dt;
            while (it->periodAccum >= it->spec.periodSec) {
                it->periodAccum -= it->spec.periodSec;
                if (it->spec.op == EffectModifierOp::Add) {
                    m_attributes.modifyBase(it->spec.attribute, it->spec.magnitude);
                }
                effectsChanged = true;
            }
        }
        if (it->spec.durationSec > 0.0f) {
            it->remainingSec -= dt;
            if (it->remainingSec <= 0.0f) {
                for (const auto& t : it->spec.grantedTags) expiredTags.push_back(t);
                it = m_activeEffects.erase(it);
                effectsChanged = true;
                continue;
            }
        }
        ++it;
    }

    if (effectsChanged) {
        // Remove tags that are no longer granted by any remaining active effect
        for (const auto& tag : expiredTags) {
            bool stillGranted = false;
            for (const auto& rem : m_activeEffects) {
                if (std::find(rem.spec.grantedTags.begin(), rem.spec.grantedTags.end(), tag) != rem.spec.grantedTags.end()) {
                    stillGranted = true;
                    break;
                }
            }
            if (!stillGranted) m_tags.removeTag(tag);
        }
        m_attributes.recomputeModifiers(m_activeEffects);
    }
}

float AbilitySystemComponent::getCooldownRemaining(const std::string& name) const {
    auto it = m_cooldowns.find(name);
    return (it != m_cooldowns.end()) ? std::max(0.0f, it->second) : 0.0f;
}

void AbilitySystemComponent::resetAllCooldowns() {
    m_cooldowns.clear();
}

const char* AbilitySystemComponent::FailReasonName(AbilityFailReason r) {
    switch (r) {
        case AbilityFailReason::None:                 return "None";
        case AbilityFailReason::UnknownAbility:       return "UnknownAbility";
        case AbilityFailReason::OnCooldown:           return "OnCooldown";
        case AbilityFailReason::InsufficientResource: return "InsufficientResource";
        case AbilityFailReason::BlockedByTag:         return "BlockedByTag";
        case AbilityFailReason::MissingRequiredTag:   return "MissingRequiredTag";
        default:                                      return "Unknown";
    }
}

// ============================================================================
// 4. CombatSystem — Damage Mitigation, Sweep Hitbox, Hitscan & Proportional Nav
// ============================================================================

float CombatSystem::ComputeMitigatedDamage(float baseDamage, float weakpointMult, float armor) {
    if (!std::isfinite(baseDamage) || baseDamage <= 0.0f) return 0.0f;
    const float wMult = std::max(0.0f, std::isfinite(weakpointMult) ? weakpointMult : 1.0f);
    const float safeArmor = std::max(0.0f, std::isfinite(armor) ? armor : 0.0f);
    return baseDamage * wMult * (100.0f / (100.0f + safeArmor));
}

glm::vec3 CombatSystem::EvaluateBallisticPosition(const glm::vec3& p0, const glm::vec3& v0, const glm::vec3& g, float t) {
    return p0 + v0 * t + 0.5f * g * (t * t);
}

glm::vec3 CombatSystem::ComputeProportionalNavAccel(
    const glm::vec3& missilePos,
    const glm::vec3& missileVel,
    const glm::vec3& targetPos,
    const glm::vec3& targetVel,
    float navGainN,
    float maxAccel
) {
    const glm::vec3 r = targetPos - missilePos;
    const float distSq = glm::dot(r, r);
    if (distSq < 1e-6f) return glm::vec3(0.0f);
    const float dist = std::sqrt(distSq);
    const glm::vec3 rHat = r / dist;

    const float vMag = glm::length(missileVel);
    if (vMag < 1e-4f) return rHat * maxAccel;
    const glm::vec3 vHat = missileVel / vMag;

    // Relative velocity & Line-of-Sight angular rate Omega = (r x v_rel) / |r|^2
    const glm::vec3 vRel = targetVel - missileVel;
    const glm::vec3 omega = glm::cross(r, vRel) / distSq;
    const float closingSpeed = std::max(vMag, -glm::dot(rHat, vRel));

    // Classic 3D Proportional Navigation: a_PN = N * V_c * (Omega x v_hat)
    glm::vec3 accel = navGainN * closingSpeed * glm::cross(omega, vHat);

    // Pure-pursuit assist when missile is still pointing significantly off-axis (> 35 deg)
    const float align = glm::dot(vHat, rHat);
    if (align < 0.85f) {
        glm::vec3 lat = rHat - align * vHat;
        const float latLen = glm::length(lat);
        if (latLen > 1e-4f) {
            accel += (lat / latLen) * (maxAccel * 0.65f);
        }
    }

    const float aMag = glm::length(accel);
    if (!std::isfinite(aMag)) return glm::vec3(0.0f);
    if (aMag > maxAccel && maxAccel > 0.0f) {
        accel *= (maxAccel / aMag);
    }
    return accel;
}

CombatHitResult CombatSystem::SweepWeaponHitbox(
    const glm::vec3& segA,
    const glm::vec3& segB,
    float weaponRadius,
    const std::vector<HurtboxSphere>& hurtboxes,
    uint64_t ignoreOwnerId,
    float baseDamage,
    float targetArmor
) {
    CombatHitResult best{};
    float bestScore = -1.0f;
    const float wRad = std::max(0.0f, weaponRadius);

    for (const auto& hb : hurtboxes) {
        if (ignoreOwnerId != 0 && hb.ownerId == ignoreOwnerId) continue;
        const float t = closestPointOnSegmentT(segA, segB, hb.center);
        const glm::vec3 closest = segA + (segB - segA) * t;
        const glm::vec3 diff = closest - hb.center;
        const float dist = glm::length(diff);
        const float sumR = wRad + hb.radius;

        if (dist <= sumR) {
            // Favor higher weakpoint multipliers (Headshot > Body > Limb), tie-break by proximity
            const float score = hb.damageMultiplier * 100.0f - dist;
            if (!best.hit || score > bestScore) {
                bestScore         = score;
                best.hit          = true;
                best.targetId     = hb.ownerId;
                best.boneName     = hb.boneName;
                best.zone         = hb.zone;
                best.distance     = glm::length(closest - segA);
                best.hitNormal    = (dist > 1e-5f) ? (diff / dist) : glm::vec3(0.0f, 0.0f, 1.0f);
                best.hitPoint     = hb.center + best.hitNormal * hb.radius;
                best.weakpointMult = hb.damageMultiplier;
                best.finalDamage  = ComputeMitigatedDamage(baseDamage, hb.damageMultiplier, targetArmor);
            }
        }
    }
    return best;
}

CombatHitResult CombatSystem::CastHitscan(
    const glm::vec3& origin,
    const glm::vec3& direction,
    float maxDistance,
    const std::vector<HurtboxSphere>& hurtboxes,
    uint64_t ignoreOwnerId,
    float baseDamage,
    float targetArmor
) {
    CombatHitResult best{};
    const float dLen = glm::length(direction);
    if (dLen < 1e-6f || maxDistance <= 0.0f) return best;
    const glm::vec3 dir = direction / dLen;
    float bestT = maxDistance + 1.0f;

    for (const auto& hb : hurtboxes) {
        if (ignoreOwnerId != 0 && hb.ownerId == ignoreOwnerId) continue;
        const glm::vec3 oc = origin - hb.center;
        const float b = glm::dot(oc, dir);
        const float c = glm::dot(oc, oc) - hb.radius * hb.radius;
        const float disc = b * b - c;
        if (disc < 0.0f) continue;

        float t = -b - std::sqrt(disc);
        if (t < 0.0f) t = -b + std::sqrt(disc);
        if (t >= 0.0f && t <= maxDistance && t < bestT) {
            bestT             = t;
            best.hit          = true;
            best.targetId     = hb.ownerId;
            best.boneName     = hb.boneName;
            best.zone         = hb.zone;
            best.distance     = t;
            best.hitPoint     = origin + dir * t;
            const glm::vec3 n = best.hitPoint - hb.center;
            best.hitNormal    = (glm::length(n) > 1e-5f) ? glm::normalize(n) : -dir;
            best.weakpointMult = hb.damageMultiplier;
            best.finalDamage  = ComputeMitigatedDamage(baseDamage, hb.damageMultiplier, targetArmor);
        }
    }
    return best;
}

std::vector<HurtboxSphere> CombatSystem::BuildHumanoidHurtboxes(uint64_t ownerId, const glm::vec3& footPos, float height) {
    const float h = std::max(0.5f, height);
    std::vector<HurtboxSphere> out;
    out.reserve(4);
    out.push_back({ ownerId, "Head",       HurtboxZone::Head, footPos + glm::vec3(0.0f, 0.0f, h * 0.89f), h * 0.12f, 2.0f  });
    out.push_back({ ownerId, "Spine_Chest", HurtboxZone::Body, footPos + glm::vec3(0.0f, 0.0f, h * 0.58f), h * 0.22f, 1.0f  });
    out.push_back({ ownerId, "Pelvis",     HurtboxZone::Body, footPos + glm::vec3(0.0f, 0.0f, h * 0.38f), h * 0.18f, 1.0f  });
    out.push_back({ ownerId, "Legs",       HurtboxZone::Limb, footPos + glm::vec3(0.0f, 0.0f, h * 0.18f), h * 0.17f, 0.75f });
    return out;
}

const char* CombatSystem::ZoneName(HurtboxZone z) {
    switch (z) {
        case HurtboxZone::Head:         return "Head";
        case HurtboxZone::Body:         return "Body";
        case HurtboxZone::Limb:         return "Limb";
        case HurtboxZone::CriticalCore: return "CriticalCore";
        default:                        return "Body";
    }
}

// ============================================================================
// 5. ProjectileSystem
// ============================================================================

uint64_t ProjectileSystem::spawn(const ProjectileSpec& spec) {
    ActiveProjectile p{};
    p.id   = m_nextId++;
    p.spec = spec;
    const float dLen = glm::length(spec.direction);
    const glm::vec3 dir = (dLen > 1e-6f) ? (spec.direction / dLen) : glm::vec3(0.0f, 1.0f, 0.0f);
    p.spec.direction   = dir;
    p.position         = spec.origin;
    p.velocity         = dir * std::max(0.1f, spec.speed);
    p.penetrationsLeft = std::max(0, spec.maxPenetrations);
    p.bouncesLeft      = std::max(0, spec.maxBounces);
    p.alive            = true;
    m_projectiles.push_back(p);
    return p.id;
}

void ProjectileSystem::clear() {
    m_projectiles.clear();
}

void ProjectileSystem::step(
    float dt,
    const std::vector<HurtboxSphere>& hurtboxes,
    const std::unordered_map<uint64_t, glm::vec3>& targetPositions,
    const std::unordered_map<uint64_t, glm::vec3>& targetVelocities,
    const std::unordered_map<uint64_t, float>& targetArmors,
    std::vector<CombatHitResult>& outHits,
    float groundZ
) {
    if (!std::isfinite(dt) || dt <= 1e-6f) return;

    for (auto& p : m_projectiles) {
        if (!p.alive) continue;
        p.ageSec += dt;
        if (p.ageSec >= p.spec.maxLifetimeSec) {
            p.alive = false;
            continue;
        }

        const glm::vec3 prevPos = p.position;

        if (p.spec.kind == ProjectileKind::Ballistic) {
            // Exact parabolic step: p += v*dt + 0.5*g*dt^2, v += g*dt
            p.position = prevPos + p.velocity * dt + 0.5f * p.spec.gravity * (dt * dt);
            p.velocity += p.spec.gravity * dt;
        } else if (p.spec.kind == ProjectileKind::Homing) {
            auto itPos = targetPositions.find(p.spec.targetId);
            if (itPos != targetPositions.end()) {
                glm::vec3 tVel(0.0f);
                auto itVel = targetVelocities.find(p.spec.targetId);
                if (itVel != targetVelocities.end()) tVel = itVel->second;
                const glm::vec3 aPN = CombatSystem::ComputeProportionalNavAccel(
                    p.position, p.velocity, itPos->second, tVel, p.spec.navGainN, p.spec.maxTurnAccel);
                p.velocity += aPN * dt;
                // Maintain constant cruise speed for homing missile/spell
                const float vLen = glm::length(p.velocity);
                if (vLen > 1e-4f) {
                    p.velocity = (p.velocity / vLen) * std::max(0.1f, p.spec.speed);
                }
            }
            p.position = prevPos + p.velocity * dt;
        } else {
            p.position = prevPos + p.velocity * dt;
        }

        if (!isFiniteVec3(p.position) || !isFiniteVec3(p.velocity)) {
            p.alive = false;
            continue;
        }

        // Continuous swept collision against all scene hurtboxes (prevents high-speed tunneling!)
        CombatHitResult hit = CombatSystem::SweepWeaponHitbox(
            prevPos, p.position, p.spec.radius, hurtboxes, p.spec.ownerId, p.spec.baseDamage, 0.0f);
        if (hit.hit && hit.targetId != p.lastHitOwnerId) {
            float armor = 0.0f;
            auto itArm = targetArmors.find(hit.targetId);
            if (itArm != targetArmors.end()) armor = itArm->second;
            hit.finalDamage = CombatSystem::ComputeMitigatedDamage(p.spec.baseDamage, hit.weakpointMult, armor);
            outHits.push_back(hit);
            p.lastHitOwnerId = hit.targetId;
            if (p.penetrationsLeft > 0) {
                p.penetrationsLeft--;
            } else {
                p.alive = false;
                continue;
            }
        }

        // Ground collision & Ricochet
        if (p.position.z <= groundZ) {
            if (p.bouncesLeft > 0) {
                p.position.z = groundZ + 0.01f;
                p.velocity.z = std::abs(p.velocity.z) * 0.72f;
                p.bouncesLeft--;
            } else {
                p.position.z = groundZ;
                p.alive = false;
            }
        }
    }

    m_projectiles.erase(
        std::remove_if(m_projectiles.begin(), m_projectiles.end(), [](const ActiveProjectile& pr) { return !pr.alive; }),
        m_projectiles.end());
}

// ============================================================================
// 6. GameplayCombatManager
// ============================================================================

AbilitySystemComponent& GameplayCombatManager::getOrCreateASC(uint64_t actorUuid) {
    return m_ascs[actorUuid];
}

AbilitySystemComponent* GameplayCombatManager::findASC(uint64_t actorUuid) {
    auto it = m_ascs.find(actorUuid);
    return (it != m_ascs.end()) ? &it->second : nullptr;
}

const AbilitySystemComponent* GameplayCombatManager::findASC(uint64_t actorUuid) const {
    auto it = m_ascs.find(actorUuid);
    return (it != m_ascs.end()) ? &it->second : nullptr;
}

void GameplayCombatManager::removeASC(uint64_t actorUuid) {
    m_ascs.erase(actorUuid);
}

void GameplayCombatManager::tickAll(
    float dt,
    const std::unordered_map<uint64_t, glm::vec3>& actorPositions,
    const std::unordered_map<uint64_t, glm::vec3>& actorVelocities,
    std::vector<CombatHitResult>& outHits,
    float groundZ
) {
    std::unordered_map<uint64_t, float> armors;
    for (auto& kv : m_ascs) {
        kv.second.tick(dt);
        armors[kv.first] = kv.second.attributes().getCurrent(AttributeId::Armor);
    }

    m_projectiles.step(dt, m_hurtboxes, actorPositions, actorVelocities, armors, outHits, groundZ);

    // Automatically apply projectile damage to victim AbilitySystemComponent HP!
    for (const auto& hit : outHits) {
        if (auto* victim = findASC(hit.targetId)) {
            if (hit.finalDamage > 0.0f) {
                victim->attributes().modifyBase(AttributeId::HP, -hit.finalDamage);
            }
        }
    }
}

void GameplayCombatManager::clearAll() {
    m_ascs.clear();
    m_hurtboxes.clear();
    m_projectiles.clear();
}

} // namespace Cogent::Gameplay
