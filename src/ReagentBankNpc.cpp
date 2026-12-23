/*
 * mod-reagent-bank: the Reagent Banker's gossip menu, for players without the
 * addon.
 */

#include "ReagentBank.h"
#include "Chat.h"
#include "Creature.h"
#include "CreatureScript.h"
#include "DBCStores.h"
#include "GossipDef.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptedGossip.h"
#include "WorldSession.h"
#include <algorithm>
#include <sstream>

namespace
{
    constexpr uint32 ITEMS_PER_PAGE = 23;
    constexpr uint32 NPC_TEXT = 4259;           // an existing text

    // A gossip option's sender is what it does and to what, its action the page.
    enum Choice : uint32
    {
        CHOICE_MAIN_MENU   = 1,
        CHOICE_DEPOSIT_ALL = 2,
        CHOICE_CATEGORY    = 3,
        CHOICE_WITHDRAW    = 4
    };
    constexpr uint32 CHOICE_SHIFT = 28;

    constexpr uint32 Sender(Choice choice, uint32 value = 0) { return (uint32(choice) << CHOICE_SHIFT) | value; }

    struct MenuCategory
    {
        uint8 category;
        uint32 iconItem;
        char const* name;
    };

    constexpr MenuCategory CATEGORIES[] =
    {
        { ITEM_SUBCLASS_PARTS,              4359,  "Parts" },
        { ITEM_SUBCLASS_EXPLOSIVES,         4358,  "Explosives" },
        { ITEM_SUBCLASS_DEVICES,            4388,  "Devices" },
        { ITEM_SUBCLASS_JEWELCRAFTING,      1206,  "Jewelcrafting" },
        { ITEM_SUBCLASS_CLOTH,              2589,  "Cloth" },
        { ITEM_SUBCLASS_LEATHER,            2318,  "Leather" },
        { ITEM_SUBCLASS_METAL_STONE,        2772,  "Metal & Stone" },
        { ITEM_SUBCLASS_MEAT,               12208, "Meat" },
        { ITEM_SUBCLASS_HERB,               2453,  "Herb" },
        { ITEM_SUBCLASS_ELEMENTAL,          7068,  "Elemental" },
        { ITEM_SUBCLASS_ENCHANTING,         10940, "Enchanting" },
        { ITEM_SUBCLASS_MATERIAL,           23572, "Nether Material" },
        { ITEM_SUBCLASS_TRADE_GOODS_OTHER,  2604,  "Other Trade Goods" },
        { ITEM_SUBCLASS_ARMOR_ENCHANTMENT,  38682, "Armor Vellum" },
        { ITEM_SUBCLASS_WEAPON_ENCHANTMENT, 39349, "Weapon Vellum" }
    };

    std::string Icon(std::string const& path)
    {
        return "|TInterface/" + path + ":30:30:-18:0|t";
    }

    std::string ItemIcon(uint32 entry)
    {
        if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry))
            if (ItemDisplayInfoEntry const* display = sItemDisplayInfoStore.LookupEntry(proto->DisplayInfoID))
                return Icon(std::string("ICONS/") + display->inventoryIcon);
        return Icon("InventoryItems/WoWUnknownItem01");
    }

    std::string ItemLink(ItemTemplate const* proto, WorldSession* session)
    {
        std::string name = proto->Name1;
        if (ItemLocale const* locale = sObjectMgr->GetItemLocale(proto->ItemId))
            ObjectMgr::GetLocaleString(locale->Name, session->GetSessionDbLocaleIndex(), name);
        std::ostringstream link;
        link << "|c" << std::hex << ItemQualityColors[proto->Quality] << std::dec
             << "|Hitem:" << proto->ItemId << ":0|h[" << name << "]|h|r";
        return link.str();
    }
}

class npc_reagent_banker : public CreatureScript
{
public:
    npc_reagent_banker() : CreatureScript(REAGENT_BANKER_SCRIPT) { }

