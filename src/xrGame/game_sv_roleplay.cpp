#include "StdAfx.h"
#include "game_sv_roleplay.h"

#include "Actor.h"
#include "Level.h"
#include "xrServer.h"
#include "xrServerEntities/xrMessages.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrNetServer/NET_Messages.h"
#include "xrEngine/XR_IOConsole.h"
#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/Environment.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <initializer_list>

namespace
{
xr_string RpFormatMsg(pcstr tmpl, std::initializer_list<std::pair<pcstr, pcstr>> vars)
{
    xr_string out = tmpl ? tmpl : "";
    for (const auto& [k, v] : vars)
    {
        if (!k || !*k)
            continue;
        const size_t klen = xr_strlen(k);
        pcstr val = v ? v : "";
        size_t pos = 0;
        while ((pos = out.find(k, pos)) != xr_string::npos)
        {
            out.replace(pos, klen, val);
            pos += xr_strlen(val);
        }
    }
    return out;
}

xr_string ToLowerCopy(pcstr s)
{
    xr_string out = s ? s : "";
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool MatchesShopCategory(const xr_string& section, const xr_string& cat)
{
    if (cat.empty() || cat == "all")
        return true;
    if (cat == "wpn" || cat == "weapon" || cat == "weapons")
        return section.find("wpn_") == 0;
    if (cat == "ammo")
        return section.find("ammo_") == 0;
    if (cat == "med" || cat == "meds")
        return section.find("medkit") != xr_string::npos || section.find("bandage") != xr_string::npos ||
            section.find("antirad") != xr_string::npos || section.find("drug_") == 0;
    if (cat == "outfit" || cat == "armor")
        return section.find("outfit") != xr_string::npos || section.find("helm_") == 0 ||
            section.find("exo") != xr_string::npos;
    if (cat == "food")
        return section.find("bread") != xr_string::npos || section.find("kolbasa") != xr_string::npos ||
            section.find("conserva") != xr_string::npos || section.find("vodka") != xr_string::npos ||
            section.find("energy") != xr_string::npos || section.find("water") != xr_string::npos;
    if (cat == "art" || cat == "artefact")
        return section.find("af_") == 0;
    return section.find(cat) != xr_string::npos;
}
} // namespace

game_sv_Roleplay::game_sv_Roleplay()
{
    m_type = eGameIDRoleplay;
}

game_sv_Roleplay::~game_sv_Roleplay()
{
    SaveAllProfiles(true);
}

void game_sv_Roleplay::Create(shared_str& options)
{
    m_rp_cfg = RpLoadServerConfig();
    m_factions = RpLoadFactionsConfig();
    m_trader_items = RpLoadEconomyConfig();
    m_locations = RpLoadLocationsConfig();
    m_messages = RpLoadMessagesConfig();

    string_path dbPath;
    FS.update_path(dbPath, "$app_data_root$", m_rp_cfg.db_file.c_str());
    m_storage.Load(dbPath);
    m_last_autosave_ms = Device.dwTimeGlobal;

    // Bypass game_sv_Deathmatch::Create so open-world maps (zaton/jupiter/l01_escape/l05_bar)
    // load cleanly without DM rpoints, DM anomaly sets, or DM item respawners.
    game_sv_mp::Create(options);
    m_delayedRoundEnd = FALSE;
    m_delayedTeamEliminated = FALSE;
    m_bSpectatorMode = false;
    m_dwWarmUp_CurTime = 0;
    m_bInWarmUp = false;
    m_CorpseList.clear();
    ::Random.seed(CPU::GetTicks());

    LoadTeams();
    pcstr curLevelName = Level().name().c_str() ? Level().name().c_str() : "";
    if (!m_rp_cfg.has_spawn_pos || !m_rp_cfg.has_safe_zone_pos)
    {
        if (const RpLocationConfig* loc = FindLocation(curLevelName))
        {
            if (!m_rp_cfg.has_spawn_pos && loc->has_spawn_pos)
            {
                m_rp_cfg.has_spawn_pos = true;
                m_rp_cfg.spawn_pos = loc->spawn_pos;
            }
            if (!m_rp_cfg.has_safe_zone_pos && loc->has_safe_zone_pos)
            {
                m_rp_cfg.has_safe_zone_pos = true;
                m_rp_cfg.safe_zone_pos = loc->safe_zone_pos;
                m_rp_cfg.safe_zone_radius_m = loc->safe_zone_radius_m;
            }
        }
    }
    if (!m_rp_cfg.has_spawn_pos || !m_rp_cfg.has_safe_zone_pos)
    {
        Fvector defSpawn{}, defSafe{};
        float defRadius = m_rp_cfg.safe_zone_radius_m;
        if (RpGetDefaultSpawnForLevel(curLevelName, defSpawn, defSafe, defRadius))
        {
            if (!m_rp_cfg.has_spawn_pos)
            {
                m_rp_cfg.has_spawn_pos = true;
                m_rp_cfg.spawn_pos = defSpawn;
            }
            if (!m_rp_cfg.has_safe_zone_pos)
            {
                m_rp_cfg.has_safe_zone_pos = true;
                m_rp_cfg.safe_zone_pos = defSafe;
                m_rp_cfg.safe_zone_radius_m = defRadius;
            }
        }
    }
    switch_Phase(GAME_PHASE_INPROGRESS);

    // Activate Vivid Weather from Genesis if present in loaded weather cycles.
    if (g_pGamePersistent)
    {
        auto& env = g_pGamePersistent->Environment();
        if (env.WeatherCycles.find("genesis_weather_vivid") != env.WeatherCycles.end())
        {
            env.SetWeather("genesis_weather_vivid", true);
            Msg("* [RP] Activated Genesis weather cycle: genesis_weather_vivid");
        }
    }

    Msg("* [RP] Roleplay world initialized: %s | level=%s (factions=%u, trader_items=%u, locations=%u, spawn=%.1f,%.1f,%.1f, safe=%.1f,%.1f,%.1f r=%.0f, db=%s)",
        m_rp_cfg.server_name.c_str(),
        curLevelName[0] ? curLevelName : "?",
        static_cast<u32>(m_factions.size()),
        static_cast<u32>(m_trader_items.size()),
        static_cast<u32>(m_locations.size()),
        m_rp_cfg.spawn_pos.x, m_rp_cfg.spawn_pos.y, m_rp_cfg.spawn_pos.z,
        m_rp_cfg.safe_zone_pos.x, m_rp_cfg.safe_zone_pos.y, m_rp_cfg.safe_zone_pos.z,
        m_rp_cfg.safe_zone_radius_m,
        dbPath);
    FlushLog();
}

void game_sv_Roleplay::sls_default()
{
    // Open-world SP level.spawn packs (especially CoC 1.4.22) include singleplayer-only
    // entities whose se_*.script constructors crash outside ALife. Skip by default unless
    // diagnostic flag -rp_sls is passed.
    if (!strstr(Core.Params, "-rp_sls"))
    {
        Msg("* [RP] Skipping SP level.spawn (pass -rp_sls to test entity-by-entity)");
        FlushLog();
        return;
    }

    string_path fn_spawn;
    if (!FS.exist(fn_spawn, "$level$", "level.spawn"))
        return;

    IReader* SP = FS.r_open(fn_spawn);
    NET_Packet P;
    u32 S_id = 0;
    u32 count = 0;
    for (IReader* S = SP->open_chunk_iterator(S_id); S; S = SP->open_chunk_iterator(S_id, S))
    {
        P.B.count = S->length();
        S->r(P.B.data, P.B.count);
        u16 ID = 0;
        P.r_begin(ID);
        if (ID != M_SPAWN)
            continue;
        string64 s_name;
        const u32 rpos = P.r_tell();
        P.r_stringZ(s_name);
        P.r_seek(rpos);
        Msg("* [RP-SLS] #%u entity='%s'", count++, s_name);
        FlushLog();
        ClientID clientID;
        clientID.set(0);
        m_server->Process_spawn(P, clientID);
    }
    FS.r_close(SP);
}

void game_sv_Roleplay::OnRoundStart()
{
    // Call game_sv_mp directly so players are NOT forced into DM spectator mode.
    game_sv_mp::OnRoundStart();
}

void game_sv_Roleplay::assign_RP(CSE_Abstract* E, game_PlayerState* ps_who)
{
    if (!E)
        return;

    if (ps_who)
    {
        xrClientData* cl = FindClientByPlayerState(ps_who);
        if (!cl)
            cl = static_cast<xrClientData*>(get_client(ps_who->GameID));
        if (cl)
        {
            if (const RpPlayerProfile* p = GetActiveProfile(cl->ID))
            {
                pcstr curLvl = Level().name().c_str() ? Level().name().c_str() : "";
                if (p->has_pos && curLvl[0] && p->level_name == curLvl)
                {
                    E->o_Position.set(p->pos);
                    E->o_Angle.set(0.f, 0.f, 0.f);
                    return;
                }
                if (const RpLocationConfig* loc = FindLocation(curLvl))
                {
                    const auto it = loc->faction_spawns.find(p->faction);
                    if (it != loc->faction_spawns.end())
                    {
                        const float ox = ::Random.randF(-0.8f, 0.8f);
                        const float oz = ::Random.randF(-0.8f, 0.8f);
                        E->o_Position.set(it->second.x + ox, it->second.y, it->second.z + oz);
                        E->o_Angle.set(0.f, 0.f, 0.f);
                        return;
                    }
                }
                if (const RpFactionConfig* fc = FindFaction(p->faction.c_str()))
                {
                    if (fc->has_spawn_pos)
                    {
                        E->o_Position.set(fc->spawn_pos);
                        E->o_Angle.set(0.f, 0.f, 0.f);
                        return;
                    }
                }
            }
        }
    }

    if (m_rp_cfg.has_spawn_pos)
    {
        // Small jitter so multiple players do not spawn inside each other.
        const float ox = ::Random.randF(-2.0f, 2.0f);
        const float oz = ::Random.randF(-2.0f, 2.0f);
        E->o_Position.set(m_rp_cfg.spawn_pos.x + ox, m_rp_cfg.spawn_pos.y, m_rp_cfg.spawn_pos.z + oz);
        E->o_Angle.set(0.f, 0.f, 0.f);
        return;
    }

    if (!rpoints[0].empty())
    {
        inherited::assign_RP(E, ps_who);
        return;
    }

    E->o_Position.set(0.f, 2.f, 0.f);
    E->o_Angle.set(0.f, 0.f, 0.f);
}

void game_sv_Roleplay::OnPlayerConnectFinished(ClientID id_who)
{
    xrClientData* cl = m_server->ID_to_client(id_who);
    if (!cl || !cl->ps)
        return;

    if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
    {
        cl->ps->team = 0;
        cl->ps->setFlag(GAME_PLAYER_FLAG_SKIP);
        cl->ps->setFlag(GAME_PLAYER_FLAG_SPECTATOR);
        cl->ps->setFlag(GAME_PLAYER_FLAG_READY);
        cl->net_Ready = TRUE;
        Msg("* [RP-SV] Dedicated server client ready (no actor spawned)");
        FlushLog();
        return;
    }

    cl->ps->team = 0;
    cl->ps->skin = 0;
    cl->ps->resetFlag(GAME_PLAYER_FLAG_SPECTATOR);
    cl->ps->setFlag(GAME_PLAYER_FLAG_READY);

    // Spawn straight into the open world as a live stalker (no DM skin/spectator gate).
    Msg("* [RP-SV] OnPlayerConnectFinished enter: %s (id=%u)",
        cl->ps->getName() ? cl->ps->getName() : "?", id_who.value());
    FlushLog();
    SpawnPlayer(id_who, "mp_actor");
    Msg("* [RP-SV] SpawnPlayer done (owner=%p)", cl->owner);
    FlushLog();
    if (cl->owner)
    {
        if (RpPlayerProfile* p = GetActiveProfile(id_who); !p || !p->starter_given)
            SpawnWeaponsForActor(cl->owner, cl->ps);
    }

    NET_Packet P;
    GenerateGameMessage(P);
    P.w_u32(GAME_EVENT_PLAYER_CONNECTED);
    P.w_clientID(id_who);
    cl->ps->net_Export(P, TRUE);
    u_EventSend(P);
    cl->net_Ready = TRUE;
    SavePlayerProfile(cl, true);
    const bool firstJoin = m_new_player_flags[id_who.value()];
    m_new_player_flags.erase(id_who.value());
    SendRpSync(id_who, firstJoin);
    Msg("* [RP] Player connected & spawned: %s (first_join=%d)", cl->ps->getName() ? cl->ps->getName() : "?", firstJoin ? 1 : 0);
    FlushLog();
}

bool game_sv_Roleplay::IsInsideSafeZone(const Fvector& pos) const
{
    if (!m_rp_cfg.safe_zone_enabled || !m_rp_cfg.has_safe_zone_pos || m_rp_cfg.safe_zone_radius_m <= 0.f)
        return false;
    const float r = m_rp_cfg.safe_zone_radius_m;
    return pos.distance_to_sqr(m_rp_cfg.safe_zone_pos) <= r * r;
}

void game_sv_Roleplay::OnPlayerHitPlayer(u16 id_hitter, u16 id_hitted, NET_Packet& P)
{
    if (id_hitter == id_hitted)
    {
        inherited::OnPlayerHitPlayer(id_hitter, id_hitted, P);
        return;
    }
    CSE_Abstract* e_hitter = get_entity_from_eid(id_hitter);
    CSE_Abstract* e_hitted = get_entity_from_eid(id_hitted);
    if (e_hitter && e_hitted && smart_cast<CSE_ALifeCreatureActor*>(e_hitted))
    {
        Fvector p1 = e_hitter->Position();
        Fvector p2 = e_hitted->Position();
        if (IGameObject* o1 = Level().Objects.net_Find(id_hitter)) p1 = o1->Position();
        if (IGameObject* o2 = Level().Objects.net_Find(id_hitted)) p2 = o2->Position();
        if (IsInsideSafeZone(p1) || IsInsideSafeZone(p2))
        {
            SHit HitS;
            HitS.Read_Packet(P);
            HitS.power = 0.0f;
            HitS.Write_Packet(P);
            if (xrClientData* hitterCl = static_cast<xrClientData*>(get_client(id_hitter)))
            {
                const u32 now = Device.dwTimeGlobal;
                auto it = m_last_safezone_msg_ms.find(hitterCl->ID.value());
                if (it == m_last_safezone_msg_ms.end() || now - it->second >= 2000u)
                {
                    m_last_safezone_msg_ms[hitterCl->ID.value()] = now;
                    SendRpChat(hitterCl->ID, "[RP]", RpMsg("safe_zone_block", "Safe zone: PvP is disabled here."), 2);
                }
            }
            return;
        }
    }
    inherited::OnPlayerHitPlayer(id_hitter, id_hitted, P);
}

bool game_sv_Roleplay::checkForRoundStart()
{
    if (m_phase == GAME_PHASE_PENDING)
    {
        OnRoundStart();
        return true;
    }
    return false;
}

void game_sv_Roleplay::Update()
{
    inherited::Update();

    const u32 now = Device.dwTimeGlobal;
    if (m_rp_cfg.safe_zone_enabled && m_rp_cfg.has_safe_zone_pos && now - m_last_safezone_check_ms >= 500u)
    {
        m_last_safezone_check_ms = now;
        auto checker = [this](IClient* client)
        {
            xrClientData* cl = static_cast<xrClientData*>(client);
            if (!cl || !cl->net_Ready || !cl->ps)
                return;
            if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
                return;
            Fvector pos{};
            if (!TryGetClientPos(cl, pos))
                return;
            const bool inside = IsInsideSafeZone(pos);
            auto it = m_last_safezone_state.find(cl->ID.value());
            if (it == m_last_safezone_state.end())
            {
                m_last_safezone_state[cl->ID.value()] = inside;
                return;
            }
            if (it->second != inside)
            {
                it->second = inside;
                SendRpChat(cl->ID, "[RP]",
                    inside ? RpMsg("safe_zone_enter", "Entered safe zone (PvP disabled).")
                           : RpMsg("safe_zone_leave", "Left safe zone (PvP enabled)."), 2);
            }
        };
        m_server->ForEachClientDo(checker);
    }
    if (now - m_last_sync_ms >= 1500u)
    {
        m_last_sync_ms = now;
        BroadcastRpSyncAll();
    }
    if (now - m_last_autosave_ms >= m_rp_cfg.autosave_interval_s * 1000u)
    {
        SaveAllProfiles(true);
        m_last_autosave_ms = now;
    }
}

xr_string game_sv_Roleplay::GetPlayerUid(const xrClientData* cl) const
{
    if (!cl)
        return "unknown";
    if (cl->m_cdkey_digest.size() > 0)
        return RpSanitizeKey(cl->m_cdkey_digest.c_str());
    if (cl->ps && cl->ps->getName() && *cl->ps->getName())
        return RpSanitizeKey(cl->ps->getName());
    return "unknown";
}

RpPlayerProfile* game_sv_Roleplay::GetActiveProfile(ClientID id)
{
    const auto it = m_active_profiles.find(id.value());
    return it == m_active_profiles.end() ? nullptr : &it->second;
}

const RpPlayerProfile* game_sv_Roleplay::GetActiveProfile(ClientID id) const
{
    const auto it = m_active_profiles.find(id.value());
    return it == m_active_profiles.end() ? nullptr : &it->second;
}

const RpFactionConfig* game_sv_Roleplay::FindFaction(pcstr factionId) const
{
    if (!factionId || !*factionId)
        return nullptr;
    const auto it = m_factions.find(xr_string(factionId));
    return it == m_factions.end() ? nullptr : &it->second;
}

const RpLocationConfig* game_sv_Roleplay::FindLocation(pcstr levelName) const
{
    if (!levelName || !*levelName)
        return nullptr;
    xr_string key = levelName;
    for (char& ch : key)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const auto it = m_locations.find(key);
    return it == m_locations.end() ? nullptr : &it->second;
}

pcstr game_sv_Roleplay::RpMsg(pcstr key, pcstr fallback) const
{
    if (!key || !*key)
        return fallback ? fallback : "";
    const auto it = m_messages.find(xr_string(key));
    return (it != m_messages.end() && !it->second.empty()) ? it->second.c_str() : (fallback ? fallback : "");
}

xr_string game_sv_Roleplay::FormatPlayerTag(const RpPlayerProfile& profile) const
{
    const RpFactionConfig* fc = FindFaction(profile.faction.c_str());
    if (!fc)
        return profile.callsign;
    string256 out;
    pcstr col = fc->chat_color.empty() ? "255,220,220,180" : fc->chat_color.c_str();
    xr_sprintf(out, "%%c[%s]%s%%c[default] %s", col, fc->short_tag.c_str(), profile.callsign.c_str());
    return out;
}

xr_string game_sv_Roleplay::ResolveLevelAlias(pcstr raw) const
{
    const xr_string key = ToLowerCopy(raw);
    if (key == "cordon" || key == "escape") return "l01_escape";
    if (key == "garbage" || key == "svalka") return "l02_garbage";
    if (key == "agroprom") return "l03_agroprom";
    if (key == "darkvalley") return "l04_darkvalley";
    if (key == "bar" || key == "rostok_bar") return "l05_bar";
    if (key == "rostok") return "l06_rostok";
    if (key == "military" || key == "warehouses") return "l07_military";
    if (key == "yantar") return "l08_yantar";
    if (key == "deadcity") return "l09_deadcity";
    if (key == "marsh" || key == "swamps") return "k00_marsh";
    if (key == "darkscape") return "k01_darkscape";
    if (key == "trucks") return "k02_trucks_cemetery";
    return key;
}

bool game_sv_Roleplay::IsNearCurrentTrader(const xrClientData* cl, float& outDistM) const
{
    outDistM = 0.0f;
    if (!m_rp_cfg.require_trader_proximity || m_rp_cfg.trader_radius_m <= 0.0f)
        return true;
    const RpLocationConfig* loc = FindLocation(Level().name().c_str() ? Level().name().c_str() : "");
    if (!loc || !loc->has_trader_pos)
        return true;
    Fvector pos{};
    if (!TryGetClientPos(cl, pos))
        return false;
    outDistM = pos.distance_to(loc->trader_pos);
    return outDistM <= m_rp_cfg.trader_radius_m;
}

xrClientData* game_sv_Roleplay::FindClientByPlayerState(const game_PlayerState* ps_who) const
{
    if (!ps_who)
        return nullptr;
    xrClientData* found = nullptr;
    auto finder = [&](IClient* client)
    {
        if (found)
            return;
        xrClientData* cl = static_cast<xrClientData*>(client);
        if (cl && cl->ps == ps_who)
            found = cl;
    };
    m_server->ForEachClientDo(finder);
    return found;
}

bool game_sv_Roleplay::IsClientAdmin(const xrClientData* cl) const
{
    if (!cl)
        return false;
    if (cl == m_server->GetServerClient())
        return true;
    if (cl->m_admin_rights.m_has_admin_rights)
        return true;
    const RpPlayerProfile* p = GetActiveProfile(cl->ID);
    if (p && p->is_admin)
        return true;
    return m_rp_cfg.IsAdminUid(GetPlayerUid(cl).c_str());
}

xrClientData* game_sv_Roleplay::FindClientByCallsign(pcstr callsign) const
{
    if (!callsign || !*callsign)
        return nullptr;
    SearcherClientByName pred(callsign);
    return static_cast<xrClientData*>(m_server->FindClient(pred));
}

bool game_sv_Roleplay::TryGetClientPos(const xrClientData* cl, Fvector& outPos) const
{
    if (!cl || !cl->ps)
        return false;
    if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(cl->ps->GameID)))
    {
        outPos = actor->Position();
        return true;
    }
    if (cl->owner)
    {
        outPos = cl->owner->Position();
        return true;
    }
    return false;
}

