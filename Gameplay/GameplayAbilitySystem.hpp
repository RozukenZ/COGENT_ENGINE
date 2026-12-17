#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Gameplay {

// ============================================================================
// [FIX-89] Gameplay Ability System (GAS), Hierarchical Gameplay Tags,
// Timed Buffs/Debuffs, Weapon Sweep Hitbox / Bone Hurtbox Weakpoints,
// & Hitscan / Ballistic / Proportional-Navigation Homing Projectiles
// ============================================================================

// --- 1. Hierarchical Gameplay Tag Container ("Status.Stunned" matches "Status") ---
class GameplayTagContainer {
public:
    void addTag(const std::string& tag);
    void removeTag(const std::string& tag);
    void clear();

    bool hasExactTag(const std::string& tag) const;
    bool hasTag(const std::string& parentOrExactTag) const; // Hierarchical prefix match on '.'
    bool hasAny(const std::vector<std::string>& tags) const;
    bool hasAll(const std::vector<std::string>& tags) const;

    const std::vector<std::string>& getTags() const { return m_tags; }
    size_t count() const { return m_tags.size(); }

private:
    std::vector<std::string> m_tags;
};

// --- 2. Attributes & Timed Gameplay Effects (Buffs / Debuffs / DoT / HoT) ---
enum class AttributeId : int {
    HP = 0,
    MaxHP = 1,
    MP = 2,
    MaxMP = 3,
    Stamina = 4,
    MaxStamina = 5,
    Armor = 6,
    AttackPower = 7,
    MoveSpeedScale = 8,
    Count = 9
};

enum class EffectModifierOp : int {
    Add = 0,
    Multiply = 1,
    Override = 2
};

struct GameplayEffectSpec {
    std::string              id;
    AttributeId              attribute   = AttributeId::HP;
    EffectModifierOp         op          = EffectModifierOp::Add;
    float                    magnitude   = 0.0f;
    float                    durationSec = 0.0f; // 0 = instant, >0 = timed buff/debuff, <0 = infinite
    float                    periodSec   = 0.0f; // >0 = periodic DoT/HoT tick while active
    std::vector<std::string> grantedTags;
};

struct ActiveGameplayEffect {
    GameplayEffectSpec spec{};
    float              remainingSec = 0.0f;
    float              periodAccum  = 0.0f;
};

class AttributeSet {
public:
    AttributeSet();

    float getBase(AttributeId id) const;
    void  setBase(AttributeId id, float val);
    float getCurrent(AttributeId id) const;
    void  setCurrent(AttributeId id, float val);
    void  modifyBase(AttributeId id, float delta);
    void  clampVitals();

    void recomputeModifiers(const std::vector<ActiveGameplayEffect>& activeEffects);

    static bool ParseAttributeName(const std::string& name, AttributeId& outId);
    static const char* AttributeName(AttributeId id);

private:
    static constexpr size_t kCount = static_cast<size_t>(AttributeId::Count);
    std::array<float, kCount> m_base{};
    std::array<float, kCount> m_current{};
};

// --- 3. Gameplay Abilities (Costs, Cooldowns, Tag Gating) ---
struct GameplayAbilitySpec {
    std::string              name;
    std::string              abilityTag;
    float                    mpCost          = 0.0f;
    float                    staminaCost     = 0.0f;
    float                    hpCost          = 0.0f;
    float                    cooldownSec     = 0.0f;
    float                    baseDamage      = 0.0f;
    float                    rangeMeters     = 20.0f;
    float                    projectileSpeed = 24.0f;
    std::vector<std::string> requiredTags;
    std::vector<std::string> blockedByTags;
    std::vector<std::string> grantsTags;
};

enum class AbilityFailReason : int {
    None = 0,
    UnknownAbility = 1,
    OnCooldown = 2,
    InsufficientResource = 3,
    BlockedByTag = 4,
    MissingRequiredTag = 5
};

struct AbilityActivationResult {
    bool              succeeded         = false;
    AbilityFailReason failReason        = AbilityFailReason::None;
    float             remainingCooldown = 0.0f;
    float             damageOutput      = 0.0f;
};

