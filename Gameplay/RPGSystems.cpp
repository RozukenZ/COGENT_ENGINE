#include "RPGSystems.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace Cogent::Gameplay {

namespace {
uint64_t xorshift64Star(uint64_t& state) {
    if (state == 0) state = 0x9E3779B97F4A7C15ULL;
    uint64_t x = state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state = x;
    return x * 2685821657736338717ULL;
}

float nextUniform01(uint64_t& state) {
    // 24-bit mantissa uniform float in [0, 1)
    const uint64_t r = xorshift64Star(state);
    return static_cast<float>((r >> 40) & 0xFFFFFFu) / 16777216.0f;
}

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}
} // namespace

// ============================================================================
// 1. InventorySystem
// ============================================================================

void InventorySystem::registerItem(const ItemDefinition& def) {
    if (def.id.empty()) return;
    ItemDefinition clean = def;
    clean.maxStack   = std::max(1, clean.maxStack);
    clean.unitWeight = std::max(0.0f, clean.unitWeight);
    m_itemDb[clean.id] = clean;
}

void InventorySystem::registerDefaultItems() {
    registerItem({ "potion_hp",   "Health Potion",  "Consumable", 30, 0.25f, EquipSlot::None,      0.0f,  0.0f, 15 });
    registerItem({ "potion_mp",   "Mana Potion",    "Consumable", 30, 0.25f, EquipSlot::None,      0.0f,  0.0f, 20 });
    registerItem({ "herb",        "Healing Herb",   "Material",   50, 0.10f, EquipSlot::None,      0.0f,  0.0f,  5 });
    registerItem({ "crystal",     "Arcane Crystal", "Material",   20, 0.40f, EquipSlot::None,      0.0f,  0.0f, 50 });
    registerItem({ "iron_sword",  "Iron Sword",     "Weapon",      1, 3.50f, EquipSlot::Weapon,   18.0f,  0.0f, 80 });
    registerItem({ "steel_armor", "Steel Cuirass",  "Armor",       1, 7.00f, EquipSlot::Armor,     0.0f, 35.0f, 120 });
    registerItem({ "gold_coin",   "Gold Coin",      "Currency", 9999, 0.00f, EquipSlot::None,      0.0f,  0.0f,  1 });
    registerItem({ "relic_key",   "Ancient Relic",  "Quest",       1, 0.50f, EquipSlot::Accessory, 5.0f,  5.0f, 200 });

    CraftingRecipe brewPotion{};
    brewPotion.id             = "craft_potion_hp";
    brewPotion.outputItemId   = "potion_hp";
    brewPotion.outputQuantity = 1;
    brewPotion.ingredients    = { { "herb", 2 } };
    registerRecipe(brewPotion);
}

const ItemDefinition* InventorySystem::findItem(const std::string& itemId) const {
    auto it = m_itemDb.find(itemId);
    return (it != m_itemDb.end()) ? &it->second : nullptr;
}

float InventorySystem::getCurrentWeight() const {
    float total = 0.0f;
    for (const auto& sl : m_slots) {
        if (const auto* def = findItem(sl.itemId)) {
            total += def->unitWeight * static_cast<float>(sl.quantity);
        }
    }
    return total;
}

int InventorySystem::addItem(const std::string& itemId, int quantity) {
    if (itemId.empty() || quantity <= 0) return 0;
    const ItemDefinition* def = findItem(itemId);
    const int maxStack = def ? def->maxStack : 99;
    const float unitW  = def ? def->unitWeight : 0.0f;

    // Enforce max weight capacity
    int allowed = quantity;
    if (unitW > 1e-6f) {
        const float availW = std::max(0.0f, m_maxWeight - getCurrentWeight());
        const int maxByWeight = static_cast<int>(std::floor((availW + 1e-4f) / unitW));
        allowed = std::min(allowed, std::max(0, maxByWeight));
    }
    if (allowed <= 0) return 0;

    int remaining = allowed;

    // 1. Fill existing partial stacks first
    for (auto& sl : m_slots) {
        if (remaining <= 0) break;
        if (sl.itemId == itemId && sl.quantity < maxStack) {
            const int space = maxStack - sl.quantity;
            const int add   = std::min(remaining, space);
            sl.quantity += add;
            remaining   -= add;
        }
    }

    // 2. Allocate new slots for overflow while under m_maxSlots
    while (remaining > 0 && m_slots.size() < m_maxSlots) {
        const int add = std::min(remaining, maxStack);
        m_slots.push_back({ itemId, add });
        remaining -= add;
    }

    return allowed - remaining;
}

