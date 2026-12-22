# mod-reagent-bank

An [AzerothCore](https://www.azerothcore.org) module: a Reagent Banker who stores crafting reagents without limit. This fork of [ZhengPeiRu21's module](https://github.com/ZhengPeiRu21/mod-reagent-bank) adds a Legion-style window through the [Retail Tweaks](https://github.com/Hectic419/Retail-Tweaks-3.3.5) addon, and saves safely.

## Features

- Unlimited storage per character, sorted into categories
- **With Retail Tweaks:** a window of its own at the Reagent Banker, a second tab on the bank, single deposits, any amount out, and Get Reagents for a recipe
- **Without it:** the gossip menu, as before
- One click to deposit every reagent in your bags

## What goes in

- Every stackable Trade Goods item and gem
- The items in `reagent_bank_item` (world database): 34 materials that recipes use but that are filed under another type. Add rows for your own; `.reload config` picks them up
- Never items with a timer, because a withdrawn item is a new one

Deposit All leaves in your bags:

- What a quest in your log asks for
- Bombs, scopes, target dummies and the like that no recipe uses. They can still be stored by hand, with the addon

## Installing

1. Put the module in `modules/mod-reagent-bank`. Keep that folder name: the loader depends on it.
2. Run CMake again and build. AzerothCore applies the SQL when the worldserver starts.
3. Copy `reagent_bank.conf.dist` to `reagent_bank.conf` if you want to change a setting.
4. Spawn a banker: `.npc add 290011`

**Coming from the original module:** replace its folder with this one. Spawned Reagent Bankers (entry 290011) and stored reagents stay as they are.

## Settings

| Setting | Default | |
|---|---|---|
| `ReagentBank.Enable` | 1 | Off: the bankers only say it's closed. What's stored is kept |
| `ReagentBank.AtBankers` | 1 | Players with the addon can use it at normal bankers too |

## Changes from the original

- Reagents and bags are saved in one transaction, so a server crash can't lose or duplicate items
- Deposits or withdrawals in quick succession can't lose or duplicate items
- Logging out right after a click can't crash the server
- Deleting a character deletes its reagents. Before, a new character could inherit them
- `ReagentBank.Enable` works

Characters deleted before this version may have left rows behind. To see them (characters database):

```sql
SELECT r.* FROM custom_reagent_bank r LEFT JOIN characters c ON c.guid = r.character_id WHERE c.guid IS NULL;
```

## For addon authors

The messages are described at the top of `src/ReagentBankAddon.cpp`.