void game_sv_Roleplay::OnPlayerConnect(ClientID id_who)
{
    inherited::OnPlayerConnect(id_who);

    xrClientData* cl = m_server->ID_to_client(id_who);
    if (!cl || !cl->ps)
        return;
    if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
        return;

    const xr_string uid = GetPlayerUid(cl);
    RpPlayerProfile profile;
    if (!m_storage.TryGetProfile(uid.c_str(), profile))
    {
        m_new_player_flags[id_who.value()] = true;
        profile.uid = uid;
        profile.callsign = cl->ps->getName() ? cl->ps->getName() : uid.c_str();
        profile.faction = m_rp_cfg.default_faction;
        profile.money = m_rp_cfg.start_money;
        profile.is_admin = m_rp_cfg.IsAdminUid(uid.c_str());
        profile.starter_given = false;
        m_storage.UpsertProfile(profile);
        m_storage.Save();
    }
    else if (cl->ps->getName() && *cl->ps->getName())
    {
        profile.callsign = cl->ps->getName();
    }

    m_active_profiles[id_who.value()] = profile;
    cl->ps->money_for_round = profile.money;
    signal_Syncronize();

    string16 moneyStr;
    xr_sprintf(moneyStr, "%d", profile.money);
    const RpFactionConfig* fc = FindFaction(profile.faction.c_str());
    const xr_string welcome = RpFormatMsg(
        RpMsg("welcome", "Welcome to {server}! Faction: {faction} | Money: {money} RU | /help | /faction"),
        {{"{server}", m_rp_cfg.server_name.c_str()},
         {"{faction}", fc ? fc->display_name.c_str() : profile.faction.c_str()},
         {"{money}", moneyStr}});
    SendRpChat(id_who, "[RP]", welcome.c_str(), 2);
}