int InventorySystem::removeItem(const std::string& itemId, int quantity) {
    if (itemId.empty() || quantity <= 0) return 0;
    int remaining = quantity;
    // Remove from tail stacks first (keeps full stacks neat)
    for (int i = static_cast<int>(m_slots.size()) - 1; i >= 0 && remaining > 0; --i) {
        auto& sl = m_slots[static_cast<size_t>(i)];
        if (sl.itemId != itemId) continue;
        const int take = std::min(remaining, sl.quantity);
        sl.quantity -= take;
        remaining   -= take;
    }
    m_slots.erase(
        std::remove_if(m_slots.begin(), m_slots.end(), [](const InventorySlot& s) { return s.quantity <= 0; }),
        m_slots.end());
    return quantity - remaining;
}

int InventorySystem::getItemCount(const std::string& itemId) const {
    int total = 0;
    for (const auto& sl : m_slots) {
        if (sl.itemId == itemId) total += sl.quantity;
    }
    return total;
}

bool InventorySystem::hasItem(const std::string& itemId, int minCount) const {
    return getItemCount(itemId) >= std::max(1, minCount);
}

bool InventorySystem::equipItem(const std::string& itemId) {
    const auto* def = findItem(itemId);
    if (!def || def->equipSlot == EquipSlot::None) return false;
    if (!hasItem(itemId, 1)) return false;
    const int slotKey = static_cast<int>(def->equipSlot);
    // Return previously equipped item to inventory if present
    auto it = m_equipped.find(slotKey);
    if (it != m_equipped.end() && !it->second.empty()) {
        addItem(it->second, 1);
    }
    removeItem(itemId, 1);
    m_equipped[slotKey] = itemId;
    return true;
}

bool InventorySystem::unequipSlot(EquipSlot slot) {
    const int slotKey = static_cast<int>(slot);
    auto it = m_equipped.find(slotKey);
    if (it == m_equipped.end() || it->second.empty()) return false;
    if (addItem(it->second, 1) < 1) return false;
    m_equipped.erase(it);
    return true;
}

std::string InventorySystem::getEquippedItem(EquipSlot slot) const {
    auto it = m_equipped.find(static_cast<int>(slot));
    return (it != m_equipped.end()) ? it->second : std::string{};
}

float InventorySystem::getTotalEquipAttackBonus() const {
    float total = 0.0f;
    for (const auto& kv : m_equipped) {
        if (const auto* def = findItem(kv.second)) total += def->attackBonus;
    }
    return total;
}

float InventorySystem::getTotalEquipArmorBonus() const {
    float total = 0.0f;
    for (const auto& kv : m_equipped) {
        if (const auto* def = findItem(kv.second)) total += def->armorBonus;
    }
    return total;
}

void InventorySystem::registerRecipe(const CraftingRecipe& recipe) {
    if (!recipe.id.empty()) m_recipes[recipe.id] = recipe;
}

bool InventorySystem::canCraft(const std::string& recipeId) const {
    auto it = m_recipes.find(recipeId);
    if (it == m_recipes.end()) return false;
    for (const auto& ing : it->second.ingredients) {
        if (!hasItem(ing.itemId, ing.quantity)) return false;
    }
    return true;
}

bool InventorySystem::craft(const std::string& recipeId) {
    if (!canCraft(recipeId)) return false;
    const auto& rec = m_recipes[recipeId];
    for (const auto& ing : rec.ingredients) {
        removeItem(ing.itemId, ing.quantity);
    }
    addItem(rec.outputItemId, rec.outputQuantity);
    return true;
}

std::string InventorySystem::exportToJson() const {
    std::ostringstream oss;
    oss << "{\"maxSlots\":" << m_maxSlots << ",\"maxWeight\":" << m_maxWeight << ",\"slots\":[";
    for (size_t i = 0; i < m_slots.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"id\":\"" << escapeJson(m_slots[i].itemId) << "\",\"qty\":" << m_slots[i].quantity << "}";
    }
    oss << "]}";
    return oss.str();
}

