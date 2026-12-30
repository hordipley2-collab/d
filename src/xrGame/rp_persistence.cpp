#include "StdAfx.h"
#include "rp_persistence.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
bool TryParseVec3(pcstr raw, Fvector& out)
{
    if (!raw || !*raw)
        return false;
    float x = 0.f, y = 0.f, z = 0.f;
    if (std::sscanf(raw, "%f , %f , %f", &x, &y, &z) == 3 ||
        std::sscanf(raw, "%f %f %f", &x, &y, &z) == 3)
    {
        out.set(x, y, z);
        return true;
    }
    return false;
}

xr_string SafeReadStr(CInifile& ini, pcstr sect, pcstr key, pcstr fallback)
{
    if (!ini.line_exist(sect, key))
        return fallback ? fallback : "";
    pcstr val = ini.r_string(sect, key);
    if (!val)
        return fallback ? fallback : "";
    return val;
}

xr_string TrimCopy(const char* s)
{
    if (!s)
        return {};
    while (*s && std::isspace(static_cast<unsigned char>(*s)))
        ++s;
    const size_t len = xr_strlen(s);
    size_t end = len;
    while (end > 0 && std::isspace(static_cast<unsigned char>(s[end - 1])))
        --end;
    return xr_string(s, end);
}

xr_string ToLowerAscii(const xr_string& in)
{
    xr_string out = in;
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

xr_vector<xr_string> SplitComma(pcstr raw)
{
    xr_vector<xr_string> out;
    if (!raw || !*raw)
        return out;
    const char* p = raw;
    while (*p)
    {
        const char* comma = std::strchr(p, ',');
        const xr_string token = comma ? TrimCopy(xr_string(p, static_cast<size_t>(comma - p)).c_str()) : TrimCopy(p);
        if (!token.empty())
            out.push_back(token);
        if (!comma)
            break;
        p = comma + 1;
    }
    return out;
}

bool TryResolveConfigPath(pcstr relPath, string_path& outPath)
{
    outPath[0] = 0;
    if (!FS.exist("$game_config$", relPath))
        return false;
    FS.update_path(outPath, "$game_config$", relPath);
    return outPath[0] != 0;
}

void RegisterDefaultFactions(xr_map<xr_string, RpFactionConfig>& factions)
{
    auto add = [&](pcstr id, pcstr name, pcstr tag, pcstr color, pcstr outfit, pcstr weapon, pcstr ammo, u32 ammoCount)
    {
        RpFactionConfig fc;
        fc.id = id;
        fc.display_name = name;
        fc.short_tag = tag;
        fc.chat_color = color;
        fc.start_outfit = outfit;
        fc.start_weapon = weapon;
        fc.start_ammo_section = ammo;
        fc.start_ammo_count = ammoCount;
        fc.start_items.push_back({"medkit", 2});
        fc.start_items.push_back({"bandage", 3});
        fc.start_items.push_back({"wpn_knife", 1});
        fc.start_items.push_back({"device_torch", 1});
        fc.start_items.push_back({"bolt", 1});
        factions[fc.id] = fc;
    };

    add("loner", "Loner", "[LN]", "255,220,220,180", "stalker_outfit", "wpn_pm", "ammo_9x18_fmj", 48);
    add("bandit", "Bandit", "[BN]", "255,190,145,95", "novice_outfit", "wpn_pm", "ammo_9x18_fmj", 48);
    add("duty", "Duty", "[DT]", "255,230,90,90", "dolg_outfit", "wpn_ak74u", "ammo_5.45x39_fmj", 60);
    add("freedom", "Freedom", "[FR]", "255,110,215,120", "svoboda_light_outfit", "wpn_ak74u", "ammo_5.45x39_fmj", 60);
    add("ecolog", "Ecologist", "[EC]", "255,100,205,245", "scientific_outfit", "wpn_pb", "ammo_9x18_fmj", 32);
    add("military", "Military", "[ML]", "255,160,195,130", "specops_outfit", "wpn_ak74", "ammo_5.45x39_fmj", 60);
    add("mercenary", "Mercenary", "[MC]", "255,120,155,230", "stalker_outfit", "wpn_mp5", "ammo_9x19_fmj", 60);
    add("clearsky", "Clear Sky", "[CS]", "255,110,215,225", "cs_light_outfit", "wpn_ak74u", "ammo_5.45x39_fmj", 60);
}
} // namespace

