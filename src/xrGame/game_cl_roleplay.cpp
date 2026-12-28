#include "StdAfx.h"
#include "game_cl_roleplay.h"

game_cl_Roleplay::game_cl_Roleplay()
{
    m_bBuyEnabled = FALSE;
}

void game_cl_Roleplay::Init()
{
    inherited::Init();
    Msg("* [RP] Client initialized (use chat /help for RP commands)");
}