bool InventorySystem::importFromJson(const std::string& json) {
    // Minimal deterministic parser matching exportToJson format
    clearItems();
    size_t pos = json.find("\"slots\":[");
    if (pos == std::string::npos) return false;
    pos += 9;
    while (pos < json.size()) {
        const size_t idKey = json.find("\"id\":\"", pos);
        if (idKey == std::string::npos) break;
        const size_t idStart = idKey + 6;
        const size_t idEnd = json.find('"', idStart);
        if (idEnd == std::string::npos) break;
        const std::string itemId = json.substr(idStart, idEnd - idStart);

        const size_t qtyKey = json.find("\"qty\":", idEnd);
        if (qtyKey == std::string::npos) break;
        const int qty = std::atoi(json.c_str() + qtyKey + 6);
        if (!itemId.empty() && qty > 0) {
            addItem(itemId, qty);
        }
        pos = qtyKey + 6;
    }
    return true;
}

void InventorySystem::clearItems() {
    m_slots.clear();
    m_equipped.clear();
}

// ============================================================================
// 2. WeightedLootTable (Exact O(log N) CDF Binary Search)
// ============================================================================

void WeightedLootTable::addEntry(const LootEntry& entry) {
    if (entry.itemId.empty() || entry.weight <= 0.0f) return;
    LootEntry clean = entry;
    clean.minQty = std::max(1, clean.minQty);
    clean.maxQty = std::max(clean.minQty, clean.maxQty);
    m_entries.push_back(clean);
    m_dirty = true;
}

void WeightedLootTable::clear() {
    m_entries.clear();
    m_cdf.clear();
    m_totalWeight = 0.0f;
    m_dirty = false;
}

void WeightedLootTable::rebuildCdf() {
    m_cdf.clear();
    m_cdf.reserve(m_entries.size());
    float acc = 0.0f;
    for (const auto& e : m_entries) {
        acc += e.weight;
        m_cdf.push_back(acc);
    }
    m_totalWeight = acc;
    m_dirty = false;
}

float WeightedLootTable::getProbability(size_t index) const {
    if (m_entries.empty() || index >= m_entries.size()) return 0.0f;
    float total = m_totalWeight;
    if (m_dirty) {
        total = 0.0f;
        for (const auto& e : m_entries) total += e.weight;
    }
    return (total > 1e-8f) ? (m_entries[index].weight / total) : 0.0f;
}

LootRollResult WeightedLootTable::rollUniform(float u01, float qtyU01) const {
    LootRollResult res{};
    if (m_entries.empty()) return res;

    // Ensure valid CDF even if caller forgot rebuildCdf()
    std::vector<float> localCdf;
    const std::vector<float>* cdfPtr = &m_cdf;
    float totalW = m_totalWeight;
    if (m_dirty || m_cdf.size() != m_entries.size()) {
        localCdf.reserve(m_entries.size());
        totalW = 0.0f;
        for (const auto& e : m_entries) {
            totalW += e.weight;
            localCdf.push_back(totalW);
        }
        cdfPtr = &localCdf;
    }
    if (totalW <= 1e-8f) return res;

    const float u = std::clamp(u01, 0.0f, 0.9999999f);
    const float target = u * totalW;
    // O(log N) binary search on strictly increasing CDF!
    auto it = std::lower_bound(cdfPtr->begin(), cdfPtr->end(), target);
    size_t idx = (it == cdfPtr->end()) ? (m_entries.size() - 1) : static_cast<size_t>(it - cdfPtr->begin());
    if (idx >= m_entries.size()) idx = m_entries.size() - 1;

    const auto& entry = m_entries[idx];
    const int span = entry.maxQty - entry.minQty;
    const int qty  = entry.minQty + ((span > 0) ? static_cast<int>(std::floor(std::clamp(qtyU01, 0.0f, 0.999999f) * static_cast<float>(span + 1))) : 0);

    res.valid    = true;
    res.itemId   = entry.itemId;
    res.quantity = qty;
    res.entryIdx = idx;
    return res;
}

LootRollResult WeightedLootTable::roll(uint64_t& rngState) const {
    const float u1 = nextUniform01(rngState);
    const float u2 = nextUniform01(rngState);
    return rollUniform(u1, u2);
}