bool RpServerConfig::IsAdminUid(pcstr uid) const
{
    if (!uid || !*uid)
        return false;
    const xr_string key = RpSanitizeKey(uid);
    for (const auto& entry : admin_uids)
    {
        if (RpSanitizeKey(entry.c_str()) == key)
            return true;
    }
    return false;
}

xr_string RpSanitizeKey(pcstr raw)
{
    xr_string out;
    if (!raw)
        return "unknown";
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(raw); *p; ++p)
    {
        if (std::isalnum(*p) || *p == '_' || *p == '-')
            out.push_back(static_cast<char>(std::tolower(*p)));
        else
            out.push_back('_');
    }
    return out.empty() ? xr_string("unknown") : out;
}

RpParsedCommand RpParseChatCommand(pcstr rawText)
{
    RpParsedCommand parsed;
    const xr_string trimmed = TrimCopy(rawText);
    if (trimmed.empty() || trimmed[0] != '/')
    {
        parsed.kind = RpCommandKind::LocalChat;
        parsed.args = trimmed;
        return parsed;
    }

    size_t sp = trimmed.find_first_of(" \t");
    const xr_string verb = ToLowerAscii(sp == xr_string::npos ? trimmed.substr(1) : trimmed.substr(1, sp - 1));
    parsed.verb = verb;
    parsed.args = sp == xr_string::npos ? xr_string() : TrimCopy(trimmed.c_str() + sp + 1);

    if (verb == "me") parsed.kind = RpCommandKind::Me;
    else if (verb == "do") parsed.kind = RpCommandKind::Do;
    else if (verb == "ooc") parsed.kind = RpCommandKind::OOC;
    else if (verb == "r" || verb == "radio") parsed.kind = RpCommandKind::Radio;
    else if (verb == "fr") parsed.kind = RpCommandKind::FactionRadio;
    else if (verb == "pos") parsed.kind = RpCommandKind::Pos;
    else if (verb == "who" || verb == "players") parsed.kind = RpCommandKind::Who;
    else if (verb == "faction" || verb == "join") parsed.kind = RpCommandKind::Faction;
    else if (verb == "shop" || verb == "catalog" || verb == "price") parsed.kind = RpCommandKind::Shop;
    else if (verb == "roll") parsed.kind = RpCommandKind::Roll;
    else if (verb == "try") parsed.kind = RpCommandKind::Try;
    else if (verb == "help") parsed.kind = RpCommandKind::Help;
    else if (verb == "stats" || verb == "profile") parsed.kind = RpCommandKind::Stats;
    else if (verb == "pay") parsed.kind = RpCommandKind::Pay;
    else if (verb == "buy") parsed.kind = RpCommandKind::Buy;
    else if (verb == "sell") parsed.kind = RpCommandKind::Sell;
    else if (verb == "tp") parsed.kind = RpCommandKind::AdminTeleport;
    else if (verb == "goto") parsed.kind = RpCommandKind::AdminGoto;
    else if (verb == "bring") parsed.kind = RpCommandKind::AdminBring;
    else if (verb == "give") parsed.kind = RpCommandKind::AdminGive;
    else if (verb == "kit") parsed.kind = RpCommandKind::AdminKit;
    else if (verb == "travel" || verb == "map") parsed.kind = RpCommandKind::AdminTravel;
    else if (verb == "setmoney") parsed.kind = RpCommandKind::AdminSetMoney;
    else if (verb == "setfaction") parsed.kind = RpCommandKind::AdminSetFaction;
    else if (verb == "heal") parsed.kind = RpCommandKind::AdminHeal;
    else if (verb == "save") parsed.kind = RpCommandKind::AdminSave;
    else parsed.kind = RpCommandKind::Unknown;

    return parsed;
}

