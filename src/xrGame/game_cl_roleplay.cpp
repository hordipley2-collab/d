#include "StdAfx.h"
#include "game_cl_roleplay.h"

#include "Actor.h"
#include "Level.h"
#include "UIGameDM.h"
#include "ui/UIActorMenu.h"
#include "xrEngine/xr_level_controller.h"

game_cl_Roleplay::game_cl_Roleplay()
{
    m_bBuyEnabled = FALSE;
    m_bSkinSelected = TRUE;
    m_bSpectatorSelected = FALSE;
    m_bFirstRun = FALSE;
}

void game_cl_Roleplay::Init()
{
    LoadTeamData("deathmatch_team0");
    m_bBuyEnabled = FALSE;
    m_bSkinSelected = TRUE;
    m_bSpectatorSelected = FALSE;
    m_bFirstRun = FALSE;
    Msg("* [RP] Client initialized (open-world RP HUD active, /help for commands)");
    FlushLog();
}

void game_cl_Roleplay::OnConnected()
{
    Msg("* [RP-CL] OnConnected enter");
    FlushLog();
    inherited::OnConnected();
    Msg("* [RP-CL] OnConnected exit (ui=%p, local_player=%p)", CurrentGameUI(), local_player);
    FlushLog();
}

void game_cl_Roleplay::shedule_Update(u32 dt)
{
    static u32 s_traceFrames = 0;
    const bool trace = (s_traceFrames < 3);
    if (trace)
    {
        Msg("* [RP-CL] shedule_Update #%u enter (dt=%u, local=%p, ui=%p)",
            s_traceFrames, dt, local_player, CurrentGameUI());
        FlushLog();
    }
    // Skip game_cl_Deathmatch::shedule_Update so no DM timers, warm-up, fraglimit,
    // spectator prompts, or skin-select popups are displayed.
    game_cl_mp::shedule_Update(dt);

    if (GEnv.isDedicatedServer)
        return;

    if (CUIGameDM* ui = smart_cast<CUIGameDM*>(CurrentGameUI()))
    {
        ui->HideDeathmatchHUD();
        if (local_player)
        {
            string32 moneyBuf;
            xr_sprintf(moneyBuf, "%d RU", local_player->money_for_round);
            ui->ChangeTotalMoneyIndicator(moneyBuf);
        }
    }
    if (trace)
    {
        Msg("* [RP-CL] shedule_Update #%u exit", s_traceFrames);
        FlushLog();
        ++s_traceFrames;
    }
}

bool game_cl_Roleplay::OnKeyboardPress(int key)
{
    // Block Deathmatch scoreboard, buy menu, and skin menu.
    if (key == kSCORES || key == kBUY || key == kSKIN)
        return true;

    if (key == kINVENTORY)
    {
        if (Level().CurrentControlEntity() && smart_cast<CActor*>(Level().CurrentControlEntity()))
        {
            if (CUIGameDM* ui = smart_cast<CUIGameDM*>(CurrentGameUI()))
            {
                if (ui->GetActorMenu().IsShown())
                    ui->HideActorMenu();
                else if (CanCallInventoryMenu())
                    ui->ShowActorMenu();
                return true;
            }
        }
        return true;
    }

    return game_cl_mp::OnKeyboardPress(key);
}

bool game_cl_Roleplay::OnKeyboardRelease(int key)
{
    if (key == kSCORES)
        return true;
    return game_cl_GameState::OnKeyboardRelease(key);
}
