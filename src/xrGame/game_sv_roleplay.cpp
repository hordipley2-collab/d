#include "StdAfx.h"
#include "game_sv_roleplay.h"

#include "Actor.h"
#include "Level.h"
#include "xrServer.h"
#include "xrServerEntities/xrMessages.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrNetServer/NET_Messages.h"

#include <cctype>
#include <cstdlib>
#include <cstdio>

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
    Msg("* [RP] Player connected & spawned: %s", cl->ps->getName() ? cl->ps->getName() : "?");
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
                    SendRpChat(hitterCl->ID, "[RP]", "Safe zone: PvP is disabled here.", 2);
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
                    inside ? "Entered safe zone (PvP disabled)." : "Left safe zone (PvP enabled).", 2);
            }
        };
        m_server->ForEachClientDo(checker);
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

    string256 welcome;
    xr_sprintf(welcome, "Welcome to %s! Faction: %s | Money: %d RU | /help for commands",
        m_rp_cfg.server_name.c_str(), profile.faction.c_str(), profile.money);
    SendRpChat(id_who, "[RP]", welcome, 2);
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
    m_last_safezone_state.erase(id_who.value());
    inherited::OnPlayerDisconnect(id_who, Name, GameID);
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
    string128 tag;
    xr_sprintf(tag, "[RADIO]%s %s", fc ? fc->short_tag.c_str() : "", senderProfile.callsign.c_str());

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
        BroadcastRpRadius(sender, profile.callsign.c_str(), cmd.args.c_str(), m_rp_cfg.ic_chat_radius_m, 0);
        return;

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

    case RpCommandKind::Help:
        SendRpChat(sender->ID, "[RP]",
            "Chat: IC | /me | /do | /ooc | /r | /fr || /who | /stats | /pos | /pay | /buy | /sell", 2);
        if (IsClientAdmin(sender))
            SendRpChat(sender->ID, "[ADMIN]",
                "Admin: /tp x y z | /goto | /bring | /give | /setmoney | /setfaction | /heal | /save", 1);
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
        return;
    }

    case RpCommandKind::Buy:
    {
        const auto it = m_trader_items.find(cmd.args);
        if (it == m_trader_items.end())
        {
            SendRpChat(sender->ID, "[TRADER]", "Item not sold. Check rp_economy.ltx section name.", 2);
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
        return;
    }

    case RpCommandKind::Sell:
    {
        const auto it = m_trader_items.find(cmd.args);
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
        return;
    }

    case RpCommandKind::AdminTeleport:
    case RpCommandKind::AdminGoto:
    case RpCommandKind::AdminBring:
    case RpCommandKind::AdminGive:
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
