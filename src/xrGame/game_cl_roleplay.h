#pragma once

#include "game_cl_deathmatch.h"

class game_cl_Roleplay : public game_cl_Deathmatch
{
    using inherited = game_cl_Deathmatch;

protected:
    BOOL CanCallBuyMenu() override { return FALSE; }
    BOOL CanCallSkinMenu() override { return FALSE; }
    bool CanBeReady() override { return true; }
    bool OnKeyboardPress(int key) override;
    bool OnKeyboardRelease(int key) override;
    void shedule_Update(u32 dt) override;

public:
    game_cl_Roleplay();
    ~game_cl_Roleplay() override = default;

    void Init() override;
    void OnConnected() override;
    void LoadSndMessages() override {}
    void OnRender() override {}
    bool IsEnemy(game_PlayerState*) override { return false; }
    bool IsEnemy(CEntityAlive*, CEntityAlive*) override { return false; }
    void OnSkinMenu_Ok() override {}
    void OnSkinMenu_Cancel() override {}
    void OnSkinMenuBack() override {}
    void OnGameRoundStarted() override {}
    void OnRankChanged(u8) override {}
    void PlayRankChangesSndMessage() override {}
    void SetScore() override {}
};
