/*
 * mod-reagent-bank: what's stored, and every deposit and withdrawal.
 */

#include "ReagentBank.h"
#include "Bag.h"
#include "Config.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"
#include "ScriptMgr.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include <algorithm>

namespace
{
    constexpr uint32 MAX_STORED = 2000000000;   // `amount` is a signed int
    constexpr time_t KEEP_AFTER_LOGOUT = MINUTE;
}

ReagentBank* ReagentBank::instance()
{
    static ReagentBank instance;
    return &instance;
}

void ReagentBank::LoadConfig()
{
    _enabled = sConfigMgr->GetOption<bool>("ReagentBank.Enable", true);
    _atBankers = sConfigMgr->GetOption<bool>("ReagentBank.AtBankers", true);
}

void ReagentBank::LoadItems()
{
    _extra.clear();
    _extraList.clear();
    if (QueryResult result = WorldDatabase.Query("SELECT item_entry, category FROM reagent_bank_item"))
    {
        do
        {
            uint32 entry = (*result)[0].Get<uint32>();
            uint32 category = (*result)[1].Get<uint32>();
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
            if (!proto || proto->GetMaxStackSize() <= 1 || proto->Duration)
            {
                LOG_ERROR("module", "mod-reagent-bank: item {} in `reagent_bank_item` doesn't exist, doesn't stack or has a timer. Ignored.", entry);
                continue;
            }
            if (category < ITEM_SUBCLASS_PARTS || category >= MAX_ITEM_SUBCLASS_TRADE_GOODS)
                category = ITEM_SUBCLASS_TRADE_GOODS_OTHER;
            _extra[entry] = uint8(category);
            _extraList.push_back(entry);
        } while (result->NextRow());
    }

    _recipeReagents.clear();
    for (uint32 id = 0; id < sSpellMgr->GetSpellInfoStoreSize(); ++id)
    {
        SpellInfo const* spell = sSpellMgr->GetSpellInfo(id);
        if (!spell || !spell->HasAttribute(SPELL_ATTR0_IS_TRADESKILL))
            continue;
        for (int32 reagent : spell->Reagent)
            if (reagent > 0)
                _recipeReagents.insert(uint32(reagent));
    }

    LOG_INFO("module", "mod-reagent-bank: {} extra items, {} recipe reagents.", _extraList.size(), _recipeReagents.size());
}

// ---------------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------------
bool ReagentBank::Accepts(ItemTemplate const* proto) const
{
    // A withdrawn item is a new one, so a timer would start again.
    if (!proto || proto->GetMaxStackSize() <= 1 || proto->Duration)
        return false;
    return proto->Class == ITEM_CLASS_TRADE_GOODS || proto->Class == ITEM_CLASS_GEM || _extra.count(proto->ItemId);
}

// Bombs, target dummies, scopes and the like are only stored by hand, unless
// a recipe uses them.
bool ReagentBank::InDepositAll(ItemTemplate const* proto) const
{
    if (!Accepts(proto))
        return false;
    if (proto->Class == ITEM_CLASS_TRADE_GOODS &&
        (proto->SubClass == ITEM_SUBCLASS_EXPLOSIVES || proto->SubClass == ITEM_SUBCLASS_DEVICES))
        return _recipeReagents.count(proto->ItemId) != 0;
    return true;
}

uint8 ReagentBank::Category(ItemTemplate const* proto) const
{
    if (proto->Class == ITEM_CLASS_GEM)
        return ITEM_SUBCLASS_JEWELCRAFTING;
    if (proto->Class == ITEM_CLASS_TRADE_GOODS && proto->SubClass >= ITEM_SUBCLASS_PARTS && proto->SubClass < MAX_ITEM_SUBCLASS_TRADE_GOODS)
        return uint8(proto->SubClass);
    auto itr = _extra.find(proto->ItemId);
    return itr != _extra.end() ? itr->second : uint8(ITEM_SUBCLASS_TRADE_GOODS_OTHER);
}

// ---------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------
ReagentStorage& ReagentBank::Get(Player* player)
{
    uint32 id = player->GetGUID().GetCounter();
    ReagentStorage* storage;
    {
        std::lock_guard<std::mutex> guard(_lock);
        std::unique_ptr<ReagentStorage>& slot = _storages[id];
        // Kept for a while after a logout: until then writes may still be
        // queued. Read again later, in case the table was edited by hand.
        if (slot && slot->loggedOut && GameTime::GetGameTime().count() - slot->loggedOut > KEEP_AFTER_LOGOUT)
            slot.reset();
        if (slot)
        {
            slot->loggedOut = 0;
            return *slot;
        }
        slot = std::make_unique<ReagentStorage>();
        storage = slot.get();
    }

    if (QueryResult result = CharacterDatabase.Query("SELECT item_entry, amount FROM custom_reagent_bank WHERE character_id = {}", id))
    {
        do
        {
            int32 amount = (*result)[1].Get<int32>();
            if (amount > 0)
                storage->items[uint32((*result)[0].Get<int32>())] = uint32(amount);
        } while (result->NextRow());
    }
    return *storage;
}

