#pragma once

#include "game_sv_deathmatch.h"
#include "rp_persistence.h"

class game_sv_Roleplay : public game_sv_Deathmatch
{
    using inherited = game_sv_Deathmatch;

protected:
    RpServerConfig m_rp_cfg;
    xr_map<xr_string, RpFactionConfig> m_factions;
    xr_map<xr_string, RpTraderItem> m_trader_items;
    xr_map<xr_string, RpLocationConfig> m_locations;
    xr_map<xr_string, xr_string> m_messages;
    CRpIniStorage m_storage;
    xr_map<u32, RpPlayerProfile> m_active_profiles; // keyed by ClientID::value()
    xr_map<u32, u32> m_last_safezone_msg_ms;
    xr_map<u32, u32> m_last_faction_change_ms;
    xr_map<u32, bool> m_last_safezone_state;
    xr_map<u32, bool> m_new_player_flags;
    u32 m_last_safezone_check_ms = 0;
    u32 m_last_sync_ms = 0;
    u32 m_last_autosave_ms = 0;

    bool checkForTimeLimit() override { return false; }
    bool checkForFragLimit() override { return false; }
    bool checkForRoundEnd() override { return false; }
    bool checkForRoundStart() override;

    xr_string GetPlayerUid(const xrClientData* cl) const;
    RpPlayerProfile* GetActiveProfile(ClientID id);
    const RpPlayerProfile* GetActiveProfile(ClientID id) const;
    const RpFactionConfig* FindFaction(pcstr factionId) const;
    const RpLocationConfig* FindLocation(pcstr levelName) const;
    pcstr RpMsg(pcstr key, pcstr fallback) const;
    xr_string FormatPlayerTag(const RpPlayerProfile& profile) const;
    xr_string ResolveLevelAlias(pcstr raw) const;
    bool IsNearCurrentTrader(const xrClientData* cl, float& outDistM) const;
    bool IsClientAdmin(const xrClientData* cl) const;
    xrClientData* FindClientByCallsign(pcstr callsign) const;
    xrClientData* FindClientByPlayerState(const game_PlayerState* ps_who) const;
    bool TryGetClientPos(const xrClientData* cl, Fvector& outPos) const;

    void SavePlayerProfile(xrClientData* cl, bool flushNow);
    void SaveAllProfiles(bool flushNow);
    bool IsInsideSafeZone(const Fvector& pos) const;
    void SpawnSimpleItemForActor(u16 actorId, pcstr section);
    void SendRpChat(ClientID targetId, pcstr sender, pcstr text, s16 colorIdx = 0);
    void BroadcastRpRadius(const xrClientData* sender, pcstr senderName, pcstr text, float radiusM, s16 colorIdx);
    void BroadcastRpFaction(const xrClientData* sender, const RpPlayerProfile& senderProfile, pcstr text);
    void BroadcastRpGlobal(pcstr senderName, pcstr text, s16 colorIdx);

    void SendRpSync(ClientID targetId, bool firstJoin = false);
    void BroadcastRpSyncAll();
    void HandleRpAction(NET_Packet& P, xrClientData* sender);
    void DoSetFaction(xrClientData* sender, RpPlayerProfile& profile, pcstr factionId);
    void DoBuyItem(xrClientData* sender, pcstr section);
    void DoSellItem(xrClientData* sender, pcstr section);
    void DoPayPlayer(xrClientData* sender, RpPlayerProfile& profile, pcstr targetName, s32 amount);
    void DoRoll(xrClientData* sender, const RpPlayerProfile& profile, s32 maxVal);
    void DoTry(xrClientData* sender, const RpPlayerProfile& profile, pcstr action);
    void DoAdminTravel(xrClientData* sender, pcstr rawMap);
    void DoAdminWeather(xrClientData* sender, pcstr weatherName);
    void HandlePlayerCommand(xrClientData* sender, RpPlayerProfile& profile, const RpParsedCommand& cmd);

public:
    game_sv_Roleplay();
    ~game_sv_Roleplay() override;

    LPCSTR type_name() const override { return "roleplay"; }
    void Create(shared_str& options) override;
    void Update() override;
    void OnRoundStart() override;
    bool custom_sls_default() override { return true; }
    void sls_default() override;
    void assign_RP(CSE_Abstract* E, game_PlayerState* ps_who) override;

    void OnPlayerConnect(ClientID id_who) override;
    void OnPlayerConnectFinished(ClientID id_who) override;
    void OnPlayerDisconnect(ClientID id_who, pstr Name, u16 GameID) override;
    void OnPlayerHitPlayer(u16 id_hitter, u16 id_hitted, NET_Packet& P) override;
    void OnEvent(NET_Packet& P, u16 type, u32 time, ClientID sender) override;
    void OnGiveBonus(KILL_RES, game_PlayerState*, game_PlayerState*, KILL_TYPE, SPECIAL_KILL_TYPE, CSE_Abstract*) override {}
    void Money_SetStart(ClientID id_who) override;
    void SpawnWeaponsForActor(CSE_Abstract* pE, game_PlayerState* ps) override;
    BOOL CanHaveFriendlyFire() override { return TRUE; }
    BOOL IsAnomaliesEnabled() override { return FALSE; }
    BOOL IsDamageBlockIndEnabled() override { return FALSE; }
    u32 GetWarmUpTime() override { return 0; }
    u32 GetDMBLimit() override { return 0; }
    u32 GetForceRespawn() override { return m_rp_cfg.respawn_delay_s; }

    void HandleChatMessage(NET_Packet* P, xrClientData* sender);
};