void game_sv_Roleplay::SavePlayerProfile(xrClientData* cl, bool flushNow)
{
    if (!cl || !cl->ps)
        return;
    if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
        return;
    RpPlayerProfile* p = GetActiveProfile(cl->ID);
    if (!p)
        return;

    if (cl->ps->getName() && *cl->ps->getName())
        p->callsign = cl->ps->getName();
    p->money = cl->ps->money_for_round;
    Fvector pos;
    if (TryGetClientPos(cl, pos))
    {
        p->pos = pos;
        p->has_pos = true;
    }
    if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(cl->ps->GameID)))
    {
        const float hp = actor->GetfHealth();
        p->health = (hp > 0.0f) ? hp : 1.0f;
    }
    p->level_name = Level().name().c_str() ? Level().name().c_str() : "";

    m_storage.UpsertProfile(*p);
    if (flushNow)
        m_storage.Save();
}

void game_sv_Roleplay::SaveAllProfiles(bool flushNow)
{
    auto saver = [this](IClient* client)
    {
        SavePlayerProfile(static_cast<xrClientData*>(client), false);
    };
    m_server->ForEachClientDo(saver);
    if (flushNow)
        m_storage.Save();
}

void game_sv_Roleplay::OnPlayerDisconnect(ClientID id_who, pstr Name, u16 GameID)
{
    if (xrClientData* cl = m_server->ID_to_client(id_who))
        SavePlayerProfile(cl, true);
    m_active_profiles.erase(id_who.value());
    m_last_safezone_msg_ms.erase(id_who.value());
    m_last_faction_change_ms.erase(id_who.value());
    m_last_safezone_state.erase(id_who.value());
    m_new_player_flags.erase(id_who.value());
    inherited::OnPlayerDisconnect(id_who, Name, GameID);
}