WeightedLootTable WeightedLootTable::CreateDemoChestTable() {
    WeightedLootTable tbl;
    tbl.addEntry({ "potion_hp",   60.0f, 1, 3 }); // 60% Common
    tbl.addEntry({ "iron_sword",  25.0f, 1, 1 }); // 25% Uncommon
    tbl.addEntry({ "crystal",     10.0f, 1, 2 }); // 10% Rare
    tbl.addEntry({ "steel_armor",  5.0f, 1, 1 }); //  5% Epic
    tbl.rebuildCdf();
    return tbl;
}

// ============================================================================
// 3. QuestTracker (Directed Acyclic Graph — DAG)
// ============================================================================

bool QuestTracker::registerQuest(const QuestDefinition& def) {
    if (def.id.empty()) return false;
    const bool isNew = (m_quests.find(def.id) == m_quests.end());
    m_quests[def.id] = def;
    if (isNew) m_order.push_back(def.id);
    return true;
}

bool QuestTracker::validateAcyclicDAG() const {
    // 3-color DFS: 0 = unvisited, 1 = visiting (in current stack), 2 = visited safe
    std::unordered_map<std::string, int> color;
    for (const auto& id : m_order) color[id] = 0;

    std::function<bool(const std::string&)> hasCycle = [&](const std::string& u) -> bool {
        color[u] = 1;
        auto it = m_quests.find(u);
        if (it != m_quests.end()) {
            for (const auto& prereq : it->second.prerequisiteQuestIds) {
                auto pit = color.find(prereq);
                if (pit == color.end()) continue;
                if (pit->second == 1) return true; // Back-edge cycle found!
                if (pit->second == 0 && hasCycle(prereq)) return true;
            }
        }
        color[u] = 2;
        return false;
    };

    for (const auto& id : m_order) {
        if (color[id] == 0 && hasCycle(id)) return false;
    }
    return true;
}

bool QuestTracker::startQuest(const std::string& questId) {
    auto it = m_quests.find(questId);
    if (it == m_quests.end()) return false;
    auto& q = it->second;
    if (q.state == QuestState::Completed || q.state == QuestState::Failed) return false;

    // Verify all DAG prerequisites are Completed
    for (const auto& pre : q.prerequisiteQuestIds) {
        if (getQuestState(pre) != QuestState::Completed) {
            return false;
        }
    }
    q.state = QuestState::Active;
    return true;
}

bool QuestTracker::failQuest(const std::string& questId) {
    auto it = m_quests.find(questId);
    if (it == m_quests.end() || it->second.state != QuestState::Active) return false;
    it->second.state = QuestState::Failed;
    return true;
}

bool QuestTracker::advanceObjective(const std::string& questId, const std::string& objectiveId, int delta) {
    auto it = m_quests.find(questId);
    if (it == m_quests.end() || it->second.state != QuestState::Active) return false;
    auto& q = it->second;

    bool found = false;
    for (auto& obj : q.objectives) {
        if (obj.id == objectiveId) {
            obj.currentCount = std::clamp(obj.currentCount + delta, 0, obj.requiredCount);
            found = true;
            break;
        }
    }
    if (!found) return false;

    // Check if all required objectives are now complete -> auto-complete quest & evaluate DAG!
    bool allDone = true;
    for (const auto& obj : q.objectives) {
        if (!obj.optional && !obj.isComplete()) {
            allDone = false;
            break;
        }
    }
    if (allDone) {
        q.state = QuestState::Completed;
        evaluatePrerequisites();
    }
    return true;
}

void QuestTracker::evaluatePrerequisites() {
    for (const auto& id : m_order) {
        auto& q = m_quests[id];
        if (q.state != QuestState::Locked || !q.autoActivateWhenUnlocked) continue;
        bool allMet = true;
        for (const auto& pre : q.prerequisiteQuestIds) {
            if (getQuestState(pre) != QuestState::Completed) {
                allMet = false;
                break;
            }
        }
        if (allMet) {
            q.state = QuestState::Active;
        }
    }
}

QuestState QuestTracker::getQuestState(const std::string& questId) const {
    auto it = m_quests.find(questId);
    return (it != m_quests.end()) ? it->second.state : QuestState::Locked;
}