bool CRpIniStorage::Load(pcstr path)
{
    xr_strcpy(m_path, sizeof(m_path), path ? path : "");
    m_profiles.clear();
    m_dirty = false;

    if (!m_path[0] || !FS.exist(m_path))
        return true; // Fresh DB is valid.

    CInifile ini(m_path, TRUE, TRUE, FALSE);
    for (const auto* sect : ini.sections())
    {
        if (!sect || !sect->Name.c_str())
            continue;
        RpPlayerProfile p;
        p.uid = sect->Name.c_str();
        p.callsign = SafeReadStr(ini, sect->Name.c_str(), "callsign", p.uid.c_str());
        if (p.callsign.empty())
            p.callsign = p.uid;
        p.faction = SafeReadStr(ini, sect->Name.c_str(), "faction", "loner");
        if (p.faction.empty())
            p.faction = "loner";
        p.money = READ_IF_EXISTS(&ini, r_s32, sect->Name.c_str(), "money", 500);
        p.is_admin = !!READ_IF_EXISTS(&ini, r_bool, sect->Name.c_str(), "is_admin", false);
        p.starter_given = !!READ_IF_EXISTS(&ini, r_bool, sect->Name.c_str(), "starter_given", false);
        p.health = READ_IF_EXISTS(&ini, r_float, sect->Name.c_str(), "health", 1.0f);
        p.has_pos = !!READ_IF_EXISTS(&ini, r_bool, sect->Name.c_str(), "has_pos", false);
        p.pos.x = READ_IF_EXISTS(&ini, r_float, sect->Name.c_str(), "pos_x", 0.f);
        p.pos.y = READ_IF_EXISTS(&ini, r_float, sect->Name.c_str(), "pos_y", 0.f);
        p.pos.z = READ_IF_EXISTS(&ini, r_float, sect->Name.c_str(), "pos_z", 0.f);
        p.level_name = SafeReadStr(ini, sect->Name.c_str(), "level_name", "");
        m_profiles[p.uid] = p;
    }
    return true;
}

bool CRpIniStorage::Save()
{
    if (!m_path[0])
        return false;
    if (!m_dirty)
        return true;

    CInifile ini(m_path, FALSE, FALSE, FALSE);
    for (const auto& [uid, p] : m_profiles)
    {
        pcstr sect = uid.c_str();
        ini.w_string(sect, "callsign", p.callsign.c_str());
        ini.w_string(sect, "faction", p.faction.c_str());
        ini.w_s32(sect, "money", p.money);
        ini.w_bool(sect, "is_admin", p.is_admin);
        ini.w_bool(sect, "starter_given", p.starter_given);
        ini.w_float(sect, "health", p.health);
        ini.w_bool(sect, "has_pos", p.has_pos);
        ini.w_float(sect, "pos_x", p.pos.x);
        ini.w_float(sect, "pos_y", p.pos.y);
        ini.w_float(sect, "pos_z", p.pos.z);
        ini.w_string(sect, "level_name", p.level_name.c_str());
    }
    const bool ok = ini.save_as(m_path);
    if (ok)
        m_dirty = false;
    return ok;
}

bool CRpIniStorage::TryGetProfile(pcstr uid, RpPlayerProfile& out) const
{
    const auto it = m_profiles.find(RpSanitizeKey(uid));
    if (it == m_profiles.end())
        return false;
    out = it->second;
    return true;
}

void CRpIniStorage::UpsertProfile(const RpPlayerProfile& profile)
{
    const xr_string key = RpSanitizeKey(profile.uid.c_str());
    RpPlayerProfile copy = profile;
    copy.uid = key;
    m_profiles[key] = copy;
    m_dirty = true;
}

