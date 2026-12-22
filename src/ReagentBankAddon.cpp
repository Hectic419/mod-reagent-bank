/*
 * mod-reagent-bank: the addon's side of it, over addon messages.
 *
 * A message is a prefix, a tab, and then a letter and its values, split by
 * ":". The client whispers "RTRBC" messages to itself and the server answers
 * with "RTRB" ones; none of them is passed on. The prefixes differ because a
 * server without this module sends the client its own whisper back. Lists are
 * "item:amount:category,item:amount:category".
 *
 * From the client:
 *   H:version               hello: answers with H, X, B, L... and E
 *   N:guid                  a bank was opened (the banker's GUID, hex)
 *   A                       deposit all
 *   D:bag:slot:count:item   deposit from a slot, numbered as the client does
 *   W:item:count            withdraw
 *   R:item:count,...        withdraw several (what a recipe is missing)
 *
 * From the server:
 *   H:version
 *   X:item,item...          items accepted besides Trade Goods and gems
 *   B / L:list / E          everything stored: begin, some of it, end
 *   S:list                  amounts that changed (0: gone)
 *   O                       a Reagent Banker was spoken to: open the window
 *   D:kinds:total           deposit all is done
 *   M:code                  FAR, REFUSED, NOTHING, CLOSED
 */

#include "ReagentBank.h"
#include "Chat.h"
#include "Creature.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "StringConvert.h"
#include "Tokenize.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace
{
    constexpr std::string_view FROM_CLIENT = "RTRBC\t";
    constexpr std::string_view FROM_SERVER = "RTRB\t";
    constexpr uint32 PROTOCOL = 1;
    constexpr std::size_t MAX_LENGTH = 240;     // of a message, the prefix aside
    constexpr std::size_t MAX_RECIPE_REAGENTS = 8;

    void Send(Player* player, std::string const& text)
    {
        WorldPacket data;
        ChatHandler::BuildChatPacket(data, CHAT_MSG_WHISPER, LANG_ADDON, player, player, std::string(FROM_SERVER) + text);
        player->SendDirectMessage(&data);
    }

    // The parts joined by commas, in as many messages as they need.
    void SendList(Player* player, std::string const& command, std::vector<std::string> const& parts)
    {
        std::string text;
        for (std::string const& part : parts)
        {
            if (!text.empty() && text.size() + 1 + part.size() > MAX_LENGTH)
            {
                Send(player, text);
                text.clear();
            }
            text += text.empty() ? command + ":" : ",";
            text += part;
        }
        if (!text.empty())
            Send(player, text);
    }

    std::string Describe(ReagentStorage const& storage, uint32 entry)
    {
        auto itr = storage.items.find(entry);
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
        return std::to_string(entry) + ":" + std::to_string(itr != storage.items.end() ? itr->second : 0) + ":"
            + std::to_string(proto ? uint32(sReagentBank->Category(proto)) : 0);
    }

    void SendEverything(Player* player)
    {
        ReagentStorage const& storage = sReagentBank->Get(player);
        Send(player, "H:" + std::to_string(PROTOCOL));

        std::vector<std::string> parts;
        for (uint32 entry : sReagentBank->ExtraItems())
            parts.push_back(std::to_string(entry));
        SendList(player, "X", parts);

        parts.clear();
        for (auto const& [entry, amount] : storage.items)
            if (sObjectMgr->GetItemTemplate(entry))
                parts.push_back(Describe(storage, entry));
        Send(player, "B");
        SendList(player, "L", parts);
        Send(player, "E");
    }

    void SendResult(Player* player, ReagentBankResult result)
    {
        switch (result)
        {
            case ReagentBankResult::Nothing: Send(player, "M:NOTHING"); break;
            case ReagentBankResult::Refused: Send(player, "M:REFUSED"); break;
            case ReagentBankResult::TooFar:  Send(player, "M:FAR");     break;
            default: break;
        }
    }

    // A slot as the client numbers it: bag 0 the backpack, 1-4 the bags, -1
    // the bank, 5-11 its bags; slots from 1.
    Item* ItemAt(Player* player, int32 bag, uint32 slot)
    {
        if (!slot || slot > MAX_BAG_SIZE)
            return nullptr;
        --slot;
        if (bag == 0)
            return slot < INVENTORY_SLOT_ITEM_END - INVENTORY_SLOT_ITEM_START
                ? player->GetItemByPos(INVENTORY_SLOT_BAG_0, uint8(INVENTORY_SLOT_ITEM_START + slot)) : nullptr;
        if (bag >= 1 && bag <= INVENTORY_SLOT_BAG_END - INVENTORY_SLOT_BAG_START)
            return player->GetItemByPos(uint8(INVENTORY_SLOT_BAG_START + bag - 1), uint8(slot));

        if (!sReagentBank->IsAtBank(player))
            return nullptr;
        if (bag == -1)
            return slot < BANK_SLOT_ITEM_END - BANK_SLOT_ITEM_START
                ? player->GetItemByPos(INVENTORY_SLOT_BAG_0, uint8(BANK_SLOT_ITEM_START + slot)) : nullptr;
        if (bag >= 5 && bag < 5 + BANK_SLOT_BAG_END - BANK_SLOT_BAG_START)
            return player->GetItemByPos(uint8(BANK_SLOT_BAG_START + bag - 5), uint8(slot));
        return nullptr;
    }

    void Hello(Player* player)
    {
        if (!sReagentBank->IsEnabled())
            return;             // no answer: the addon stays out of sight
        sReagentBank->Get(player).addon = true;
        SendEverything(player);
    }

    // The client says which banker it opened; whether that is one, and in
    // reach, is checked here and again for every move.
    void BankOpened(Player* player, std::string_view text)
    {
        if (text.substr(0, 2) == "0x" || text.substr(0, 2) == "0X")
            text.remove_prefix(2);
        Optional<uint64> raw = Acore::StringTo<uint64>(text, 16);
        if (!raw)
            return;
        Creature* creature = player->GetNPCIfCanInteractWith(ObjectGuid(*raw), UNIT_NPC_FLAG_BANKER);
        if (creature && sReagentBank->IsBankerAllowed(creature))
            sReagentBank->Get(player).npc = creature->GetGUID();
        else
            Send(player, "M:CLOSED");
    }

    void DepositAll(Player* player)
    {
        std::vector<uint32> changed;
        uint32 total = 0;
        ReagentBankResult result = sReagentBank->DepositAll(player, changed, total);
        ReagentBankAddon::SendChanges(player, changed);
        if (result == ReagentBankResult::Ok)
            Send(player, "D:" + std::to_string(changed.size()) + ":" + std::to_string(total));
        else
            SendResult(player, result);
    }

    void Deposit(Player* player, std::vector<std::string_view> const& values)
    {
        if (values.size() != 5)
            return;
        Optional<int32> bag = Acore::StringTo<int32>(values[1]);
        Optional<uint32> slot = Acore::StringTo<uint32>(values[2]);
        Optional<uint32> count = Acore::StringTo<uint32>(values[3]);
        Optional<uint32> entry = Acore::StringTo<uint32>(values[4]);
        if (!bag || !slot || !count || !entry)
            return;
        Item* item = ItemAt(player, *bag, *slot);
        // Something else in the slot: it was moved in the meantime.
        if (!item || item->GetEntry() != *entry)
            return;
        std::vector<uint32> changed;
        ReagentBankResult result = sReagentBank->Deposit(player, item, *count, changed);
        ReagentBankAddon::SendChanges(player, changed);
        SendResult(player, result);
    }

    void Withdraw(Player* player, std::string_view list)
    {
        ReagentAmounts wanted;
        for (std::string_view part : Acore::Tokenize(list, ',', false))
        {
            std::vector<std::string_view> values = Acore::Tokenize(part, ':', true);
            if (values.size() != 2 || wanted.size() >= MAX_RECIPE_REAGENTS)
                return;
            Optional<uint32> entry = Acore::StringTo<uint32>(values[0]);
            Optional<uint32> count = Acore::StringTo<uint32>(values[1]);
            if (!entry || !count)
                return;
            wanted[*entry] = *count;
        }
        std::vector<uint32> changed;
        ReagentBankResult result = sReagentBank->Withdraw(player, wanted, false, changed);
        ReagentBankAddon::SendChanges(player, changed);
        SendResult(player, result);
    }

    void Handle(Player* player, std::string_view text)
    {
        if (text.empty())
            return;
        std::string_view rest = text.size() > 2 ? text.substr(2) : std::string_view();
        switch (text[0])
        {
            case 'H':
                Hello(player);
                return;
            case 'N':
                if (sReagentBank->IsEnabled())
                    BankOpened(player, rest);
                return;
            case 'A':
            case 'D':
            case 'W':
            case 'R':
                break;
            default:
                return;
        }

        if (!sReagentBank->HasAccess(player))
        {
            SendResult(player, ReagentBankResult::TooFar);
            return;
        }
        if (text[0] == 'A')
            DepositAll(player);
        else if (text[0] == 'D')
            Deposit(player, Acore::Tokenize(text, ':', true));
        else
            Withdraw(player, rest);
    }
}