const QuestDefinition* QuestTracker::findQuest(const std::string& questId) const {
    auto it = m_quests.find(questId);
    return (it != m_quests.end()) ? &it->second : nullptr;
}

std::vector<const QuestDefinition*> QuestTracker::getQuestsByState(QuestState st) const {
    std::vector<const QuestDefinition*> out;
    for (const auto& id : m_order) {
        auto it = m_quests.find(id);
        if (it != m_quests.end() && it->second.state == st) out.push_back(&it->second);
    }
    return out;
}

std::string QuestTracker::buildHudObjectiveSummary() const {
    std::ostringstream oss;
    int activeCount = 0;
    for (const auto& id : m_order) {
        const auto& q = m_quests.at(id);
        if (q.state != QuestState::Active) continue;
        if (activeCount++ > 0) oss << " | ";
        oss << q.title << ": ";
        for (size_t i = 0; i < q.objectives.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << q.objectives[i].description << " (" << q.objectives[i].currentCount
                << "/" << q.objectives[i].requiredCount << ")";
        }
    }
    return (activeCount == 0) ? std::string("No active quests") : oss.str();
}

std::string QuestTracker::exportToJson() const {
    std::ostringstream oss;
    oss << "{\"quests\":[";
    for (size_t i = 0; i < m_order.size(); ++i) {
        const auto& q = m_quests.at(m_order[i]);
        if (i > 0) oss << ",";
        oss << "{\"id\":\"" << escapeJson(q.id) << "\",\"state\":\"" << StateName(q.state) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

const char* QuestTracker::StateName(QuestState st) {
    switch (st) {
        case QuestState::Locked:    return "Locked";
        case QuestState::Active:    return "Active";
        case QuestState::Completed: return "Completed";
        case QuestState::Failed:    return "Failed";
        default:                    return "Locked";
    }
}

// ============================================================================
// 4. DialogueTree
// ============================================================================

void DialogueTree::addNode(const DialogueNode& node) {
    if (!node.id.empty()) m_nodes[node.id] = node;
}

void DialogueTree::clear() {
    m_nodes.clear();
    m_currentNodeId.clear();
}

bool DialogueTree::start(const std::string& startNodeId) {
    if (m_nodes.find(startNodeId) == m_nodes.end()) return false;
    m_currentNodeId = startNodeId;
    return true;
}

void DialogueTree::end() {
    m_currentNodeId.clear();
}

const DialogueNode* DialogueTree::getCurrentNode() const {
    if (m_currentNodeId.empty()) return nullptr;
    auto it = m_nodes.find(m_currentNodeId);
    return (it != m_nodes.end()) ? &it->second : nullptr;
}

bool DialogueTree::isChoiceAvailable(size_t choiceIndex, const DialogueContext& ctx) const {
    const auto* node = getCurrentNode();
    if (!node || choiceIndex >= node->choices.size()) return false;
    const auto& ch = node->choices[choiceIndex];

    if (!ch.requiredTag.empty()) {
        if (!ctx.hasTagFn || !ctx.hasTagFn(ch.requiredTag)) return false;
    }
    if (!ch.requiredItemId.empty() && ch.requiredItemCount > 0) {
        if (!ctx.inventory || !ctx.inventory->hasItem(ch.requiredItemId, ch.requiredItemCount)) return false;
    }
    return true;
}

std::vector<size_t> DialogueTree::getAvailableChoiceIndices(const DialogueContext& ctx) const {
    std::vector<size_t> out;
    const auto* node = getCurrentNode();
    if (!node) return out;
    for (size_t i = 0; i < node->choices.size(); ++i) {
        if (isChoiceAvailable(i, ctx)) out.push_back(i);
    }
    return out;
}

bool DialogueTree::selectChoice(size_t choiceIndex, DialogueContext& ctx) {
    const auto* node = getCurrentNode();
    if (!node || choiceIndex >= node->choices.size()) return false;
    if (!isChoiceAvailable(choiceIndex, ctx)) return false;

    const DialogueChoice ch = node->choices[choiceIndex]; // Copy before node transition

    // Execute side-effects
    if (!ch.grantTag.empty() && ctx.addTagFn) {
        ctx.addTagFn(ch.grantTag);
    }
    if (!ch.grantItemId.empty() && ch.grantItemCount > 0 && ctx.inventory) {
        ctx.inventory->addItem(ch.grantItemId, ch.grantItemCount);
    }
    if (!ch.startQuestId.empty() && ctx.quests) {
        ctx.quests->startQuest(ch.startQuestId);
    }
    if (!ch.advanceQuestId.empty() && !ch.advanceObjectiveId.empty() && ctx.quests) {
        ctx.quests->advanceObjective(ch.advanceQuestId, ch.advanceObjectiveId, 1);
    }

    // Advance conversation node (empty string closes dialogue cleanly)
    if (!ch.nextNodeId.empty() && m_nodes.find(ch.nextNodeId) != m_nodes.end()) {
        m_currentNodeId = ch.nextNodeId;
    } else {
        m_currentNodeId.clear();
    }
    return true;
}

DialogueTree DialogueTree::CreateDemoNpcDialogue() {
    DialogueTree tree;

    DialogueNode greet{};
    greet.id      = "npc_greet";
    greet.speaker = "Quartermaster";
    greet.text    = "Traveler, our outpost needs supplies. How will you assist?";
    greet.choices = {
        { "Accept Supply Quest (+2 Herbs)",  "npc_accept",  "", "", 0, "Faction.Helper", "herb", 2, "q_supply_run", "", "" },
        { "Hand over Ancient Relic (Item)",  "npc_relic",   "", "relic_key", 1, "Faction.Trusted", "gold_coin", 100, "", "", "" },
        { "Decline politely and leave",      "",            "", "", 0, "", "", 0, "", "", "" }
    };
    tree.addNode(greet);

    DialogueNode accepted{};
    accepted.id      = "npc_accept";
    accepted.speaker = "Quartermaster";
    accepted.text    = "Thank you! Bring back 3 crystals or brew potions for the garrison.";
    accepted.choices = {
        { "On my way!", "", "", "", 0, "", "", 0, "", "", "" }
    };
    tree.addNode(accepted);

    DialogueNode relic{};
    relic.id      = "npc_relic";
    relic.speaker = "Quartermaster";
    relic.text    = "Incredible! Take this gold reward.";
    relic.choices = {
        { "Farewell", "", "", "", 0, "", "", 0, "", "", "" }
    };
    tree.addNode(relic);

    return tree;
}

// ============================================================================
// 5. RPGManager
// ============================================================================

RPGManager::RPGManager() {
    setupDemoContent();
}

InventorySystem& RPGManager::getOrCreateInventory(uint64_t actorUuid) {
    auto it = m_inventories.find(actorUuid);
    if (it == m_inventories.end()) {
        auto& inv = m_inventories[actorUuid];
        inv.registerDefaultItems();
        return inv;
    }
    return it->second;
}

InventorySystem* RPGManager::findInventory(uint64_t actorUuid) {
    auto it = m_inventories.find(actorUuid);
    return (it != m_inventories.end()) ? &it->second : nullptr;
}

void RPGManager::setupDemoContent() {
    m_defaultLoot = WeightedLootTable::CreateDemoChestTable();
    m_dialogue    = DialogueTree::CreateDemoNpcDialogue();

    m_quests.clear();
    QuestDefinition q1{};
    q1.id          = "q_supply_run";
    q1.title       = "Outpost Supply Run";
    q1.description = "Gather arcane crystals for the outpost.";
    q1.objectives  = { { "collect_crystals", "Collect Crystals", 0, 3, false } };
    q1.rewardItemId = "iron_sword";
    q1.rewardQuantity = 1;
    q1.rewardGold = 150;
    m_quests.registerQuest(q1);

    QuestDefinition q2{};
    q2.id          = "q_fortify_gate";
    q2.title       = "Fortify the North Gate";
    q2.description = "Follow-up quest unlocked automatically when Outpost Supply Run completes.";
    q2.prerequisiteQuestIds = { "q_supply_run" };
    q2.objectives  = { { "inspect_gate", "Inspect North Gate", 0, 1, false } };
    q2.autoActivateWhenUnlocked = true;
    m_quests.registerQuest(q2);
}

void RPGManager::clearAll() {
    m_inventories.clear();
    m_quests.clear();
    m_dialogue.clear();
    m_defaultLoot.clear();
}

} // namespace Cogent::Gameplay
