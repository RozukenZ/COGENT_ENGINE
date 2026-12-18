#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Cogent::Gameplay {

// ============================================================================
// [FIX-90] RPG / Adventure Systems (JSON Data-Driven):
//   1. Inventory & Equipment Slots (Stacking, Max Weight, Crafting Recipes)
//   2. Weighted Loot Table (Exact O(log N) CDF Binary Search)
//   3. Quest & Objective Tracker (Directed Acyclic Graph: Locked->Active->Completed/Failed)
//   4. Branching Dialogue Tree (Tag/Item-Gated Choices -> Quest/Item/Tag Actions)
// ============================================================================

// --- 1. Inventory, Equipment & Crafting ---
enum class EquipSlot : int {
    None      = 0,
    Weapon    = 1,
    Helmet    = 2,
    Armor     = 3,
    Accessory = 4
};

struct ItemDefinition {
    std::string id;
    std::string displayName;
    std::string category   = "Misc"; // Consumable, Weapon, Armor, Quest, Material
    int         maxStack   = 30;
    float       unitWeight = 0.5f;
    EquipSlot   equipSlot  = EquipSlot::None;
    float       attackBonus = 0.0f;
    float       armorBonus  = 0.0f;
    int         valueGold   = 10;
};

struct InventorySlot {
    std::string itemId;
    int         quantity = 0;
};

struct CraftingIngredient {
    std::string itemId;
    int         quantity = 1;
};

struct CraftingRecipe {
    std::string                     id;
    std::string                     outputItemId;
    int                             outputQuantity = 1;
    std::vector<CraftingIngredient> ingredients;
};

class InventorySystem {
public:
    InventorySystem() = default;

    void registerItem(const ItemDefinition& def);
    void registerDefaultItems(); // potion_hp (maxStack=30), iron_sword, steel_armor, herb, crystal, gold_coin
    const ItemDefinition* findItem(const std::string& itemId) const;

    void setMaxSlots(size_t maxSlots) { m_maxSlots = maxSlots; }
    void setMaxWeight(float maxWeight) { m_maxWeight = maxWeight; }
    size_t getMaxSlots() const { return m_maxSlots; }
    float  getMaxWeight() const { return m_maxWeight; }

    // Adds up to `quantity` respecting maxStack, maxSlots & maxWeight. Returns actual added count.
    int  addItem(const std::string& itemId, int quantity);
    // Removes up to `quantity` across slots. Returns actual removed count.
    int  removeItem(const std::string& itemId, int quantity);
    int  getItemCount(const std::string& itemId) const;
    bool hasItem(const std::string& itemId, int minCount = 1) const;

    float  getCurrentWeight() const;
    size_t getUsedSlotCount() const { return m_slots.size(); }
    const std::vector<InventorySlot>& getSlots() const { return m_slots; }

    // Equipment management
    bool equipItem(const std::string& itemId);
    bool unequipSlot(EquipSlot slot);
    std::string getEquippedItem(EquipSlot slot) const;
    float getTotalEquipAttackBonus() const;
    float getTotalEquipArmorBonus() const;

    // Crafting recipes
    void registerRecipe(const CraftingRecipe& recipe);
    bool canCraft(const std::string& recipeId) const;
    bool craft(const std::string& recipeId);

    // Lightweight JSON serialization / deserialization (zero external dependencies)
    std::string exportToJson() const;
    bool        importFromJson(const std::string& json);
    void        clearItems();

private:
    size_t                                         m_maxSlots  = 24;
    float                                          m_maxWeight = 120.0f;
    std::unordered_map<std::string, ItemDefinition> m_itemDb;
    std::vector<InventorySlot>                     m_slots;
    std::unordered_map<int, std::string>           m_equipped; // EquipSlot -> itemId
    std::unordered_map<std::string, CraftingRecipe> m_recipes;
};

// --- 2. Weighted Loot Table (Exact O(log N) CDF Binary Search) ---
struct LootEntry {
    std::string itemId;
    float       weight  = 1.0f;
    int         minQty  = 1;
    int         maxQty  = 1;
};

struct LootRollResult {
    bool        valid    = false;
    std::string itemId;
    int         quantity = 0;
    size_t      entryIdx = 0;
};

class WeightedLootTable {
public:
    void addEntry(const LootEntry& entry);
    void clear();
    void rebuildCdf();

    // Exact theoretical probability P(i) = w_i / sum(w_k)
    float getProbability(size_t index) const;
    float getTotalWeight() const { return m_totalWeight; }
    size_t entryCount() const { return m_entries.size(); }
    const std::vector<LootEntry>& getEntries() const { return m_entries; }

    // Deterministic O(log N) CDF binary search roll using uniform u in [0, 1)
    LootRollResult rollUniform(float u01, float qtyU01 = 0.0f) const;
    // Stateful xorshift64* PRNG roll (fast, portable, deterministic across platforms)
    LootRollResult roll(uint64_t& rngState) const;