void ReagentBank::OnLogout(Player* player)
{
    std::lock_guard<std::mutex> guard(_lock);
    auto itr = _storages.find(player->GetGUID().GetCounter());
    if (itr == _storages.end())
        return;
    itr->second->loggedOut = GameTime::GetGameTime().count();
    itr->second->addon = false;
    itr->second->npc.Clear();
}

void ReagentBank::Forget(uint32 characterId)
{
    std::lock_guard<std::mutex> guard(_lock);
    _storages.erase(characterId);
}

// ---------------------------------------------------------------------------
// Access
// ---------------------------------------------------------------------------
bool ReagentBank::IsReagentBanker(Creature const* creature)
{
    return creature->GetEntry() == REAGENT_BANKER_ENTRY || creature->GetScriptName() == REAGENT_BANKER_SCRIPT;
}

bool ReagentBank::IsBankerAllowed(Creature const* creature) const
{
    return _atBankers && creature->HasNpcFlag(UNIT_NPC_FLAG_BANKER);
}

bool ReagentBank::HasAccess(Player* player)
{
    if (!_enabled)
        return false;
    if (Creature* creature = player->GetNPCIfCanInteractWith(Get(player).npc, UNIT_NPC_FLAG_NONE))
        if (IsReagentBanker(creature) || IsBankerAllowed(creature))
            return true;
    // Next to one without having spoken to it (Get Reagents in the
    // profession window).
    Creature* nearest = player->FindNearestCreature(REAGENT_BANKER_ENTRY, INTERACTION_DISTANCE);
    return nearest && player->GetNPCIfCanInteractWith(nearest->GetGUID(), UNIT_NPC_FLAG_NONE);
}

bool ReagentBank::IsAtBank(Player* player)
{
    return player->GetNPCIfCanInteractWith(Get(player).npc, UNIT_NPC_FLAG_BANKER) != nullptr;
}

// ---------------------------------------------------------------------------
// Moving items
// ---------------------------------------------------------------------------
// The stored amounts and the bags in one transaction: after a crash either
// both have changed or neither. Relative amounts, so a wrong amount in memory
// could never overwrite a right one.
void ReagentBank::Save(Player* player, std::vector<Change> const& changes)
{
    if (changes.empty())
        return;
    uint32 id = player->GetGUID().GetCounter();
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    for (Change const& change : changes)
    {
        if (change.amount > 0)
            trans->Append("INSERT INTO custom_reagent_bank (character_id, item_entry, item_subclass, amount) VALUES ({}, {}, {}, {}) "
                "ON DUPLICATE KEY UPDATE amount = amount + {}, item_subclass = {}",
                id, change.item, uint32(change.category), change.amount, change.amount, uint32(change.category));
        else
        {
            trans->Append("UPDATE custom_reagent_bank SET amount = amount - {} WHERE character_id = {} AND item_entry = {}",
                -change.amount, id, change.item);
            trans->Append("DELETE FROM custom_reagent_bank WHERE character_id = {} AND item_entry = {} AND amount <= 0",
                id, change.item);
        }
    }
    player->SaveInventoryAndGoldToDB(trans);
    CharacterDatabase.CommitTransaction(trans);
}

// Not while it's in a trade window, or a clam that's being opened.
bool ReagentBank::CanTake(Item const* item)
{
    return !item->IsInTrade() && !item->IsWrapped() && !item->m_lootGenerated;
}

uint32 ReagentBank::Store(Player* player, ReagentStorage& storage, Item* item, uint32 count, std::vector<Change>& changes)
{
    uint32 entry = item->GetEntry();
    uint32 stored = 0;
    if (auto itr = storage.items.find(entry); itr != storage.items.end())
        stored = itr->second;
    count = std::min({ count, item->GetCount(), MAX_STORED - std::min(stored, MAX_STORED) });
    if (!count)
        return 0;

    uint8 category = Category(item->GetTemplate());
    uint32 left = count;
    player->DestroyItemCount(item, left, true);     // `item` may be gone after this
    count -= left;
    if (!count)
        return 0;

    storage.items[entry] = stored + count;
    auto same = std::find_if(changes.begin(), changes.end(), [entry](Change const& c) { return c.item == entry; });
    if (same != changes.end())
        same->amount += count;
    else
        changes.push_back({ entry, category, int64(count) });
    return count;
}