void ReagentBankAddon::SendOpen(Player* player)
{
    if (sReagentBank->Get(player).addon)
        Send(player, "O");
}

void ReagentBankAddon::SendChanges(Player* player, std::vector<uint32> const& changed)
{
    ReagentStorage const& storage = sReagentBank->Get(player);
    if (!storage.addon)
        return;
    std::vector<std::string> parts;
    for (uint32 entry : changed)
        parts.push_back(Describe(storage, entry));
    SendList(player, "S", parts);
}

class ReagentBankAddonScript : public PlayerScript
{
public:
    ReagentBankAddonScript() : PlayerScript("ReagentBankAddonScript", { PLAYERHOOK_CAN_PLAYER_USE_PRIVATE_CHAT }) { }

    using PlayerScript::OnPlayerCanUseChat;

    bool OnPlayerCanUseChat(Player* player, uint32 /*type*/, uint32 language, std::string& msg, Player* receiver) override
    {
        if (language != LANG_ADDON)
            return true;
        std::string_view text = msg;
        if (text.substr(0, FROM_CLIENT.size()) == FROM_CLIENT)
        {
            if (player == receiver)
                Handle(player, text.substr(FROM_CLIENT.size()));
            return false;
        }
        // A player can't pass for the server.
        return text.substr(0, FROM_SERVER.size()) != FROM_SERVER;
    }
};

void AddSC_reagent_bank_addon()
{
    new ReagentBankAddonScript();
}