class AbilitySystemComponent {
public:
    AbilitySystemComponent();

    void registerAbility(const GameplayAbilitySpec& spec);
    void registerDefaultAbilities(); // Fireball, Dash, Heal, PowerStrike
    bool hasAbility(const std::string& name) const;
    const GameplayAbilitySpec* findAbility(const std::string& name) const;

    AbilityActivationResult tryActivateAbility(const std::string& name);
    void                    applyEffect(const GameplayEffectSpec& spec);
    void                    tick(float dt);

    float getCooldownRemaining(const std::string& name) const;
    void  resetAllCooldowns();

    AttributeSet&        attributes()       { return m_attributes; }
    const AttributeSet&  attributes() const { return m_attributes; }
    GameplayTagContainer&       tags()       { return m_tags; }
    const GameplayTagContainer& tags() const { return m_tags; }
    const std::vector<ActiveGameplayEffect>& activeEffects() const { return m_activeEffects; }

    static const char* FailReasonName(AbilityFailReason r);

private:
    AttributeSet                                        m_attributes{};
    GameplayTagContainer                                m_tags{};
    std::unordered_map<std::string, GameplayAbilitySpec> m_abilities;
    std::unordered_map<std::string, float>               m_cooldowns;
    std::vector<ActiveGameplayEffect>                    m_activeEffects;
};

// --- 4. Combat Damage Mitigation, Weapon Sweep Hitbox & Bone Hurtbox Weakpoints ---
enum class HurtboxZone : int {
    Body = 0,
    Head = 1,
    Limb = 2,
    CriticalCore = 3
};

struct HurtboxSphere {
    uint64_t    ownerId          = 0;
    std::string boneName;
    HurtboxZone zone             = HurtboxZone::Body;
    glm::vec3   center{ 0.0f };
    float       radius           = 0.30f;
    float       damageMultiplier = 1.0f; // Head = 2.0x, Body = 1.0x, Limb = 0.75x
};

struct CombatHitResult {
    bool        hit           = false;
    uint64_t    targetId      = 0;
    std::string boneName;
    HurtboxZone zone          = HurtboxZone::Body;
    glm::vec3   hitPoint{ 0.0f };
    glm::vec3   hitNormal{ 0.0f, 0.0f, 1.0f };
    float       distance      = 0.0f;
    float       weakpointMult = 1.0f;
    float       finalDamage   = 0.0f;
};

// --- 5. Projectile System (Hitscan, Ballistic Gravity, Proportional Navigation Homing) ---
enum class ProjectileKind : int {
    Hitscan   = 0,
    Ballistic = 1,
    Homing    = 2
};

struct ProjectileSpec {
    ProjectileKind kind            = ProjectileKind::Ballistic;
    uint64_t       ownerId         = 0;
    uint64_t       targetId        = 0;
    glm::vec3      origin{ 0.0f };
    glm::vec3      direction{ 0.0f, 1.0f, 0.0f };
    float          speed           = 28.0f;
    glm::vec3      gravity{ 0.0f, 0.0f, -9.81f };
    float          baseDamage      = 50.0f;
    float          radius          = 0.12f;
    float          maxLifetimeSec  = 6.0f;
    float          navGainN        = 4.0f;   // Proportional Navigation gain N (3..5)
    float          maxTurnAccel    = 75.0f;  // Max lateral steering acceleration (m/s^2)
    int            maxPenetrations = 0;
    int            maxBounces      = 0;
};

struct ActiveProjectile {
    uint64_t       id = 0;
    ProjectileSpec spec{};
    glm::vec3      position{ 0.0f };
    glm::vec3      velocity{ 0.0f };
    float          ageSec           = 0.0f;
    int            penetrationsLeft = 0;
    int            bouncesLeft      = 0;
    bool           alive            = true;
    uint64_t       lastHitOwnerId   = 0;
};

class CombatSystem {
public:
    // Exact Armor Mitigation: D_final = D_base * M_weakpoint * (100 / (100 + max(0, Armor)))
    static float ComputeMitigatedDamage(float baseDamage, float weakpointMult, float armor);

