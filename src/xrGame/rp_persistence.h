#pragma once

#include "xrCore/xr_ini.h"
#include "xrCommon/xr_string.h"
#include "xrCommon/xr_vector.h"
#include "xrCommon/xr_map.h"

struct RpPlayerProfile
{
    xr_string uid;
    xr_string callsign;
    xr_string faction;
    s32 money = 500;
    bool is_admin = false;
    bool starter_given = false;
    float health = 1.0f;
    bool has_pos = false;
    Fvector pos{};
    xr_string level_name;
};

struct RpItemEntry
{
    xr_string section;
    u32 count = 1;
};

struct RpFactionConfig
{
    xr_string id;
    xr_string display_name;
    xr_string short_tag;
    xr_string chat_color;
    xr_string start_outfit;
    xr_string start_weapon;
    xr_string start_ammo_section;
    u32 start_ammo_count = 0;
    bool has_spawn_pos = false;
    Fvector spawn_pos{};
    xr_vector<RpItemEntry> start_items;
};

struct RpTraderItem
{
    xr_string section;
    s32 buy_price = 0;
    s32 sell_price = 0;
};

struct RpLocationConfig
{
    xr_string level_name;
    xr_string display_name;
    bool has_spawn_pos = false;
    Fvector spawn_pos{};
    bool has_safe_zone_pos = false;
    Fvector safe_zone_pos{};
    float safe_zone_radius_m = 45.0f;
    bool has_trader_pos = false;
    Fvector trader_pos{};
    xr_map<xr_string, Fvector> faction_spawns;
};

struct RpServerConfig
{
    xr_string server_name = "OpenXRay RP [Dev]";
    xr_string db_file = "rp_players.ltx";
    xr_string default_faction = "loner";
    s32 start_money = 500;
    u32 autosave_interval_s = 60;
    float ic_chat_radius_m = 20.0f;
    float me_do_radius_m = 25.0f;
    bool ooc_enabled = true;
    bool radio_enabled = true;
    float death_drop_money_pct = 0.25f;
    u32 respawn_delay_s = 5;
    bool has_spawn_pos = false;
    Fvector spawn_pos{};
    bool safe_zone_enabled = true;
    bool has_safe_zone_pos = false;
    Fvector safe_zone_pos{};
    float safe_zone_radius_m = 45.0f;
    bool require_trader_proximity = false;
    float trader_radius_m = 35.0f;
    xr_vector<xr_string> admin_uids;

    bool IsAdminUid(pcstr uid) const;
};

enum class RpCommandKind : u8
{
    LocalChat = 0,
    Me,
    Do,
    OOC,
    Radio,
    FactionRadio,
    Pos,
    Who,
    Faction,
    Shop,
    Roll,
    Try,
    Help,
    Stats,
    Pay,
    Buy,
    Sell,
    AdminTeleport,
    AdminGoto,
    AdminBring,
    AdminGive,
    AdminKit,
    AdminTravel,
    AdminSetMoney,
    AdminSetFaction,
    AdminHeal,
    AdminSave,
    Unknown
};

enum class RpNetAction : u8
{
    SetFaction = 1,
    BuyItem,
    SellItem,
    PayPlayer,
    Roll,
    TryAction,
    RequestSync,
    AdminTravel,
    AdminWeather,
    AdminGoto,
    AdminBring,
    AdminHeal,
    AdminGive,
    AdminSave,
};

struct RpParsedCommand
{
    RpCommandKind kind = RpCommandKind::LocalChat;
    xr_string verb;
    xr_string args;
};

class IRPStorage
{
public:
    virtual ~IRPStorage() = default;
    virtual bool Load(pcstr path) = 0;
    virtual bool Save() = 0;
    virtual bool TryGetProfile(pcstr uid, RpPlayerProfile& out) const = 0;
    virtual void UpsertProfile(const RpPlayerProfile& profile) = 0;
};

// Zero-dependency persistent storage backed by CInifile ($app_data_root$\rp_players.ltx).
// Designed behind IRPStorage so SQLite can be dropped in later without touching game_sv_Roleplay.
class CRpIniStorage final : public IRPStorage
{
    string_path m_path{};
    xr_map<xr_string, RpPlayerProfile> m_profiles;
    bool m_dirty = false;

public:
    bool Load(pcstr path) override;
    bool Save() override;
    bool TryGetProfile(pcstr uid, RpPlayerProfile& out) const override;
    void UpsertProfile(const RpPlayerProfile& profile) override;
};

xr_string RpSanitizeKey(pcstr raw);
RpParsedCommand RpParseChatCommand(pcstr rawText);
RpServerConfig RpLoadServerConfig();
xr_map<xr_string, RpFactionConfig> RpLoadFactionsConfig();
xr_map<xr_string, RpTraderItem> RpLoadEconomyConfig();
xr_map<xr_string, RpLocationConfig> RpLoadLocationsConfig();
xr_map<xr_string, xr_string> RpLoadMessagesConfig();
xr_map<xr_string, xr_string> RpLoadUiStringsConfig();
bool RpGetDefaultSpawnForLevel(pcstr levelName, Fvector& outSpawnPos, Fvector& outSafePos, float& outSafeRadius);
