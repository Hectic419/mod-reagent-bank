/*
 * mod-reagent-bank: unlimited storage for crafting reagents.
 *
 * ReagentBank.cpp       what's stored, and every deposit and withdrawal
 * ReagentBankNpc.cpp    the Reagent Banker's gossip menu
 * ReagentBankAddon.cpp  the same for an addon window (Retail Tweaks), over
 *                       addon messages
 */

#ifndef AZEROTHCORE_REAGENTBANK_H
#define AZEROTHCORE_REAGENTBANK_H

#include "DatabaseEnvFwd.h"
#include "Define.h"
#include "ObjectGuid.h"
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Creature;
class Item;
class Player;
struct ItemTemplate;

// The creature the module ships. Copies of it with another entry work too, as
// long as they have the same ScriptName.
constexpr uint32 REAGENT_BANKER_ENTRY = 290011;
constexpr char const* REAGENT_BANKER_SCRIPT = "npc_reagent_banker";

enum class ReagentBankResult : uint8
{
    Ok,
    Nothing,        // nothing to deposit, or none of it stored
    Refused,        // this item can't be stored
    TooFar,         // no Reagent Banker or banker in reach
    NoRoom          // the bags are full (the game's own message was sent)
};

using ReagentAmounts = std::map<uint32 /*item*/, uint32 /*amount*/>;

// One character's reagent bank. Loaded when first needed and then the truth:
// the database is only written to, so nothing is ever worked out from a row
// that a queued write is about to change.
struct ReagentStorage
{
    ReagentAmounts items;
    ObjectGuid npc;         // the Reagent Banker or banker last spoken to
    bool addon = false;     // the client has said hello since login
    time_t loggedOut = 0;   // when; 0 while online
};

class ReagentBank
{
public:
    static ReagentBank* instance();

    void LoadConfig();
    void LoadItems();       // the extra items, and what recipes use

    bool IsEnabled() const { return _enabled; }

    // Which items. A category is a Trade Goods subclass, as in the gossip menu.
    bool Accepts(ItemTemplate const* proto) const;
    bool InDepositAll(ItemTemplate const* proto) const;
    uint8 Category(ItemTemplate const* proto) const;
    std::vector<uint32> const& ExtraItems() const { return _extraList; }

    ReagentStorage& Get(Player* player);
    void OnLogout(Player* player);
    void Forget(uint32 characterId);

    // In reach of a Reagent Banker, or of a banker if those are allowed too.
    bool HasAccess(Player* player);
    bool IsAtBank(Player* player);
    static bool IsReagentBanker(Creature const* creature);
    bool IsBankerAllowed(Creature const* creature) const;

    // These move the items and save both sides in one transaction. `changed`
    // gets the items whose stored amount is different now.
    ReagentBankResult DepositAll(Player* player, std::vector<uint32>& changed, uint32& total);
    ReagentBankResult Deposit(Player* player, Item* item, uint32 count, std::vector<uint32>& changed);
    // Gives as much of `count` as is stored and fits. `announce`: "You receive item".
    ReagentBankResult Withdraw(Player* player, ReagentAmounts const& wanted, bool announce, std::vector<uint32>& changed);

private:
    struct Change
    {
        uint32 item;
        uint8 category;
        int64 amount;
    };

    static bool CanTake(Item const* item);
    uint32 Store(Player* player, ReagentStorage& storage, Item* item, uint32 count, std::vector<Change>& changes);
    static void Save(Player* player, std::vector<Change> const& changes);

    bool _enabled = true;
    bool _atBankers = true;
    std::unordered_map<uint32, uint8> _extra;       // item -> category
    std::vector<uint32> _extraList;
    std::unordered_set<uint32> _recipeReagents;

    // Gossip can be handled on map threads. One character's storage is only
    // used by its own session, so only the list needs the lock.
    std::mutex _lock;
    std::unordered_map<uint32, std::unique_ptr<ReagentStorage>> _storages;
};

#define sReagentBank ReagentBank::instance()

// ReagentBankAddon.cpp. These do nothing for a player without the addon.
namespace ReagentBankAddon
{
    void SendOpen(Player* player);
    void SendChanges(Player* player, std::vector<uint32> const& changed);
}

#endif // AZEROTHCORE_REAGENTBANK_H