void game_sv_Roleplay::SendRpSync(ClientID targetId, bool firstJoin)
{
    xrClientData* cl = m_server->ID_to_client(targetId);
    if (!cl || !cl->net_Ready || !cl->ps)
        return;
    if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
        return;
    const RpPlayerProfile* p = GetActiveProfile(targetId);
    if (!p)
        return;
    const RpFactionConfig* fc = FindFaction(p->faction.c_str());

    Fvector pos{};
    const bool hasPos = TryGetClientPos(cl, pos);
    const bool inSafe = hasPos && IsInsideSafeZone(pos);
    float traderDist = 9999.0f;
    bool nearTrader = false;
    pcstr lvlName = Level().name().c_str() ? Level().name().c_str() : "";
    if (const RpLocationConfig* loc = FindLocation(lvlName))
    {
        if (loc->has_trader_pos && hasPos)
        {
            traderDist = pos.distance_to(loc->trader_pos);
            nearTrader = traderDist <= std::max(15.0f, m_rp_cfg.trader_radius_m);
        }
    }

    struct OnlineEntry { xr_string name; xr_string tag; s32 money; };
    xr_vector<OnlineEntry> online;
    auto collect = [&](IClient* client)
    {
        xrClientData* c = static_cast<xrClientData*>(client);
        if (!c || !c->ps)
            return;
        if (GEnv.isDedicatedServer && c == m_server->GetServerClient())
            return;
        if (online.size() >= 32)
            return;
        const RpPlayerProfile* prof = GetActiveProfile(c->ID);
        const RpFactionConfig* pfc = prof ? FindFaction(prof->faction.c_str()) : nullptr;
        online.push_back({
            c->ps->getName() ? c->ps->getName() : "?",
            pfc ? pfc->short_tag : "[?]",
            c->ps->money_for_round
        });
    };
    m_server->ForEachClientDo(collect);

    NET_Packet P;
    GenerateGameMessage(P);
    P.w_u32(GAME_EVENT_RP_SYNC);
    P.w_stringZ(p->faction.c_str());
    P.w_stringZ(fc ? fc->short_tag.c_str() : "[?]");
    P.w_stringZ(fc ? fc->display_name.c_str() : p->faction.c_str());
    P.w_u8(IsClientAdmin(cl) ? 1 : 0);
    P.w_u8(inSafe ? 1 : 0);
    P.w_u8(nearTrader ? 1 : 0);
    P.w_float(traderDist);
    P.w_u8(firstJoin ? 1 : 0);
    P.w_stringZ(lvlName);
    P.w_u16(static_cast<u16>(online.size()));
    for (const auto& entry : online)
    {
        P.w_stringZ(entry.name.c_str());
        P.w_stringZ(entry.tag.c_str());
        P.w_s32(entry.money);
    }
    m_server->SendTo(targetId, P, net_flags(TRUE, TRUE));
}

void game_sv_Roleplay::BroadcastRpSyncAll()
{
    auto sender = [this](IClient* client)
    {
        xrClientData* cl = static_cast<xrClientData*>(client);
        if (!cl || !cl->net_Ready || !cl->ps)
            return;
        if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
            return;
        SendRpSync(cl->ID, false);
    };
    m_server->ForEachClientDoSender(sender);
}

void game_sv_Roleplay::OnEvent(NET_Packet& P, u16 type, u32 time, ClientID sender)
{
    if (type == GAME_EVENT_RP_ACTION)
    {
        if (xrClientData* cl = m_server->ID_to_client(sender))
            HandleRpAction(P, cl);
        return;
    }
    inherited::OnEvent(P, type, time, sender);
}

void game_sv_Roleplay::HandleRpAction(NET_Packet& P, xrClientData* sender)
{
    if (!sender || !sender->net_Ready || !sender->ps)
        return;
    if (GEnv.isDedicatedServer && sender == m_server->GetServerClient())
        return;
    RpPlayerProfile* profile = GetActiveProfile(sender->ID);
    if (!profile)
        return;

    const u8 action = P.r_u8();
    switch (static_cast<RpNetAction>(action))
    {
    case RpNetAction::SetFaction:
    {
        shared_str fid;
        P.r_stringZ(fid);
        DoSetFaction(sender, *profile, fid.c_str());
        return;
    }
    case RpNetAction::BuyItem:
    {
        shared_str sect;
        P.r_stringZ(sect);
        DoBuyItem(sender, sect.c_str());
        return;
    }
    case RpNetAction::SellItem:
    {
        shared_str sect;
        P.r_stringZ(sect);
        DoSellItem(sender, sect.c_str());
        return;
    }
    case RpNetAction::PayPlayer:
    {
        shared_str target;
        P.r_stringZ(target);
        const s32 amount = P.r_s32();
        DoPayPlayer(sender, *profile, target.c_str(), amount);
        return;
    }
    case RpNetAction::Roll:
    {
        const s32 maxVal = P.r_s32();
        DoRoll(sender, *profile, maxVal);
        return;
    }
    case RpNetAction::TryAction:
    {
        shared_str txt;
        P.r_stringZ(txt);
        DoTry(sender, *profile, txt.c_str());
        return;
    }
    case RpNetAction::RequestSync:
        SendRpSync(sender->ID, false);
        return;
    case RpNetAction::AdminTravel:
    {
        shared_str map;
        P.r_stringZ(map);
        if (!IsClientAdmin(sender))
        {
            SendRpChat(sender->ID, "[RP]", "Access denied (admin only).", 2);
            return;
        }
        DoAdminTravel(sender, map.c_str());
        return;
    }
    case RpNetAction::AdminWeather:
    {
        shared_str wname;
        P.r_stringZ(wname);
        if (!IsClientAdmin(sender))
        {
            SendRpChat(sender->ID, "[RP]", "Access denied (admin only).", 2);
            return;
        }
        DoAdminWeather(sender, wname.c_str());
        return;
    }
    case RpNetAction::AdminGoto:
    {
        shared_str targetName;
        P.r_stringZ(targetName);
        if (!IsClientAdmin(sender))
            return;
        xrClientData* target = FindClientByCallsign(targetName.c_str());
        Fvector pos{};
        if (target && TryGetClientPos(target, pos))
        {
            if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(sender->ps->GameID)))
            {
                pos.x += 1.2f;
                actor->MoveActor(pos, actor->Direction());
            }
        }
        return;
    }
    case RpNetAction::AdminBring:
    {
        shared_str targetName;
        P.r_stringZ(targetName);
        if (!IsClientAdmin(sender))
            return;
        xrClientData* target = FindClientByCallsign(targetName.c_str());
        Fvector pos{};
        if (target && target->ps && TryGetClientPos(sender, pos))
        {
            if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(target->ps->GameID)))
            {
                pos.x += 1.2f;
                actor->MoveActor(pos, actor->Direction());
            }
        }
        return;
    }
    case RpNetAction::AdminHeal:
    {
        shared_str targetName;
        P.r_stringZ(targetName);
        if (!IsClientAdmin(sender))
            return;
        xrClientData* target = FindClientByCallsign(targetName.c_str());
        if (target && target->ps)
        {
            if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(target->ps->GameID)))
            {
                if (actor->g_Alive())
                    actor->SetfHealth(actor->GetMaxHealth());
            }
        }
        return;
    }
    case RpNetAction::AdminGive:
    {
        shared_str targetName, section;
        P.r_stringZ(targetName);
        P.r_stringZ(section);
        if (!IsClientAdmin(sender))
            return;
        xrClientData* target = FindClientByCallsign(targetName.c_str());
        if (target && target->ps && section.size() && pSettings->section_exist(section.c_str()))
            SpawnSimpleItemForActor(target->ps->GameID, section.c_str());
        return;
    }
    case RpNetAction::AdminSave:
        if (IsClientAdmin(sender))
        {
            SaveAllProfiles(true);
            SendRpChat(sender->ID, "[ADMIN]", "All RP profiles saved.", 1);
        }
        return;
    default:
        return;
    }
}