RpServerConfig RpLoadServerConfig()
{
    RpServerConfig cfg;
    string_path path;
    if (!TryResolveConfigPath("rp\\rp_server.ltx", path))
    {
        Msg("~ [RP] configs\\rp\\rp_server.ltx not found, using built-in defaults");
        return cfg;
    }

    CInifile ini(path, TRUE, TRUE, FALSE);
    if (ini.section_exist("rp_server"))
    {
        cfg.server_name = SafeReadStr(ini, "rp_server", "server_name", cfg.server_name.c_str());
        cfg.default_faction = SafeReadStr(ini, "rp_server", "default_faction", cfg.default_faction.c_str());
        cfg.start_money = READ_IF_EXISTS(&ini, r_s32, "rp_server", "start_money", cfg.start_money);
        cfg.autosave_interval_s = static_cast<u32>(
            std::max(10, READ_IF_EXISTS(&ini, r_s32, "rp_server", "autosave_interval_s", static_cast<s32>(cfg.autosave_interval_s))));
        cfg.ic_chat_radius_m = READ_IF_EXISTS(&ini, r_float, "rp_server", "ic_chat_radius_m", cfg.ic_chat_radius_m);
        cfg.me_do_radius_m = READ_IF_EXISTS(&ini, r_float, "rp_server", "me_do_radius_m", cfg.me_do_radius_m);
        cfg.ooc_enabled = !!READ_IF_EXISTS(&ini, r_bool, "rp_server", "ooc_enabled", cfg.ooc_enabled);
        cfg.radio_enabled = !!READ_IF_EXISTS(&ini, r_bool, "rp_server", "radio_enabled", cfg.radio_enabled);
        cfg.death_drop_money_pct = READ_IF_EXISTS(&ini, r_float, "rp_server", "death_drop_money_pct", cfg.death_drop_money_pct);
        cfg.respawn_delay_s = static_cast<u32>(
            std::max(1, READ_IF_EXISTS(&ini, r_s32, "rp_server", "respawn_delay_s", static_cast<s32>(cfg.respawn_delay_s))));
        cfg.safe_zone_enabled = !!READ_IF_EXISTS(&ini, r_bool, "rp_server", "safe_zone_enabled", cfg.safe_zone_enabled);
        cfg.safe_zone_radius_m = READ_IF_EXISTS(&ini, r_float, "rp_server", "safe_zone_radius_m", cfg.safe_zone_radius_m);
        cfg.require_trader_proximity = !!READ_IF_EXISTS(&ini, r_bool, "rp_server", "require_trader_proximity", cfg.require_trader_proximity);
        cfg.trader_radius_m = READ_IF_EXISTS(&ini, r_float, "rp_server", "trader_radius_m", cfg.trader_radius_m);
        if (ini.line_exist("rp_server", "spawn_pos"))
            cfg.has_spawn_pos = TryParseVec3(SafeReadStr(ini, "rp_server", "spawn_pos", "").c_str(), cfg.spawn_pos);
        if (ini.line_exist("rp_server", "safe_zone_pos"))
            cfg.has_safe_zone_pos = TryParseVec3(SafeReadStr(ini, "rp_server", "safe_zone_pos", "").c_str(), cfg.safe_zone_pos);
    }
    if (ini.section_exist("rp_admin") && ini.line_exist("rp_admin", "admin_uids"))
    {
        cfg.admin_uids = SplitComma(SafeReadStr(ini, "rp_admin", "admin_uids", "").c_str());
    }
    return cfg;
}