ReagentBankResult ReagentBank::Deposit(Player* player, Item* item, uint32 count, std::vector<uint32>& changed)
{
    if (!Accepts(item->GetTemplate()) || !CanTake(item))
        return ReagentBankResult::Refused;
    std::vector<Change> changes;
    if (!Store(player, Get(player), item, count, changes))
        return ReagentBankResult::Refused;
    Save(player, changes);
    changed.push_back(changes.front().item);
    return ReagentBankResult::Ok;
}

ReagentBankResult ReagentBank::DepositAll(Player* player, std::vector<uint32>& changed, uint32& total)
{
    total = 0;

    // What the quests in the log ask for stays in the bags.
    std::unordered_map<uint32, uint32> keep;
    for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(player->GetQuestSlotQuestId(slot));
        if (!quest)
            continue;
        for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            if (quest->RequiredItemId[i])
                keep[quest->RequiredItemId[i]] += quest->RequiredItemCount[i];
    }

    std::vector<Item*> items;
    auto Add = [&](Item* item)
    {
        if (item && InDepositAll(item->GetTemplate()) && CanTake(item))
            items.push_back(item);
    };
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
        Add(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
    for (uint8 bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
        if (Bag* bag = player->GetBagByPos(bagSlot))
            for (uint32 slot = 0; slot < bag->GetBagSize(); ++slot)
                Add(bag->GetItemByPos(uint8(slot)));

    ReagentStorage& storage = Get(player);
    std::vector<Change> changes;
    for (Item* item : items)
    {
        uint32 count = item->GetCount();
        if (auto itr = keep.find(item->GetEntry()); itr != keep.end())
        {
            uint32 kept = std::min(itr->second, count);
            itr->second -= kept;
            count -= kept;
        }
        if (count)
            total += Store(player, storage, item, count, changes);
    }
    if (changes.empty())
        return ReagentBankResult::Nothing;

    Save(player, changes);
    for (Change const& change : changes)
        changed.push_back(change.item);
    return ReagentBankResult::Ok;
}

ReagentBankResult ReagentBank::Withdraw(Player* player, ReagentAmounts const& wanted, bool announce, std::vector<uint32>& changed)
{
    ReagentStorage& storage = Get(player);
    std::vector<Change> changes;
    ReagentBankResult outcome = ReagentBankResult::Nothing;
    for (auto const& [entry, asked] : wanted)
    {
        auto itr = storage.items.find(entry);
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
        if (itr == storage.items.end() || !proto || !asked)
            continue;

        uint32 count = std::min(asked, itr->second);
        uint32 noRoom = 0;
        ItemPosCountVec dest;
        InventoryResult result = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, entry, count, &noRoom);
        if (result != EQUIP_ERR_OK)
        {
            count -= std::min(noRoom, count);
            player->SendEquipError(result, nullptr, nullptr, entry);
            outcome = ReagentBankResult::NoRoom;
        }
        if (!count || dest.empty())
            continue;

        Item* item = player->StoreNewItem(dest, entry, true);
        if (!item)
            continue;
        if (announce)
            player->SendNewItem(item, count, true, false);

        itr->second -= count;
        if (!itr->second)
            storage.items.erase(itr);
        changes.push_back({ entry, Category(proto), -int64(count) });
    }

    Save(player, changes);
    for (Change const& change : changes)
        changed.push_back(change.item);
    if (outcome == ReagentBankResult::Nothing && !changes.empty())
        outcome = ReagentBankResult::Ok;
    return outcome;
}

// ---------------------------------------------------------------------------
// Scripts
// ---------------------------------------------------------------------------
class ReagentBankWorldScript : public WorldScript
{
public:
    ReagentBankWorldScript() : WorldScript("ReagentBankWorldScript", { WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_STARTUP }) { }

    void OnAfterConfigLoad(bool reload) override
    {
        sReagentBank->LoadConfig();
        if (reload)
            sReagentBank->LoadItems();
    }

    void OnStartup() override
    {
        sReagentBank->LoadItems();
    }
};

class ReagentBankCharacterScript : public PlayerScript
{
public:
    ReagentBankCharacterScript() : PlayerScript("ReagentBankCharacterScript", { PLAYERHOOK_ON_LOGOUT, PLAYERHOOK_ON_DELETE_FROM_DB }) { }

    void OnPlayerLogout(Player* player) override
    {
        sReagentBank->OnLogout(player);
    }

    // Without this, a new character that gets the number of a deleted one
    // would find its reagents.
    void OnPlayerDeleteFromDB(CharacterDatabaseTransaction trans, uint32 guid) override
    {
        trans->Append("DELETE FROM custom_reagent_bank WHERE character_id = {}", guid);
        sReagentBank->Forget(guid);
    }
};

void AddSC_reagent_bank_npc();
void AddSC_reagent_bank_addon();

void AddSC_mod_reagent_bank()
{
    new ReagentBankWorldScript();
    new ReagentBankCharacterScript();
    AddSC_reagent_bank_npc();
    AddSC_reagent_bank_addon();
}