void game_sv_Roleplay::DoSetFaction(xrClientData* sender, RpPlayerProfile& profile, pcstr factionId)
{
    const xr_string fid = ToLowerCopy(factionId);
    const RpFactionConfig* fc = FindFaction(fid.c_str());
    if (!fc)
    {
        SendRpChat(sender->ID, "[RP]", RpMsg("faction_unknown", "Unknown faction."), 2);
        return;
    }
    const u32 now = Device.dwTimeGlobal;
    const bool isAdmin = IsClientAdmin(sender);
    auto cdIt = m_last_faction_change_ms.find(sender->ID.value());
    if (!isAdmin && cdIt != m_last_faction_change_ms.end() && now - cdIt->second < 60000u)
    {
        string16 left;
        xr_sprintf(left, "%u", (60000u - (now - cdIt->second) + 999u) / 1000u);
        const xr_string msg = RpFormatMsg(
            RpMsg("faction_cooldown", "Wait {sec}s before changing faction again."),
            {{"{sec}", left}});
        SendRpChat(sender->ID, "[RP]", msg.c_str(), 2);
        return;
    }
    m_last_faction_change_ms[sender->ID.value()] = now;
    profile.faction = fid;
    if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(sender->ps->GameID)))
    {
        const RpLocationConfig* loc = FindLocation(Level().name().c_str() ? Level().name().c_str() : "");
        if (loc)
        {
            const auto sit = loc->faction_spawns.find(fid);
            if (sit != loc->faction_spawns.end())
            {
                Fvector dst = sit->second;
                dst.x += ::Random.randF(-0.8f, 0.8f);
                dst.z += ::Random.randF(-0.8f, 0.8f);
                actor->MoveActor(dst, actor->Direction());
            }
        }
    }
    if (sender->owner)
        SpawnWeaponsForActor(sender->owner, sender->ps);
    SavePlayerProfile(sender, true);
    const xr_string msg = RpFormatMsg(
        RpMsg("faction_changed", "Faction set to {faction}. Starter kit issued."),
        {{"{faction}", fc->display_name.c_str()}});
    SendRpChat(sender->ID, "[RP]", msg.c_str(), 2);
    SendRpSync(sender->ID, false);
}

void game_sv_Roleplay::DoBuyItem(xrClientData* sender, pcstr section)
{
    string512 buf;
    float distM = 0.0f;
    if (!IsNearCurrentTrader(sender, distM))
    {
        string32 dStr, rStr;
        xr_sprintf(dStr, "%.0f", distM);
        xr_sprintf(rStr, "%.0f", m_rp_cfg.trader_radius_m);
        const xr_string msg = RpFormatMsg(
            RpMsg("trader_far", "Too far from trader ({dist}m, max {max}m)."),
            {{"{dist}", dStr}, {"{max}", rStr}});
        SendRpChat(sender->ID, "[TRADER]", msg.c_str(), 2);
        return;
    }
    const auto it = m_trader_items.find(xr_string(section ? section : ""));
    if (it == m_trader_items.end())
    {
        SendRpChat(sender->ID, "[TRADER]", "Item not sold.", 2);
        return;
    }
    if (sender->ps->money_for_round < it->second.buy_price)
    {
        xr_sprintf(buf, "Need %d RU for %s.", it->second.buy_price, it->second.section.c_str());
        SendRpChat(sender->ID, "[TRADER]", buf, 2);
        return;
    }
    if (!pSettings->section_exist(it->second.section.c_str()))
    {
        SendRpChat(sender->ID, "[TRADER]", "Item section does not exist in game configs.", 2);
        return;
    }
    sender->ps->money_for_round -= it->second.buy_price;
    SpawnSimpleItemForActor(sender->ps->GameID, it->second.section.c_str());
    SavePlayerProfile(sender, true);
    signal_Syncronize();
    xr_sprintf(buf, "Bought %s for %d RU.", it->second.section.c_str(), it->second.buy_price);
    SendRpChat(sender->ID, "[TRADER]", buf, 2);
    SendRpSync(sender->ID, false);
}

void game_sv_Roleplay::DoSellItem(xrClientData* sender, pcstr section)
{
    string512 buf;
    float distM = 0.0f;
    if (!IsNearCurrentTrader(sender, distM))
    {
        string32 dStr, rStr;
        xr_sprintf(dStr, "%.0f", distM);
        xr_sprintf(rStr, "%.0f", m_rp_cfg.trader_radius_m);
        const xr_string msg = RpFormatMsg(
            RpMsg("trader_far", "Too far from trader ({dist}m, max {max}m)."),
            {{"{dist}", dStr}, {"{max}", rStr}});
        SendRpChat(sender->ID, "[TRADER]", msg.c_str(), 2);
        return;
    }
    const auto it = m_trader_items.find(xr_string(section ? section : ""));
    if (it == m_trader_items.end())
    {
        SendRpChat(sender->ID, "[TRADER]", "Trader does not buy this item.", 2);
        return;
    }
    xr_vector<u16>* children = get_children(sender->ID);
    CSE_Abstract* match = nullptr;
    if (children)
    {
        for (u16 eid : *children)
        {
            CSE_Abstract* ent = get_entity_from_eid(eid);
            if (ent && ent->s_name.size() && !xr_strcmp(ent->s_name.c_str(), it->second.section.c_str()))
            {
                match = ent;
                break;
            }
        }
    }
    if (!match)
    {
        SendRpChat(sender->ID, "[TRADER]", "You don't have that item.", 2);
        return;
    }
    DestroyGameItem(match);
    sender->ps->money_for_round += it->second.sell_price;
    SavePlayerProfile(sender, true);
    signal_Syncronize();
    xr_sprintf(buf, "Sold %s for %d RU.", it->second.section.c_str(), it->second.sell_price);
    SendRpChat(sender->ID, "[TRADER]", buf, 2);
    SendRpSync(sender->ID, false);
}