    static WeightedLootTable CreateDemoChestTable();

private:
    std::vector<LootEntry> m_entries;
    std::vector<float>     m_cdf;         // Monotonically increasing cumulative weights
    float                  m_totalWeight = 0.0f;
    bool                   m_dirty       = true;
};

// --- 3. Quest & Objective Tracker (Directed Acyclic Graph — DAG) ---
enum class QuestState : int {
    Locked    = 0,
    Active    = 1,
    Completed = 2,
    Failed    = 3
};

struct QuestObjective {
    std::string id;
    std::string description;
    int         currentCount  = 0;
    int         requiredCount = 1;
    bool        optional      = false;

    bool isComplete() const { return currentCount >= requiredCount; }
};

struct QuestDefinition {
    std::string                 id;
    std::string                 title;
    std::string                 description;
    std::vector<std::string>    prerequisiteQuestIds; // DAG edges!
    std::vector<QuestObjective> objectives;
    std::string                 rewardItemId;
    int                         rewardQuantity = 0;
    int                         rewardGold     = 0;
    bool                        autoActivateWhenUnlocked = false;
    QuestState                  state          = QuestState::Locked;
};

class QuestTracker {
public:
    bool registerQuest(const QuestDefinition& def);
    // Validates no cyclic prerequisite edges exist in the Quest DAG (DFS 3-color cycle check)
    bool validateAcyclicDAG() const;

    bool startQuest(const std::string& questId);
    bool failQuest(const std::string& questId);
    bool advanceObjective(const std::string& questId, const std::string& objectiveId, int delta = 1);
    void evaluatePrerequisites();

    QuestState getQuestState(const std::string& questId) const;
    const QuestDefinition* findQuest(const std::string& questId) const;
    std::vector<const QuestDefinition*> getQuestsByState(QuestState st) const;
    std::string buildHudObjectiveSummary() const;

    std::string exportToJson() const;
    void clear() { m_quests.clear(); m_order.clear(); }

    static const char* StateName(QuestState st);

private:
    std::unordered_map<std::string, QuestDefinition> m_quests;
    std::vector<std::string>                         m_order;
};

// --- 4. Branching Dialogue Tree (Condition-Gated Choices -> Quest/Item/Tag Actions) ---
struct DialogueChoice {
    std::string text;
    std::string nextNodeId;              // Empty = ends dialogue
    std::string requiredTag;             // Optional tag gate
    std::string requiredItemId;          // Optional item gate
    int         requiredItemCount = 0;
    // Side-effects executed on selection
    std::string grantTag;
    std::string grantItemId;
    int         grantItemCount = 0;
    std::string startQuestId;
    std::string advanceQuestId;
    std::string advanceObjectiveId;
};

struct DialogueNode {
    std::string                 id;
    std::string                 speaker;
    std::string                 text;
    std::vector<DialogueChoice> choices;
};

struct DialogueContext {
    InventorySystem*                             inventory = nullptr;
    QuestTracker*                                quests    = nullptr;
    std::function<bool(const std::string&)>      hasTagFn;
    std::function<void(const std::string&)>      addTagFn;
};

class DialogueTree {
public:
    void addNode(const DialogueNode& node);
    void clear();

    bool start(const std::string& startNodeId);
    void end();
    bool isActive() const { return !m_currentNodeId.empty(); }
    const DialogueNode* getCurrentNode() const;
    const std::string& getCurrentNodeId() const { return m_currentNodeId; }

    // Evaluates which choices on the current node are currently selectable given tags/items
    std::vector<size_t> getAvailableChoiceIndices(const DialogueContext& ctx) const;
    bool                isChoiceAvailable(size_t choiceIndex, const DialogueContext& ctx) const;

    // Selects choiceIndex on current node, executes side-effects, and advances to nextNodeId
    bool selectChoice(size_t choiceIndex, DialogueContext& ctx);

    static DialogueTree CreateDemoNpcDialogue();

private:
    std::unordered_map<std::string, DialogueNode> m_nodes;
    std::string                                   m_currentNodeId;
};

// --- 5. Unified Engine RPG Manager (Wired to Engine & Luau Inventory.* / Quest.* / Dialogue.*) ---
class RPGManager {
public:
    RPGManager();

    InventorySystem&   getOrCreateInventory(uint64_t actorUuid);
    InventorySystem*   findInventory(uint64_t actorUuid);
    QuestTracker&      quests()      { return m_quests; }
    const QuestTracker& quests() const { return m_quests; }
    DialogueTree&      dialogue()    { return m_dialogue; }
    const DialogueTree& dialogue() const { return m_dialogue; }
    WeightedLootTable& lootTable()   { return m_defaultLoot; }
    const WeightedLootTable& lootTable() const { return m_defaultLoot; }

    uint64_t& rngState() { return m_rngState; }
    void setupDemoContent();
    void clearAll();

private:
    std::unordered_map<uint64_t, InventorySystem> m_inventories;
    QuestTracker                                  m_quests;
    DialogueTree                                  m_dialogue;
    WeightedLootTable                             m_defaultLoot;
    uint64_t                                      m_rngState = 0x9E3779B97F4A7C15ULL;
};

} // namespace Cogent::Gameplay
