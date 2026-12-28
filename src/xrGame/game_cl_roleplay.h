#pragma once

#include "game_cl_deathmatch.h"

class game_cl_Roleplay : public game_cl_Deathmatch
{
    using inherited = game_cl_Deathmatch;

protected:
    BOOL CanCallBuyMenu() override { return FALSE; }

public:
    game_cl_Roleplay();
    ~game_cl_Roleplay() override = default;

    void Init() override;
};