void game_sv_Roleplay::DoPayPlayer(xrClientData* sender, RpPlayerProfile& profile, pcstr targetName, s32 amount)
{
    string512 buf;
    if (!targetName || !*targetName || amount <= 0)
        return;
    if (sender->ps->money_for_round < amount)
    {
        SendRpChat(sender->ID, "[RP]", "Not enough money.", 2);
        return;
    }
    xrClientData* target = FindClientByCallsign(targetName);
    RpPlayerProfile* targetProf = target ? GetActiveProfile(target->ID) : nullptr;
    if (!target || !target->ps || !targetProf || target->ID == sender->ID)
    {
        SendRpChat(sender->ID, "[RP]", "Player not found.", 2);
        return;
    }
    sender->ps->money_for_round -= amount;
    target->ps->money_for_round += amount;
    SavePlayerProfile(sender, false);
    SavePlayerProfile(target, true);
    signal_Syncronize();
    xr_sprintf(buf, "Paid %d RU to %s.", amount, targetProf->callsign.c_str());
    SendRpChat(sender->ID, "[RP]", buf, 2);
    xr_sprintf(buf, "Received %d RU from %s.", amount, profile.callsign.c_str());
    SendRpChat(target->ID, "[RP]", buf, 2);
    SendRpSync(sender->ID, false);
    SendRpSync(target->ID, false);
}

void game_sv_Roleplay::DoRoll(xrClientData* sender, const RpPlayerProfile& profile, s32 maxVal)
{
    maxVal = std::clamp(maxVal, 2, 1000);
    const s32 rolled = ::Random.randI(1, maxVal + 1);
    string16 rStr, mStr;
    xr_sprintf(rStr, "%d", rolled);
    xr_sprintf(mStr, "%d", maxVal);
    const xr_string msg = RpFormatMsg(
        RpMsg("roll_msg", "{name} rolls {num}/{max}"),
        {{"{name}", profile.callsign.c_str()}, {"{num}", rStr}, {"{max}", mStr}});
    BroadcastRpRadius(sender, "[ROLL]", msg.c_str(), m_rp_cfg.me_do_radius_m, 2);
}

void game_sv_Roleplay::DoTry(xrClientData* sender, const RpPlayerProfile& profile, pcstr action)
{
    if (!action || !*action)
        return;
    const bool ok = (::Random.randI(0, 2) == 1);
    pcstr res = ok ? RpMsg("try_yes", "[SUCCESS]") : RpMsg("try_no", "[FAIL]");
    const xr_string msg = RpFormatMsg(
        RpMsg("try_msg", "{name} tries: {action} -> {res}"),
        {{"{name}", profile.callsign.c_str()}, {"{action}", action}, {"{res}", res}});
    BroadcastRpRadius(sender, "[TRY]", msg.c_str(), m_rp_cfg.me_do_radius_m, ok ? 1 : 2);
}

void game_sv_Roleplay::DoAdminTravel(xrClientData* sender, pcstr rawMap)
{
    if (!rawMap || !*rawMap)
        return;
    const xr_string targetLevel = ResolveLevelAlias(rawMap);
    SaveAllProfiles(true);
    string256 buf;
    xr_sprintf(buf, "Changing level to %s...", targetLevel.c_str());
    BroadcastRpGlobal("[RP]", buf, 2);
    string256 consoleCmd;
    xr_sprintf(consoleCmd, "sv_changelevel %s 1.0", targetLevel.c_str());
    if (Console)
        Console->Execute(consoleCmd);
}

void game_sv_Roleplay::DoAdminWeather(xrClientData* sender, pcstr weatherName)
{
    if (!weatherName || !*weatherName || !g_pGamePersistent)
        return;
    auto& env = g_pGamePersistent->Environment();
    if (env.WeatherCycles.find(weatherName) == env.WeatherCycles.end())
    {
        SendRpChat(sender->ID, "[ADMIN]", "Weather cycle not found.", 1);
        return;
    }
    env.SetWeather(weatherName, true);
    string256 buf;
    xr_sprintf(buf, "Weather: %s", weatherName);
    BroadcastRpGlobal("[RP]", buf, 2);
}

void game_sv_Roleplay::Money_SetStart(ClientID id_who)
{
    xrClientData* cl = m_server->ID_to_client(id_who);
    if (!cl || !cl->ps)
        return;
    if (const RpPlayerProfile* p = GetActiveProfile(id_who))
    {
        cl->ps->money_for_round = p->money;
        return;
    }
    cl->ps->money_for_round = m_rp_cfg.start_money;
}

void game_sv_Roleplay::SpawnSimpleItemForActor(u16 actorId, pcstr section)
{
    if (!section || !*section || !pSettings->section_exist(section))
    {
        Msg("~ [RP] SpawnSimpleItemForActor: unknown section '%s'", section ? section : "<null>");
        return;
    }
    CSE_Abstract* ent = spawn_begin(section);
    if (!ent)
        return;
    ent->ID_Parent = actorId;
    ent->s_flags.assign(M_SPAWN_OBJECT_LOCAL);
    spawn_end(ent, m_server->GetServerClient()->ID);
}

void game_sv_Roleplay::SpawnWeaponsForActor(CSE_Abstract* pE, game_PlayerState* ps)
{
    CSE_ALifeCreatureActor* actor = smart_cast<CSE_ALifeCreatureActor*>(pE);
    if (!actor || !ps)
        return;

    xrClientData* cl = static_cast<xrClientData*>(get_client(actor->ID));
    RpPlayerProfile* p = cl ? GetActiveProfile(cl->ID) : nullptr;
    const RpFactionConfig* fc = p ? FindFaction(p->faction.c_str()) : FindFaction(m_rp_cfg.default_faction.c_str());

    if (fc)
    {
        if (!fc->start_outfit.empty())
            SpawnSimpleItemForActor(actor->ID, fc->start_outfit.c_str());
        if (!fc->start_weapon.empty() && pSettings->section_exist(fc->start_weapon.c_str()))
        {
            game_PlayerState::PLAYER_ITEMS_LIST dummy;
            SpawnWeapon4Actor(actor->ID, fc->start_weapon.c_str(), 0, dummy);
        }
        if (!fc->start_ammo_section.empty() && fc->start_ammo_count > 0)
            SpawnSimpleItemForActor(actor->ID, fc->start_ammo_section.c_str());
        for (const auto& item : fc->start_items)
        {
            for (u32 i = 0; i < item.count; ++i)
                SpawnSimpleItemForActor(actor->ID, item.section.c_str());
        }
        if (p)
        {
            p->starter_given = true;
            m_storage.UpsertProfile(*p);
        }
    }
    ps->pItemList.clear();
}

void game_sv_Roleplay::SendRpChat(ClientID targetId, pcstr sender, pcstr text, s16 colorIdx)
{
    NET_Packet P;
    P.w_begin(M_CHAT_MESSAGE);
    P.w_s16(-1);
    P.w_stringZ(sender ? sender : "[RP]");
    P.w_stringZ(text ? text : "");
    P.w_s16(colorIdx);
    m_server->SendTo(targetId, P, net_flags(TRUE, TRUE));
}

void game_sv_Roleplay::BroadcastRpRadius(
    const xrClientData* sender, pcstr senderName, pcstr text, float radiusM, s16 colorIdx)
{
    Fvector senderPos;
    const bool hasSenderPos = TryGetClientPos(sender, senderPos);
    const float radiusSq = radiusM * radiusM;

    auto deliver = [&](IClient* client)
    {
        xrClientData* cl = static_cast<xrClientData*>(client);
        if (!cl || !cl->net_Ready || !cl->ps)
            return;
        if (cl->ID == sender->ID)
        {
            SendRpChat(cl->ID, senderName, text, colorIdx);
            return;
        }
        Fvector targetPos;
        if (hasSenderPos && TryGetClientPos(cl, targetPos) && senderPos.distance_to_sqr(targetPos) <= radiusSq)
            SendRpChat(cl->ID, senderName, text, colorIdx);
    };
    m_server->ForEachClientDoSender(deliver);
}

void game_sv_Roleplay::BroadcastRpFaction(
    const xrClientData* sender, const RpPlayerProfile& senderProfile, pcstr text)
{
    const RpFactionConfig* fc = FindFaction(senderProfile.faction.c_str());
    string256 tag;
    pcstr col = (fc && !fc->chat_color.empty()) ? fc->chat_color.c_str() : "255,140,210,140";
    xr_sprintf(tag, "%%c[%s][RADIO]%s%%c[default] %s", col, fc ? fc->short_tag.c_str() : "", senderProfile.callsign.c_str());

    auto deliver = [&](IClient* client)
    {
        xrClientData* cl = static_cast<xrClientData*>(client);
        if (!cl || !cl->net_Ready || !cl->ps)
            return;
        const RpPlayerProfile* targetProfile = GetActiveProfile(cl->ID);
        if (cl->ID == sender->ID || (targetProfile && targetProfile->faction == senderProfile.faction))
            SendRpChat(cl->ID, tag, text, 1);
    };
    m_server->ForEachClientDoSender(deliver);
}