xr_map<xr_string, RpFactionConfig> RpLoadFactionsConfig()
{
    xr_map<xr_string, RpFactionConfig> factions;
    string_path path;
    if (!TryResolveConfigPath("rp\\rp_factions.ltx", path))
    {
        RegisterDefaultFactions(factions);
        return factions;
    }

    CInifile ini(path, TRUE, TRUE, FALSE);
    if (!ini.section_exist("rp_factions") || !ini.line_exist("rp_factions", "list"))
    {
        RegisterDefaultFactions(factions);
        return factions;
    }

    for (const auto& idRaw : SplitComma(ini.r_string("rp_factions", "list")))
    {
        const xr_string id = ToLowerAscii(idRaw);
        string128 sect;
        xr_sprintf(sect, "faction_%s", id.c_str());
        if (!ini.section_exist(sect))
            continue;

        RpFactionConfig fc;
        fc.id = id;
        fc.display_name = SafeReadStr(ini, sect, "display_name", id.c_str());
        fc.short_tag = SafeReadStr(ini, sect, "short_tag", "[?]");
        if (ini.line_exist(sect, "chat_color"))
        {
            const auto rgb = SplitComma(ini.r_string(sect, "chat_color"));
            if (rgb.size() == 3)
            {
                string64 cbuf;
                xr_sprintf(cbuf, "255,%d,%d,%d",
                    std::clamp(std::atoi(rgb[0].c_str()), 0, 255),
                    std::clamp(std::atoi(rgb[1].c_str()), 0, 255),
                    std::clamp(std::atoi(rgb[2].c_str()), 0, 255));
                fc.chat_color = cbuf;
            }
            else if (rgb.size() == 4)
            {
                fc.chat_color = SafeReadStr(ini, sect, "chat_color", "255,220,220,180");
            }
        }
        if (fc.chat_color.empty())
            fc.chat_color = "255,220,220,180";
        fc.start_outfit = SafeReadStr(ini, sect, "start_outfit", "");
        fc.start_weapon = SafeReadStr(ini, sect, "start_weapon", "");

        if (ini.line_exist(sect, "start_ammo"))
        {
            const auto ammoTokens = SplitComma(ini.r_string(sect, "start_ammo"));
            if (!ammoTokens.empty())
                fc.start_ammo_section = ammoTokens[0];
            if (ammoTokens.size() >= 2)
                fc.start_ammo_count = static_cast<u32>(std::max(0, std::atoi(ammoTokens[1].c_str())));
        }
        if (ini.line_exist(sect, "spawn_pos"))
            fc.has_spawn_pos = TryParseVec3(SafeReadStr(ini, sect, "spawn_pos", "").c_str(), fc.spawn_pos);

        if (ini.line_exist(sect, "start_items"))
        {
            const auto itemTokens = SplitComma(ini.r_string(sect, "start_items"));
            for (size_t i = 0; i + 1 < itemTokens.size(); i += 2)
            {
                const int cnt = std::atoi(itemTokens[i + 1].c_str());
                if (cnt > 0)
                    fc.start_items.push_back({itemTokens[i], static_cast<u32>(cnt)});
            }
        }
        factions[fc.id] = fc;
    }

    if (factions.empty())
        RegisterDefaultFactions(factions);
    return factions;
}

xr_map<xr_string, RpTraderItem> RpLoadEconomyConfig()
{
    xr_map<xr_string, RpTraderItem> items;
    string_path path;
    if (!TryResolveConfigPath("rp\\rp_economy.ltx", path))
    {
        items["bandage"] = {"bandage", 90, 35};
        items["medkit"] = {"medkit", 350, 140};
        items["bread"] = {"bread", 40, 15};
        items["ammo_9x18_fmj"] = {"ammo_9x18_fmj", 150, 60};
        items["ammo_5.45x39_fmj"] = {"ammo_5.45x39_fmj", 320, 130};
        items["wpn_pm"] = {"wpn_pm", 550, 220};
        items["wpn_ak74u"] = {"wpn_ak74u", 2800, 1120};
        return items;
    }

    CInifile ini(path, TRUE, TRUE, FALSE);
    if (!ini.section_exist("trader_general"))
        return items;

    const CInifile::Sect& sect = ini.r_section("trader_general");
    for (const auto& kv : sect.Data)
    {
        if (kv.first == "display_name")
            continue;
        const auto parts = SplitComma(kv.second.c_str());
        if (parts.size() < 2)
            continue;
        RpTraderItem item;
        item.section = kv.first.c_str();
        item.buy_price = std::max(0, std::atoi(parts[0].c_str()));
        item.sell_price = std::max(0, std::atoi(parts[1].c_str()));
        items[item.section] = item;
    }
    return items;
}

