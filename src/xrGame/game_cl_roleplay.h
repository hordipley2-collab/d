#pragma once

#include "game_cl_deathmatch.h"
#include "rp_persistence.h"

class CUIRpMenuWnd;

struct RpOnlinePlayerInfo
{
    xr_string name;
    xr_string tag;
    s32 money = 0;
};

struct RpClientState
{
    xr_string faction_id = "loner";
    xr_string faction_tag = "[LN]";
    xr_string faction_name = "Loner";
    xr_string level_name;
    bool is_admin = false;
    bool in_safe_zone = false;
    bool near_trader = false;
    float trader_dist_m = 9999.0f;
    bool synced = false;
    xr_vector<RpOnlinePlayerInfo> online;
};

class game_cl_Roleplay : public game_cl_Deathmatch
{
    using inherited = game_cl_Deathmatch;

    CUIRpMenuWnd* m_rp_menu = nullptr;
    RpClientState m_rp_state;
    xr_map<xr_string, xr_string> m_ui_strings;
    xr_map<xr_string, RpFactionConfig> m_factions;
    xr_map<xr_string, RpTraderItem> m_trader_items;
    bool m_prev_f2 = false;
    bool m_prev_f3 = false;
    bool m_prev_f4 = false;
    bool m_auto_opened_faction = false;

protected:
    BOOL CanCallBuyMenu() override { return FALSE; }
    BOOL CanCallSkinMenu() override { return FALSE; }
    bool CanBeReady() override { return true; }
    bool OnKeyboardPress(int key) override;
    bool OnKeyboardRelease(int key) override;
    void shedule_Update(u32 dt) override;
    void TranslateGameMessage(u32 msg, NET_Packet& P) override;

public:
    game_cl_Roleplay();
    ~game_cl_Roleplay() override;

    void Init() override;
    void OnConnected() override;
    void LoadSndMessages() override {}
    void OnRender() override;
    bool IsEnemy(game_PlayerState*) override { return false; }
    bool IsEnemy(CEntityAlive*, CEntityAlive*) override { return false; }
    void OnSkinMenu_Ok() override {}
    void OnSkinMenu_Cancel() override {}
    void OnSkinMenuBack() override {}
    void OnGameRoundStarted() override {}
    void OnRankChanged(u8) override {}
    void PlayRankChangesSndMessage() override {}
    void SetScore() override {}

    void OpenMenuTab(int tab);
    void SendRpActionEmpty(RpNetAction action);
    void SendRpActionStr(RpNetAction action, pcstr arg);
    void SendRpActionStrInt(RpNetAction action, pcstr arg, s32 val);
    void SendRpActionStrStr(RpNetAction action, pcstr arg1, pcstr arg2);
    void SendRpActionInt(RpNetAction action, s32 val);

    const RpClientState& GetRpState() const { return m_rp_state; }
    game_PlayerState* GetLocalPlayer() const { return local_player; }
    pcstr UiStr(pcstr key, pcstr fallback) const;
    const xr_map<xr_string, RpFactionConfig>& GetFactions() const { return m_factions; }
    const xr_map<xr_string, RpTraderItem>& GetTraderItems() const { return m_trader_items; }
};