    // Analytic Ballistic Trajectory: p(t) = p0 + v0*t + 0.5*g*t^2
    static glm::vec3 EvaluateBallisticPosition(const glm::vec3& p0, const glm::vec3& v0, const glm::vec3& g, float t);

    // Proportional Navigation (PN) Homing Steering Acceleration
    static glm::vec3 ComputeProportionalNavAccel(
        const glm::vec3& missilePos,
        const glm::vec3& missileVel,
        const glm::vec3& targetPos,
        const glm::vec3& targetVel,
        float navGainN,
        float maxAccel
    );

    // Swept Weapon Capsule/Segment vs Bone Hurtbox Spheres (prioritizes weakpoint hits!)
    static CombatHitResult SweepWeaponHitbox(
        const glm::vec3& segA,
        const glm::vec3& segB,
        float weaponRadius,
        const std::vector<HurtboxSphere>& hurtboxes,
        uint64_t ignoreOwnerId = 0,
        float baseDamage = 0.0f,
        float targetArmor = 0.0f
    );

    // Instant Hitscan Ray vs Bone Hurtbox Spheres
    static CombatHitResult CastHitscan(
        const glm::vec3& origin,
        const glm::vec3& direction,
        float maxDistance,
        const std::vector<HurtboxSphere>& hurtboxes,
        uint64_t ignoreOwnerId = 0,
        float baseDamage = 0.0f,
        float targetArmor = 0.0f
    );

    // Auto-generates standard anatomical Head (2.0x), Torso (1.0x), and Limb (0.75x) hurtboxes
    static std::vector<HurtboxSphere> BuildHumanoidHurtboxes(uint64_t ownerId, const glm::vec3& footPos, float height = 1.80f);

    static const char* ZoneName(HurtboxZone z);
};

class ProjectileSystem {
public:
    uint64_t spawn(const ProjectileSpec& spec);
    void     clear();

    // Steps all active ballistic & homing projectiles with continuous swept hit detection + ricochet
    void step(
        float dt,
        const std::vector<HurtboxSphere>& hurtboxes,
        const std::unordered_map<uint64_t, glm::vec3>& targetPositions,
        const std::unordered_map<uint64_t, glm::vec3>& targetVelocities,
        const std::unordered_map<uint64_t, float>& targetArmors,
        std::vector<CombatHitResult>& outHits,
        float groundZ = 0.0f
    );

    const std::vector<ActiveProjectile>& getActive() const { return m_projectiles; }
    size_t activeCount() const { return m_projectiles.size(); }

private:
    uint64_t                      m_nextId = 1;
    std::vector<ActiveProjectile> m_projectiles;
};

// --- 6. Engine-Wide GAS & Combat Coordinator (Used by Engine Loop & Luau Bindings) ---
class GameplayCombatManager {
public:
    AbilitySystemComponent& getOrCreateASC(uint64_t actorUuid);
    AbilitySystemComponent* findASC(uint64_t actorUuid);
    const AbilitySystemComponent* findASC(uint64_t actorUuid) const;
    void removeASC(uint64_t actorUuid);

    void clearSceneHurtboxes() { m_hurtboxes.clear(); }
    void addHurtbox(const HurtboxSphere& hb) { m_hurtboxes.push_back(hb); }
    const std::vector<HurtboxSphere>& getHurtboxes() const { return m_hurtboxes; }

    ProjectileSystem&       projectiles()       { return m_projectiles; }
    const ProjectileSystem& projectiles() const { return m_projectiles; }

    void tickAll(
        float dt,
        const std::unordered_map<uint64_t, glm::vec3>& actorPositions,
        const std::unordered_map<uint64_t, glm::vec3>& actorVelocities,
        std::vector<CombatHitResult>& outHits,
        float groundZ = 0.0f
    );

    void clearAll();

private:
    std::unordered_map<uint64_t, AbilitySystemComponent> m_ascs;
    std::vector<HurtboxSphere>                           m_hurtboxes;
    ProjectileSystem                                     m_projectiles;
};

} // namespace Cogent::Gameplay