xr_map<xr_string, RpLocationConfig> RpLoadLocationsConfig()
{
    xr_map<xr_string, RpLocationConfig> locations;
    string_path path;
    if (!TryResolveConfigPath("rp\\rp_locations.ltx", path))
        return locations;

    CInifile ini(path, TRUE, TRUE, FALSE);
    for (const auto* sect : ini.sections())
    {
        if (!sect || !sect->Name.c_str())
            continue;
        pcstr sectName = sect->Name.c_str();
        RpLocationConfig loc;
        loc.level_name = ToLowerAscii(sectName);
        loc.display_name = SafeReadStr(ini, sectName, "display_name", sectName);
        loc.safe_zone_radius_m = READ_IF_EXISTS(&ini, r_float, sectName, "safe_zone_radius_m", 45.0f);
        if (ini.line_exist(sectName, "spawn_pos"))
            loc.has_spawn_pos = TryParseVec3(SafeReadStr(ini, sectName, "spawn_pos", "").c_str(), loc.spawn_pos);
        if (ini.line_exist(sectName, "safe_zone_pos"))
            loc.has_safe_zone_pos = TryParseVec3(SafeReadStr(ini, sectName, "safe_zone_pos", "").c_str(), loc.safe_zone_pos);
        if (ini.line_exist(sectName, "trader_pos"))
            loc.has_trader_pos = TryParseVec3(SafeReadStr(ini, sectName, "trader_pos", "").c_str(), loc.trader_pos);

        for (const auto& kv : sect->Data)
        {
            pcstr key = kv.first.c_str();
            if (!key || std::strncmp(key, "spawn_", 6) != 0 || std::strcmp(key, "spawn_pos") == 0)
                continue;
            Fvector fpos{};
            if (TryParseVec3(kv.second.c_str(), fpos))
                loc.faction_spawns[ToLowerAscii(key + 6)] = fpos;
        }
        locations[loc.level_name] = loc;
    }
    return locations;
}

static xr_string StripOuterQuotes(pcstr raw)
{
    xr_string s = raw ? raw : "";
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        return s.substr(1, s.size() - 2);
    return s;
}

static xr_map<xr_string, xr_string> LoadStringSection(pcstr relPath, pcstr sectionName)
{
    xr_map<xr_string, xr_string> out;
    string_path path;
    if (!TryResolveConfigPath(relPath, path))
        return out;

    CInifile ini(path, TRUE, TRUE, FALSE);
    if (!ini.section_exist(sectionName))
        return out;

    const CInifile::Sect& sect = ini.r_section(sectionName);
    for (const auto& kv : sect.Data)
    {
        if (kv.first.c_str() && kv.second.c_str())
            out[kv.first.c_str()] = StripOuterQuotes(kv.second.c_str());
    }
    return out;
}

xr_map<xr_string, xr_string> RpLoadMessagesConfig()
{
    return LoadStringSection("rp\\rp_messages.ltx", "rp_messages");
}

xr_map<xr_string, xr_string> RpLoadUiStringsConfig()
{
    return LoadStringSection("rp\\rp_messages.ltx", "rp_ui");
}

bool RpGetDefaultSpawnForLevel(pcstr levelName, Fvector& outSpawnPos, Fvector& outSafePos, float& outSafeRadius)
{
    if (!levelName || !*levelName)
        return false;
    const xr_string lvl = ToLowerAscii(levelName);
    if (lvl == "zaton")
    {
        // Skadovsk hub on Zaton (CoP / CoC)
        outSpawnPos.set(124.0f, -6.5f, 182.0f);
        outSafePos.set(124.0f, -7.0f, 182.0f);
        outSafeRadius = 45.0f;
        return true;
    }
    if (lvl == "jupiter")
    {
        // Yanov station hub on Jupiter (CoP / CoC)
        outSpawnPos.set(-51.0f, 3.5f, 198.0f);
        outSafePos.set(-51.0f, 3.5f, 198.0f);
        outSafeRadius = 40.0f;
        return true;
    }
    if (lvl == "l01_escape")
    {
        // Rookie Village on Cordon (SoC / CoC)
        outSpawnPos.set(-246.0f, -24.7f, -134.0f);
        outSafePos.set(-246.0f, -24.7f, -134.0f);
        outSafeRadius = 50.0f;
        return true;
    }
    if (lvl == "l05_bar")
    {
        // 100 Rads Bar hub (SoC / CoC)
        outSpawnPos.set(122.0f, 0.5f, 52.0f);
        outSafePos.set(122.0f, 0.5f, 52.0f);
        outSafeRadius = 45.0f;
        return true;
    }
    return false;
}