void game_sv_Roleplay::BroadcastRpGlobal(pcstr senderName, pcstr text, s16 colorIdx)
{
    auto deliver = [&](IClient* client)
    {
        xrClientData* cl = static_cast<xrClientData*>(client);
        if (!cl || !cl->net_Ready || !cl->ps)
            return;
        SendRpChat(cl->ID, senderName, text, colorIdx);
    };
    m_server->ForEachClientDoSender(deliver);
}

void game_sv_Roleplay::HandleChatMessage(NET_Packet* P, xrClientData* sender)
{
    if (!P || !sender || !sender->net_Ready || !sender->ps)
        return;

    P->r_s16(); // target team (ignored; RP server routes authoritatively)
    shared_str clientName;
    shared_str phrase;
    P->r_stringZ(clientName);
    P->r_stringZ(phrase);
    P->r_s16(); // client team color (ignored)

    if (!phrase.size())
        return;

    RpPlayerProfile* profile = GetActiveProfile(sender->ID);
    if (!profile)
        return;

    if (sender->ps->getName() && *sender->ps->getName())
        profile->callsign = sender->ps->getName();

    const RpParsedCommand cmd = RpParseChatCommand(phrase.c_str());
    HandlePlayerCommand(sender, *profile, cmd);
}

void game_sv_Roleplay::HandlePlayerCommand(
    xrClientData* sender, RpPlayerProfile& profile, const RpParsedCommand& cmd)
{
    string512 buf;

    switch (cmd.kind)
    {
    case RpCommandKind::LocalChat:
    {
        const xr_string tagged = FormatPlayerTag(profile);
        BroadcastRpRadius(sender, tagged.c_str(), cmd.args.c_str(), m_rp_cfg.ic_chat_radius_m, 0);
        return;
    }

    case RpCommandKind::Me:
        if (cmd.args.empty())
            return;
        xr_sprintf(buf, "* %s %s", profile.callsign.c_str(), cmd.args.c_str());
        BroadcastRpRadius(sender, "[ME]", buf, m_rp_cfg.me_do_radius_m, 2);
        return;

    case RpCommandKind::Do:
        if (cmd.args.empty())
            return;
        xr_sprintf(buf, "%s (( %s ))", cmd.args.c_str(), profile.callsign.c_str());
        BroadcastRpRadius(sender, "[DO]", buf, m_rp_cfg.me_do_radius_m, 2);
        return;

    case RpCommandKind::OOC:
        if (!m_rp_cfg.ooc_enabled)
        {
            SendRpChat(sender->ID, "[RP]", "OOC chat is disabled on this server.", 2);
            return;
        }
        if (cmd.args.empty())
            return;
        xr_sprintf(buf, "(( %s: %s ))", profile.callsign.c_str(), cmd.args.c_str());
        BroadcastRpGlobal("[OOC]", buf, 2);
        return;

    case RpCommandKind::Radio:
        if (!m_rp_cfg.radio_enabled)
        {
            SendRpChat(sender->ID, "[RP]", "Radio is disabled.", 2);
            return;
        }
        if (cmd.args.empty())
            return;
        xr_sprintf(buf, "[RADIO] %s", profile.callsign.c_str());
        BroadcastRpGlobal(buf, cmd.args.c_str(), 1);
        return;

    case RpCommandKind::FactionRadio:
        if (!m_rp_cfg.radio_enabled)
        {
            SendRpChat(sender->ID, "[RP]", "Faction radio is disabled.", 2);
            return;
        }
        if (cmd.args.empty())
            return;
        BroadcastRpFaction(sender, profile, cmd.args.c_str());
        return;

    case RpCommandKind::Pos:
    {
        Fvector pos{};
        if (TryGetClientPos(sender, pos))
        {
            xr_sprintf(buf, "Level: %s | Pos: %.2f, %.2f, %.2f | SafeZone: %s",
                Level().name().c_str() ? Level().name().c_str() : "?",
                pos.x, pos.y, pos.z,
                IsInsideSafeZone(pos) ? "yes" : "no");
            SendRpChat(sender->ID, "[RP]", buf, 2);
        }
        return;
    }

    case RpCommandKind::Who:
    {
        xr_string line = "Online:";
        u32 cnt = 0;
        auto lister = [&](IClient* client)
        {
            xrClientData* cl = static_cast<xrClientData*>(client);
            if (!cl || !cl->ps)
                return;
            if (GEnv.isDedicatedServer && cl == m_server->GetServerClient())
                return;
            const RpPlayerProfile* prof = GetActiveProfile(cl->ID);
            const RpFactionConfig* fc = prof ? FindFaction(prof->faction.c_str()) : nullptr;
            string128 item;
            xr_sprintf(item, " %s%s", fc ? fc->short_tag.c_str() : "",
                cl->ps->getName() ? cl->ps->getName() : "?");
            if (line.size() + xr_strlen(item) < 220)
                line += item;
            ++cnt;
        };
        m_server->ForEachClientDo(lister);
        xr_sprintf(buf, "%s (%u)", line.c_str(), cnt);
        SendRpChat(sender->ID, "[RP]", buf, 2);
        return;
    }

    case RpCommandKind::Faction:
    {
        if (cmd.args.empty())
        {
            xr_string list;
            for (const auto& [fid, fcfg] : m_factions)
            {
                if (!list.empty())
                    list += ", ";
                list += fid;
            }
            const xr_string msg = RpFormatMsg(
                RpMsg("faction_list", "Factions: {list} | Use: /faction <id>"),
                {{"{list}", list.c_str()}});
            SendRpChat(sender->ID, "[RP]", msg.c_str(), 2);
            return;
        }
        DoSetFaction(sender, profile, cmd.args.c_str());
        return;
    }

    case RpCommandKind::Shop:
    {
        xr_string cat = "all";
        s32 page = 1;
        if (!cmd.args.empty())
        {
            string64 tok;
            if (std::sscanf(cmd.args.c_str(), "%63s", tok) == 1)
            {
                if (std::isdigit(static_cast<unsigned char>(tok[0])))
                    page = std::max(1, std::atoi(tok));
                else
                    cat = ToLowerCopy(tok);
            }
            string64 tok2;
            if (std::sscanf(cmd.args.c_str(), "%*s %63s", tok2) == 1 && std::isdigit(static_cast<unsigned char>(tok2[0])))
                page = std::max(1, std::atoi(tok2));
        }
        xr_vector<const RpTraderItem*> matches;
        for (const auto& [k, item] : m_trader_items)
        {
            if (MatchesShopCategory(k, cat))
                matches.push_back(&item);
        }
        if (matches.empty())
        {
            SendRpChat(sender->ID, "[TRADER]", RpMsg("shop_empty", "Nothing found. Categories: wpn, ammo, med, outfit, food, art"), 2);
            return;
        }
        constexpr size_t perPage = 4;
        const size_t totalPages = (matches.size() + perPage - 1) / perPage;
        const size_t curPage = std::min(static_cast<size_t>(page), totalPages);
        const size_t start = (curPage - 1) * perPage;
        const size_t end = std::min(start + perPage, matches.size());
        xr_sprintf(buf, "[%s] %u/%u | /buy <id> | /sell <id> | cat: wpn/ammo/med/outfit/food/art",
            cat.c_str(), static_cast<u32>(curPage), static_cast<u32>(totalPages));
        SendRpChat(sender->ID, "[TRADER]", buf, 2);
        for (size_t i = start; i < end; ++i)
        {
            const RpTraderItem* it = matches[i];
            xr_sprintf(buf, "%s: buy %d RU / sell %d RU", it->section.c_str(), it->buy_price, it->sell_price);
            SendRpChat(sender->ID, "[TRADER]", buf, 2);
        }
        return;
    }

    case RpCommandKind::Roll:
    {
        const s32 maxVal = cmd.args.empty() ? 100 : std::atoi(cmd.args.c_str());
        DoRoll(sender, profile, maxVal);
        return;
    }

    case RpCommandKind::Try:
    {
        DoTry(sender, profile, cmd.args.c_str());
        return;
    }

    case RpCommandKind::Help:
        SendRpChat(sender->ID, "[RP]",
            RpMsg("help_player", "IC | /me | /do | /try | /roll | /ooc | /r | /fr | /faction | /shop | /buy | /sell | /pay | /who | /stats | /pos"), 2);
        if (IsClientAdmin(sender))
            SendRpChat(sender->ID, "[ADMIN]",
                RpMsg("help_admin", "/tp x y z | /goto | /bring | /give | /kit | /travel <map> | /setmoney | /setfaction | /heal | /save"), 1);
        return;

    case RpCommandKind::Stats:
        xr_sprintf(buf, "Callsign: %s | Faction: %s | Money: %d RU | Admin: %s",
            profile.callsign.c_str(), profile.faction.c_str(), sender->ps->money_for_round,
            IsClientAdmin(sender) ? "yes" : "no");
        SendRpChat(sender->ID, "[RP]", buf, 2);
        return;

    case RpCommandKind::Pay:
    {
        string128 targetName;
        s32 amount = 0;
        if (std::sscanf(cmd.args.c_str(), "%127s %d", targetName, &amount) != 2 || amount <= 0)
        {
            SendRpChat(sender->ID, "[RP]", "Usage: /pay <callsign> <positive_amount>", 2);
            return;
        }
        DoPayPlayer(sender, profile, targetName, amount);
        return;
    }

    case RpCommandKind::Buy:
        DoBuyItem(sender, cmd.args.c_str());
        return;

    case RpCommandKind::Sell:
        DoSellItem(sender, cmd.args.c_str());
        return;

    case RpCommandKind::AdminTeleport:
    case RpCommandKind::AdminGoto:
    case RpCommandKind::AdminBring:
    case RpCommandKind::AdminGive:
    case RpCommandKind::AdminKit:
    case RpCommandKind::AdminTravel:
    case RpCommandKind::AdminSetMoney:
    case RpCommandKind::AdminSetFaction:
    case RpCommandKind::AdminHeal:
    case RpCommandKind::AdminSave:
        if (!IsClientAdmin(sender))
        {
            SendRpChat(sender->ID, "[RP]", "Access denied (admin only).", 2);
            return;
        }
        break;

    default:
        SendRpChat(sender->ID, "[RP]", "Unknown command. Type /help.", 2);
        return;
    }

    // Admin commands
    if (cmd.kind == RpCommandKind::AdminSave)
    {
        SaveAllProfiles(true);
        SendRpChat(sender->ID, "[ADMIN]", "All RP profiles saved.", 1);
        return;
    }

    if (cmd.kind == RpCommandKind::AdminTeleport)
    {
        Fvector pos{};
        if (std::sscanf(cmd.args.c_str(), "%f %f %f", &pos.x, &pos.y, &pos.z) != 3)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /tp <x> <y> <z>", 1);
            return;
        }
        if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(sender->ps->GameID)))
        {
            actor->MoveActor(pos, actor->Direction());
            xr_sprintf(buf, "Teleported to %.1f %.1f %.1f", pos.x, pos.y, pos.z);
            SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        }
        return;
    }

    if (cmd.kind == RpCommandKind::AdminGoto)
    {
        string128 targetName;
        if (std::sscanf(cmd.args.c_str(), "%127s", targetName) != 1)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /goto <callsign>", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        Fvector pos{};
        if (!target || !TryGetClientPos(target, pos))
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(sender->ps->GameID)))
        {
            pos.x += 1.2f;
            actor->MoveActor(pos, actor->Direction());
            xr_sprintf(buf, "Teleported to %s.", targetName);
            SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        }
        return;
    }

    if (cmd.kind == RpCommandKind::AdminBring)
    {
        string128 targetName;
        if (std::sscanf(cmd.args.c_str(), "%127s", targetName) != 1)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /bring <callsign>", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        Fvector pos{};
        if (!target || !target->ps || !TryGetClientPos(sender, pos))
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(target->ps->GameID)))
        {
            pos.x += 1.2f;
            actor->MoveActor(pos, actor->Direction());
            xr_sprintf(buf, "Brought %s to you.", targetName);
            SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        }
        return;
    }

    if (cmd.kind == RpCommandKind::AdminGive)
    {
        string128 targetName, section;
        if (std::sscanf(cmd.args.c_str(), "%127s %127s", targetName, section) != 2)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /give <callsign> <section>", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        if (!target || !target->ps)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        if (!pSettings->section_exist(section))
        {
            SendRpChat(sender->ID, "[ADMIN]", "Unknown item section.", 1);
            return;
        }
        SpawnSimpleItemForActor(target->ps->GameID, section);
        xr_sprintf(buf, "Gave %s to %s.", section, targetName);
        SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        return;
    }

    if (cmd.kind == RpCommandKind::AdminKit)
    {
        string128 targetName;
        if (std::sscanf(cmd.args.c_str(), "%127s", targetName) != 1)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /kit <callsign>", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        if (!target || !target->owner || !target->ps)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        SpawnWeaponsForActor(target->owner, target->ps);
        xr_sprintf(buf, "Issued starter kit to %s.", targetName);
        SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        return;
    }

    if (cmd.kind == RpCommandKind::AdminTravel)
    {
        string128 rawMap;
        if (std::sscanf(cmd.args.c_str(), "%127s", rawMap) != 1)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /travel <cordon|garbage|bar|marsh|zaton|jupiter|pripyat|level>", 1);
            return;
        }
        DoAdminTravel(sender, rawMap);
        return;
    }

    if (cmd.kind == RpCommandKind::AdminSetMoney)
    {
        string128 targetName;
        s32 amount = 0;
        if (std::sscanf(cmd.args.c_str(), "%127s %d", targetName, &amount) != 2 || amount < 0)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /setmoney <callsign> <amount>", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        if (!target || !target->ps)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        target->ps->money_for_round = amount;
        SavePlayerProfile(target, true);
        signal_Syncronize();
        xr_sprintf(buf, "Set %s money to %d RU.", targetName, amount);
        SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        return;
    }

    if (cmd.kind == RpCommandKind::AdminSetFaction)
    {
        string128 targetName, factionId;
        if (std::sscanf(cmd.args.c_str(), "%127s %127s", targetName, factionId) != 2)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /setfaction <callsign> <faction>", 1);
            return;
        }
        if (!FindFaction(factionId))
        {
            SendRpChat(sender->ID, "[ADMIN]", "Unknown faction id.", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        RpPlayerProfile* targetProf = target ? GetActiveProfile(target->ID) : nullptr;
        if (!target || !targetProf)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        targetProf->faction = factionId;
        SavePlayerProfile(target, true);
        xr_sprintf(buf, "Set %s faction to %s.", targetName, factionId);
        SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        SendRpChat(target->ID, "[RP]", buf, 2);
        return;
    }

    if (cmd.kind == RpCommandKind::AdminHeal)
    {
        string128 targetName;
        if (std::sscanf(cmd.args.c_str(), "%127s", targetName) != 1)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Usage: /heal <callsign>", 1);
            return;
        }
        xrClientData* target = FindClientByCallsign(targetName);
        if (!target || !target->ps)
        {
            SendRpChat(sender->ID, "[ADMIN]", "Player not found.", 1);
            return;
        }
        if (CActor* actor = smart_cast<CActor*>(Level().Objects.net_Find(target->ps->GameID)))
        {
            if (actor->g_Alive())
                actor->SetfHealth(actor->GetMaxHealth());
            xr_sprintf(buf, "Healed %s.", targetName);
            SendRpChat(sender->ID, "[ADMIN]", buf, 1);
        }
    }
}