    bool OnGossipHello(Player* player, Creature* creature) override
    {
        if (!sReagentBank->IsEnabled())
        {
            ChatHandler(player->GetSession()).SendSysMessage("The reagent bank is closed.");
            CloseGossipMenuFor(player);
            return true;
        }
        sReagentBank->Get(player).npc = creature->GetGUID();
        // The addon shows its window instead of the menu that follows. The
        // menu is still sent: with it open, the client knows who the player is
        // talking to and ends it when they walk away.
        ReagentBankAddon::SendOpen(player);
        ShowMainMenu(player, creature);
        return true;
    }

    bool OnGossipSelect(Player* player, Creature* creature, uint32 sender, uint32 page) override
    {
        ClearGossipMenuFor(player);
        if (!sReagentBank->IsEnabled())
        {
            CloseGossipMenuFor(player);
            return true;
        }
        uint32 value = sender & ((1u << CHOICE_SHIFT) - 1);
        switch (sender >> CHOICE_SHIFT)
        {
            case CHOICE_DEPOSIT_ALL:
                DepositAll(player);
                CloseGossipMenuFor(player);
                break;
            case CHOICE_CATEGORY:
                ShowCategory(player, creature, uint8(value), page);
                break;
            case CHOICE_WITHDRAW:
                WithdrawStack(player, creature, value, page);
                break;
            default:
                ShowMainMenu(player, creature);
                break;
        }
        return true;
    }

private:
    static void ShowMainMenu(Player* player, Creature* creature)
    {
        for (MenuCategory const& c : CATEGORIES)
            AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, ItemIcon(c.iconItem) + c.name, Sender(CHOICE_CATEGORY, c.category), 0);
        AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, "Deposit All Reagents", Sender(CHOICE_DEPOSIT_ALL), 0);
        SendGossipMenuFor(player, NPC_TEXT, creature->GetGUID());
    }

    static void DepositAll(Player* player)
    {
        std::vector<uint32> changed;
        uint32 total = 0;
        if (sReagentBank->DepositAll(player, changed, total) == ReagentBankResult::Ok)
            ChatHandler(player->GetSession()).PSendSysMessage("{} reagents deposited.", total);
        else
            ChatHandler(player->GetSession()).SendSysMessage("You have no reagents to deposit.");
        ReagentBankAddon::SendChanges(player, changed);
    }

    static void WithdrawStack(Player* player, Creature* creature, uint32 entry, uint32 page)
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
        if (!proto)
        {
            ShowMainMenu(player, creature);
            return;
        }
        std::vector<uint32> changed;
        sReagentBank->Withdraw(player, { { entry, proto->GetMaxStackSize() } }, true, changed);
        ReagentBankAddon::SendChanges(player, changed);
        ShowCategory(player, creature, sReagentBank->Category(proto), page);
    }

    static void ShowCategory(Player* player, Creature* creature, uint8 category, uint32 page)
    {
        std::vector<std::pair<ItemTemplate const*, uint32>> items;
        for (auto const& [entry, amount] : sReagentBank->Get(player).items)
            if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry))
                if (sReagentBank->Category(proto) == category)
                    items.emplace_back(proto, amount);

        // Withdrawing the last item of a page leaves it empty.
        uint32 lastPage = items.empty() ? 0 : uint32((items.size() - 1) / ITEMS_PER_PAGE);
        page = std::min(page, lastPage);
        for (std::size_t i = page * ITEMS_PER_PAGE; i < items.size() && i < (page + 1) * ITEMS_PER_PAGE; ++i)
        {
            auto const& [proto, amount] = items[i];
            AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG,
                ItemIcon(proto->ItemId) + ItemLink(proto, player->GetSession()) + " (" + std::to_string(amount) + ")",
                Sender(CHOICE_WITHDRAW, proto->ItemId), page);
        }
        if (page > 0)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Previous Page", Sender(CHOICE_CATEGORY, category), page - 1);
        if (page < lastPage)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Next Page", Sender(CHOICE_CATEGORY, category), page + 1);
        AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, Icon("ICONS/Ability_Spy") + "Back...", Sender(CHOICE_MAIN_MENU), 0);
        SendGossipMenuFor(player, NPC_TEXT, creature->GetGUID());
    }
};

void AddSC_reagent_bank_npc()
{
    new npc_reagent_banker();
}
