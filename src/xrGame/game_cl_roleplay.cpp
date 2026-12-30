#include "StdAfx.h"
#include "game_cl_roleplay.h"

#include "Actor.h"
#include "GameObject.h"
#include "Level.h"
#include "UIGameDM.h"
#include "ui/UIActorMenu.h"
#include "ui/UIDialogWnd.h"
#include "xrUICore/Static/UIStatic.h"
#include "xrUICore/Buttons/UIButton.h"
#include "xrUICore/ListBox/UIListBox.h"
#include "xrUICore/ListBox/UIListBoxItem.h"
#include "xrUICore/ui_base.h"
#include "xrUICore/FontManager/FontManager.h"
#include "xrEngine/GameFont.h"
#include "xrEngine/xr_input.h"
#include "xrEngine/xr_level_controller.h"
#include "xrEngine/XR_IOConsole.h"
#include "xrServerEntities/xrMessages.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr u32 kBgDark = color_argb(230, 16, 20, 18);
constexpr u32 kBgHeader = color_argb(245, 26, 33, 28);
constexpr u32 kBgList = color_argb(210, 10, 13, 11);
constexpr u32 kBorderGold = color_argb(220, 198, 156, 68);
constexpr u32 kBtnNormal = color_argb(225, 38, 46, 40);
constexpr u32 kBtnActive = color_argb(245, 110, 88, 36);
constexpr u32 kBtnHover = color_argb(245, 62, 76, 64);
constexpr u32 kBtnAccent = color_argb(240, 82, 110, 56);
constexpr u32 kBtnDanger = color_argb(235, 120, 48, 42);
constexpr u32 kTextLight = color_argb(255, 238, 235, 222);
constexpr u32 kTextMuted = color_argb(255, 175, 180, 168);
constexpr u32 kTextGold = color_argb(255, 240, 200, 95);
constexpr u32 kTextGreen = color_argb(255, 110, 225, 120);
constexpr u32 kTextRed = color_argb(255, 240, 110, 90);

bool MatchCategory(const xr_string& section, int cat)
{
    switch (cat)
    {
    case 0: return section.find("wpn_") == 0;
    case 1: return section.find("ammo_") == 0;
    case 2:
        return section.find("medkit") != xr_string::npos || section.find("bandage") != xr_string::npos ||
            section.find("antirad") != xr_string::npos || section.find("drug_") == 0;
    case 3:
        return section.find("outfit") != xr_string::npos || section.find("helm_") == 0 ||
            section.find("exo") != xr_string::npos;
    case 4:
        return section.find("bread") != xr_string::npos || section.find("kolbasa") != xr_string::npos ||
            section.find("conserva") != xr_string::npos || section.find("vodka") != xr_string::npos ||
            section.find("energy") != xr_string::npos || section.find("water") != xr_string::npos;
    case 5: return section.find("af_") == 0;
    default: return true;
    }
}

CGameFont* GetRpFontSmall()
{
    if (UI().Font().pFontLetterica16Russian)
        return UI().Font().pFontLetterica16Russian;
    return UI().Font().pFontMedium;
}

CGameFont* GetRpFontBig()
{
    if (UI().Font().pFontLetterica18Russian)
        return UI().Font().pFontLetterica18Russian;
    if (UI().Font().pFontGraffiti19Russian)
        return UI().Font().pFontGraffiti19Russian;
    return UI().Font().pFontMedium;
}

CUIStatic* MakePanel(CUIWindow* parent, pcstr name, float x, float y, float w, float h, u32 color)
{
    CUIStatic* s = xr_new<CUIStatic>(name);
    s->SetAutoDelete(true);
    s->SetWndPos({x, y});
    s->SetWndSize({w, h});
    s->InitTexture("ui\\ui_rp_white", false);
    s->SetTextureColor(color);
    s->SetStretchTexture(true);
    parent->AttachChild(s);
    return s;
}

CUIStatic* MakeLabel(CUIWindow* parent, pcstr name, float x, float y, float w, float h, pcstr text, u32 color, bool big = false)
{
    CUIStatic* s = xr_new<CUIStatic>(name);
    s->SetAutoDelete(true);
    s->SetWndPos({x, y});
    s->SetWndSize({w, h});
    s->SetFont(big ? GetRpFontBig() : GetRpFontSmall());
    s->SetTextColor(color);
    s->SetTextComplexMode(true);
    s->SetText(text ? text : "");
    parent->AttachChild(s);
    return s;
}

CUIButton* MakeBtn(CUIWindow* parent, CUIWindow* target, float x, float y, float w, float h, pcstr text, u32 bg = kBtnNormal)
{
    CUIButton* b = xr_new<CUIButton>();
    b->SetAutoDelete(true);
    b->SetWndPos({x, y});
    b->SetWndSize({w, h});
    b->InitTexture("ui\\ui_rp_white", false);
    b->SetTextureColor(bg);
    b->SetStretchTexture(true);
    b->SetFont(GetRpFontSmall());
    b->SetTextColor(kTextLight);
    b->SetTextAlignment(CGameFont::alCenter);
    b->SetVTextAlignment(valCenter);
    b->SetText(text ? text : "");
    b->SetMessageTarget(target);
    parent->AttachChild(b);
    return b;
}
} // namespace

class CUIRpMenuWnd final : public CUIDialogWnd
{
    game_cl_Roleplay* m_owner = nullptr;
    int m_tab = 0; // 0 = factions, 1 = shop, 2 = pda/admin
    int m_shop_cat = 0;

    CUIStatic* m_bg = nullptr;
    CUIStatic* m_header = nullptr;
    CUIStatic* m_title = nullptr;
    CUIStatic* m_balance = nullptr;

    CUIButton* m_tab_btns[3]{};
    CUIButton* m_btn_close = nullptr;

    // Tab 0: Factions
    CUIWindow* m_page_factions = nullptr;
    CUIListBox* m_faction_list = nullptr;
    CUIStatic* m_faction_info = nullptr;
    CUIButton* m_btn_join_faction = nullptr;
    xr_vector<xr_string> m_faction_ids;

    // Tab 1: Trader Shop
    CUIWindow* m_page_shop = nullptr;
    CUIButton* m_cat_btns[6]{};
    CUIListBox* m_shop_list = nullptr;
    CUIStatic* m_shop_info = nullptr;
    CUIButton* m_btn_buy = nullptr;
    CUIButton* m_btn_sell = nullptr;
    xr_vector<xr_string> m_shop_sections;

    // Tab 2: PDA / Online / Admin
    CUIWindow* m_page_pda = nullptr;
    CUIStatic* m_pda_profile = nullptr;
    CUIListBox* m_online_list = nullptr;
    xr_vector<xr_string> m_online_names;
    CUIButton* m_btn_pay100 = nullptr;
    CUIButton* m_btn_pay500 = nullptr;
    CUIButton* m_btn_roll = nullptr;
    CUIButton* m_btn_refresh = nullptr;

    // Admin block on Tab 2
    CUIWindow* m_admin_panel = nullptr;
    CUIButton* m_btn_map[5]{};
    CUIButton* m_btn_w[3]{};
    CUIButton* m_btn_goto = nullptr;
    CUIButton* m_btn_bring = nullptr;
    CUIButton* m_btn_heal = nullptr;
    CUIButton* m_btn_give_ak = nullptr;
    CUIButton* m_btn_save = nullptr;

    xr_vector<std::pair<CUIButton*, u32>> m_btn_base_colors;

    void TrackBtn(CUIButton* b, u32 baseCol) { m_btn_base_colors.push_back({b, baseCol}); }

    pcstr S(pcstr k, pcstr fb) const { return m_owner->UiStr(k, fb); }

public:
    explicit CUIRpMenuWnd(game_cl_Roleplay* owner)
        : CUIDialogWnd("CUIRpMenuWnd"), m_owner(owner)
    {
        m_bWorkInPause = false;
        SetWndPos({0.f, 0.f});
        SetWndSize({1024.f, 768.f});

        constexpr float px = 142.f, py = 104.f, pw = 740.f, ph = 540.f;
        MakePanel(this, "rp_border", px - 2.f, py - 2.f, pw + 4.f, ph + 4.f, kBorderGold);
        m_bg = MakePanel(this, "rp_bg", px, py, pw, ph, kBgDark);
        m_header = MakePanel(this, "rp_hdr", px, py, pw, 42.f, kBgHeader);
        m_title = MakeLabel(this, "rp_title", px + 14.f, py + 11.f, 340.f, 24.f, S("title", "OPENXRAY RP"), kTextGold, true);
        m_balance = MakeLabel(this, "rp_bal", px + 480.f, py + 12.f, 200.f, 24.f, "0 RU", kTextGreen, true);

        m_btn_close = MakeBtn(this, this, px + pw - 36.f, py + 7.f, 28.f, 28.f, "X", kBtnDanger);
        TrackBtn(m_btn_close, kBtnDanger);

        // Tab bar
        const float ty = py + 50.f;
        m_tab_btns[0] = MakeBtn(this, this, px + 14.f, ty, 224.f, 30.f, S("tab_factions", "Factions [F2]"));
        m_tab_btns[1] = MakeBtn(this, this, px + 248.f, ty, 224.f, 30.f, S("tab_shop", "Trader [F3]"));
        m_tab_btns[2] = MakeBtn(this, this, px + 482.f, ty, 244.f, 30.f, S("tab_pda", "PDA / Admin [F4]"));
        for (int i = 0; i < 3; ++i) TrackBtn(m_tab_btns[i], kBtnNormal);

        const float cy = py + 92.f, ch = ph - 106.f;

        // ---- Page 0: Factions ----
        m_page_factions = xr_new<CUIWindow>("rp_page_factions");
        m_page_factions->SetAutoDelete(true);
        m_page_factions->SetWndPos({px + 14.f, cy});
        m_page_factions->SetWndSize({pw - 28.f, ch});
        AttachChild(m_page_factions);

        MakePanel(m_page_factions, "fac_list_bg", 0.f, 0.f, 290.f, ch - 46.f, kBgList);
        m_faction_list = xr_new<CUIListBox>();
        m_faction_list->SetAutoDelete(true);
        m_faction_list->SetWndPos({6.f, 6.f});
        m_faction_list->SetWndSize({278.f, ch - 58.f});
        m_faction_list->InitScrollView();
        m_faction_list->SetImmediateSelection(true);
        m_faction_list->SetItemHeight(28.f);
        m_faction_list->SetFont(GetRpFontBig());
        m_faction_list->SetTextColor(kTextLight);
        m_page_factions->AttachChild(m_faction_list);

        MakePanel(m_page_factions, "fac_info_bg", 306.f, 0.f, 406.f, ch - 96.f, kBgList);
        m_faction_info = MakeLabel(m_page_factions, "fac_info", 322.f, 16.f, 374.f, ch - 128.f, "", kTextLight, true);
        m_btn_join_faction = MakeBtn(m_page_factions, this, 306.f, ch - 82.f, 406.f, 44.f, S("btn_join", "JOIN FACTION"), kBtnAccent);
        TrackBtn(m_btn_join_faction, kBtnAccent);
        MakeLabel(m_page_factions, "fac_hint", 0.f, ch - 34.f, 700.f, 28.f, S("hint_esc", "ESC / F2-F4 - close"), kTextMuted);

        // ---- Page 1: Shop ----
        m_page_shop = xr_new<CUIWindow>("rp_page_shop");
        m_page_shop->SetAutoDelete(true);
        m_page_shop->SetWndPos({px + 14.f, cy});
        m_page_shop->SetWndSize({pw - 28.f, ch});
        AttachChild(m_page_shop);

        const pcstr catKeys[6] = {"cat_wpn", "cat_ammo", "cat_med", "cat_outfit", "cat_food", "cat_art"};
        const pcstr catFb[6] = {"Weapons", "Ammo", "Meds", "Outfits", "Food", "Artefacts"};
        for (int i = 0; i < 6; ++i)
        {
            m_cat_btns[i] = MakeBtn(m_page_shop, this, i * 119.f, 0.f, 114.f, 28.f, S(catKeys[i], catFb[i]));
            TrackBtn(m_cat_btns[i], kBtnNormal);
        }

        MakePanel(m_page_shop, "shop_list_bg", 0.f, 38.f, 440.f, ch - 76.f, kBgList);
        m_shop_list = xr_new<CUIListBox>();
        m_shop_list->SetAutoDelete(true);
        m_shop_list->SetWndPos({6.f, 44.f});
        m_shop_list->SetWndSize({428.f, ch - 88.f});
        m_shop_list->InitScrollView();
        m_shop_list->SetImmediateSelection(true);
        m_shop_list->SetItemHeight(23.f);
        m_shop_list->SetFont(GetRpFontSmall());
        m_shop_list->SetTextColor(kTextLight);
        m_page_shop->AttachChild(m_shop_list);

        MakePanel(m_page_shop, "shop_info_bg", 454.f, 38.f, 258.f, ch - 186.f, kBgList);
        m_shop_info = MakeLabel(m_page_shop, "shop_info", 468.f, 52.f, 230.f, ch - 210.f, "", kTextLight, false);
        m_btn_buy = MakeBtn(m_page_shop, this, 454.f, ch - 134.f, 258.f, 42.f, S("btn_buy", "BUY"), kBtnAccent);
        m_btn_sell = MakeBtn(m_page_shop, this, 454.f, ch - 82.f, 258.f, 42.f, S("btn_sell", "SELL"), kBtnNormal);
        TrackBtn(m_btn_buy, kBtnAccent);
        TrackBtn(m_btn_sell, kBtnNormal);

        // ---- Page 2: PDA / Online / Admin ----
        m_page_pda = xr_new<CUIWindow>("rp_page_pda");
        m_page_pda->SetAutoDelete(true);
        m_page_pda->SetWndPos({px + 14.f, cy});
        m_page_pda->SetWndSize({pw - 28.f, ch});
        AttachChild(m_page_pda);

        MakePanel(m_page_pda, "pda_prof_bg", 0.f, 0.f, 340.f, 110.f, kBgList);
        m_pda_profile = MakeLabel(m_page_pda, "pda_prof", 12.f, 10.f, 316.f, 92.f, "", kTextLight, false);

        MakeLabel(m_page_pda, "pda_on_lbl", 0.f, 118.f, 340.f, 20.f, S("online_title", "Online players:"), kTextGold);
        MakePanel(m_page_pda, "pda_on_bg", 0.f, 140.f, 340.f, 180.f, kBgList);
        m_online_list = xr_new<CUIListBox>();
        m_online_list->SetAutoDelete(true);
        m_online_list->SetWndPos({6.f, 146.f});
        m_online_list->SetWndSize({328.f, 168.f});
        m_online_list->InitScrollView();
        m_online_list->SetImmediateSelection(true);
        m_online_list->SetItemHeight(22.f);
        m_online_list->SetFont(GetRpFontSmall());
        m_online_list->SetTextColor(kTextLight);
        m_page_pda->AttachChild(m_online_list);

        m_btn_pay100 = MakeBtn(m_page_pda, this, 0.f, 332.f, 165.f, 32.f, S("btn_pay100", "Pay 100 RU"));
        m_btn_pay500 = MakeBtn(m_page_pda, this, 175.f, 332.f, 165.f, 32.f, S("btn_pay500", "Pay 500 RU"));
        m_btn_roll = MakeBtn(m_page_pda, this, 0.f, 374.f, 165.f, 32.f, S("btn_roll", "Roll 1-100"));
        m_btn_refresh = MakeBtn(m_page_pda, this, 175.f, 374.f, 165.f, 32.f, S("btn_refresh", "Refresh"));
        TrackBtn(m_btn_pay100, kBtnNormal);
        TrackBtn(m_btn_pay500, kBtnNormal);
        TrackBtn(m_btn_roll, kBtnNormal);
        TrackBtn(m_btn_refresh, kBtnNormal);

        // Admin panel (right half of PDA page)
        m_admin_panel = xr_new<CUIWindow>("rp_admin_panel");
        m_admin_panel->SetAutoDelete(true);
        m_admin_panel->SetWndPos({356.f, 0.f});
        m_admin_panel->SetWndSize({356.f, ch - 12.f});
        m_page_pda->AttachChild(m_admin_panel);

        MakePanel(m_admin_panel, "adm_bg", 0.f, 0.f, 356.f, 406.f, kBgList);
        MakeLabel(m_admin_panel, "adm_title", 12.f, 10.f, 330.f, 22.f, S("admin_title", "ADMIN PANEL"), kTextGold, true);

        const pcstr mapKeys[5] = {"map_cordon", "map_garbage", "map_bar", "map_marsh", "map_zaton"};
        const pcstr mapFb[5] = {"Cordon", "Garbage", "Bar", "Marsh", "Zaton"};
        for (int i = 0; i < 5; ++i)
        {
            const float x = 12.f + (i % 3) * 112.f;
            const float y = 42.f + (i / 3) * 38.f;
            m_btn_map[i] = MakeBtn(m_admin_panel, this, x, y, 106.f, 30.f, S(mapKeys[i], mapFb[i]));
            TrackBtn(m_btn_map[i], kBtnNormal);
        }

        m_btn_w[0] = MakeBtn(m_admin_panel, this, 12.f, 130.f, 106.f, 30.f, S("w_vivid", "Vivid Day"));
        m_btn_w[1] = MakeBtn(m_admin_panel, this, 124.f, 130.f, 106.f, 30.f, S("w_storm", "Storm"));
        m_btn_w[2] = MakeBtn(m_admin_panel, this, 236.f, 130.f, 106.f, 30.f, S("w_fog", "Fog"));
        for (int i = 0; i < 3; ++i) TrackBtn(m_btn_w[i], kBtnNormal);

        m_btn_goto = MakeBtn(m_admin_panel, this, 12.f, 184.f, 162.f, 34.f, S("btn_goto", "Goto player"));
        m_btn_bring = MakeBtn(m_admin_panel, this, 180.f, 184.f, 162.f, 34.f, S("btn_bring", "Bring player"));
        m_btn_heal = MakeBtn(m_admin_panel, this, 12.f, 228.f, 162.f, 34.f, S("btn_heal", "Heal player"));
        m_btn_give_ak = MakeBtn(m_admin_panel, this, 180.f, 228.f, 162.f, 34.f, S("btn_give_ak", "Give AK-74"));
        m_btn_save = MakeBtn(m_admin_panel, this, 12.f, 276.f, 330.f, 36.f, S("btn_save", "Save all profiles"), kBtnAccent);
        TrackBtn(m_btn_goto, kBtnNormal);
        TrackBtn(m_btn_bring, kBtnNormal);
        TrackBtn(m_btn_heal, kBtnNormal);
        TrackBtn(m_btn_give_ak, kBtnNormal);
        TrackBtn(m_btn_save, kBtnAccent);

        PopulateFactions();
        PopulateShop();
        SetTab(0);
    }

    void PopulateFactions()
    {
        m_faction_list->Clear();
        m_faction_ids.clear();
        u32 idx = 0;
        for (const auto& [id, fc] : m_owner->GetFactions())
        {
            string128 row;
            xr_sprintf(row, "%s %s", fc.short_tag.c_str(), fc.display_name.c_str());
            if (CUIListBoxItem* it = m_faction_list->AddTextItem(row))
                it->SetTAG(idx);
            m_faction_ids.push_back(id);
            ++idx;
        }
        if (!m_faction_ids.empty())
            m_faction_list->SetSelectedIDX(0);
        UpdateFactionPreview();
    }

    void UpdateFactionPreview()
    {
        CUIListBoxItem* sel = m_faction_list->GetSelectedItem();
        if (!sel)
            return;
        const u32 idx = sel->GetTAG();
        if (idx >= m_faction_ids.size())
            return;
        const auto& facs = m_owner->GetFactions();
        const auto it = facs.find(m_faction_ids[idx]);
        if (it == facs.end())
            return;
        const RpFactionConfig& fc = it->second;
        string512 info;
        xr_sprintf(info, "%s %s\n\n%s: %s\n%s: %s\n%s: %s",
            fc.short_tag.c_str(), fc.display_name.c_str(),
            S("lbl_outfit", "Outfit"), fc.start_outfit.c_str(),
            S("lbl_weapon", "Weapon"), fc.start_weapon.c_str(),
            S("lbl_ammo", "Ammo"), fc.start_ammo_section.c_str());
        m_faction_info->SetText(info);
    }

    void PopulateShop()
    {
        m_shop_list->Clear();
        m_shop_sections.clear();
        u32 idx = 0;
        for (const auto& [sect, item] : m_owner->GetTraderItems())
        {
            if (!MatchCategory(sect, m_shop_cat))
                continue;
            string128 row;
            xr_sprintf(row, "%-24s  %d / %d RU", sect.c_str(), item.buy_price, item.sell_price);
            if (CUIListBoxItem* it = m_shop_list->AddTextItem(row))
                it->SetTAG(idx);
            m_shop_sections.push_back(sect);
            ++idx;
        }
        if (!m_shop_sections.empty())
            m_shop_list->SetSelectedIDX(0);
        UpdateShopPreview();
    }

    void UpdateShopPreview()
    {
        CUIListBoxItem* sel = m_shop_list->GetSelectedItem();
        if (!sel)
        {
            m_shop_info->SetText("");
            return;
        }
        const u32 idx = sel->GetTAG();
        if (idx >= m_shop_sections.size())
            return;
        const auto& items = m_owner->GetTraderItems();
        const auto it = items.find(m_shop_sections[idx]);
        if (it == items.end())
            return;
        string256 info;
        xr_sprintf(info, "%s\n\n%s: %d RU\n%s: %d RU",
            it->second.section.c_str(),
            S("lbl_buy", "Buy"), it->second.buy_price,
            S("lbl_sell", "Sell"), it->second.sell_price);
        m_shop_info->SetText(info);
    }

    void RefreshState()
    {
        const RpClientState& st = m_owner->GetRpState();
        s32 money = m_owner->GetLocalPlayer() ? m_owner->GetLocalPlayer()->money_for_round : 0;
        string64 btxt;
        xr_sprintf(btxt, "%d RU", money);
        m_balance->SetText(btxt);

        string512 pinfo;
        xr_sprintf(pinfo, "%s: %s\n%s: %s %s\n%s: %d RU\n%s: %s\n%s",
            S("lbl_callsign", "Callsign"),
            (m_owner->GetLocalPlayer() && m_owner->GetLocalPlayer()->getName()) ? m_owner->GetLocalPlayer()->getName() : "?",
            S("lbl_faction", "Faction"), st.faction_tag.c_str(), st.faction_name.c_str(),
            S("lbl_money", "Money"), money,
            S("lbl_level", "Level"), st.level_name.c_str(),
            st.in_safe_zone ? S("lbl_safe", "SAFE ZONE (PvP off)") : S("lbl_pvp", "PvP ZONE"));
        m_pda_profile->SetText(pinfo);

        m_online_list->Clear();
        m_online_names.clear();
        for (u32 i = 0; i < st.online.size(); ++i)
        {
            const auto& op = st.online[i];
            string128 row;
            xr_sprintf(row, "%s %s (%d RU)", op.tag.c_str(), op.name.c_str(), op.money);
            if (CUIListBoxItem* it = m_online_list->AddTextItem(row))
                it->SetTAG(i);
            m_online_names.push_back(op.name);
        }
        if (!m_online_names.empty())
            m_online_list->SetSelectedIDX(0);

        m_admin_panel->Show(st.is_admin);
    }

    pcstr SelectedOnlineName()
    {
        CUIListBoxItem* sel = m_online_list->GetSelectedItem();
        if (!sel)
            return nullptr;
        const u32 idx = sel->GetTAG();
        return idx < m_online_names.size() ? m_online_names[idx].c_str() : nullptr;
    }

    void SetTab(int tab)
    {
        m_tab = std::clamp(tab, 0, 2);
        m_page_factions->Show(m_tab == 0);
        m_page_shop->Show(m_tab == 1);
        m_page_pda->Show(m_tab == 2);
        for (int i = 0; i < 3; ++i)
            m_tab_btns[i]->SetTextureColor(i == m_tab ? kBtnActive : kBtnNormal);
        for (int i = 0; i < 6; ++i)
            m_cat_btns[i]->SetTextureColor(i == m_shop_cat ? kBtnActive : kBtnNormal);
        RefreshState();
    }

    void Update() override
    {
        CUIDialogWnd::Update();
        for (auto& [btn, baseCol] : m_btn_base_colors)
        {
            bool isActive = false;
            for (int i = 0; i < 3; ++i)
                if (btn == m_tab_btns[i] && i == m_tab) isActive = true;
            for (int i = 0; i < 6; ++i)
                if (btn == m_cat_btns[i] && i == m_shop_cat) isActive = true;
            if (isActive)
                btn->SetTextureColor(kBtnActive);
            else if (btn->CursorOverWindow())
                btn->SetTextureColor(kBtnHover);
            else
                btn->SetTextureColor(baseCol);
        }
    }

    void SendMessage(CUIWindow* pWnd, s16 msg, void* pData = nullptr) override
    {
        if (msg == LIST_ITEM_SELECT)
        {
            if (pWnd == m_faction_list) UpdateFactionPreview();
            else if (pWnd == m_shop_list) UpdateShopPreview();
            return;
        }
        if (msg != BUTTON_CLICKED)
        {
            CUIDialogWnd::SendMessage(pWnd, msg, pData);
            return;
        }

        if (pWnd == m_btn_close) { HideDialog(); return; }
        for (int i = 0; i < 3; ++i)
            if (pWnd == m_tab_btns[i]) { SetTab(i); return; }
        for (int i = 0; i < 6; ++i)
            if (pWnd == m_cat_btns[i]) { m_shop_cat = i; PopulateShop(); SetTab(1); return; }

        if (pWnd == m_btn_join_faction)
        {
            if (CUIListBoxItem* sel = m_faction_list->GetSelectedItem())
            {
                const u32 idx = sel->GetTAG();
                if (idx < m_faction_ids.size())
                    m_owner->SendRpActionStr(RpNetAction::SetFaction, m_faction_ids[idx].c_str());
            }
            HideDialog();
            return;
        }
        if (pWnd == m_btn_buy || pWnd == m_btn_sell)
        {
            if (CUIListBoxItem* sel = m_shop_list->GetSelectedItem())
            {
                const u32 idx = sel->GetTAG();
                if (idx < m_shop_sections.size())
                    m_owner->SendRpActionStr(
                        pWnd == m_btn_buy ? RpNetAction::BuyItem : RpNetAction::SellItem,
                        m_shop_sections[idx].c_str());
            }
            return;
        }
        if (pWnd == m_btn_pay100 || pWnd == m_btn_pay500)
        {
            if (pcstr target = SelectedOnlineName())
                m_owner->SendRpActionStrInt(RpNetAction::PayPlayer, target, pWnd == m_btn_pay100 ? 100 : 500);
            return;
        }
        if (pWnd == m_btn_roll)
        {
            m_owner->SendRpActionInt(RpNetAction::Roll, 100);
            return;
        }
        if (pWnd == m_btn_refresh)
        {
            m_owner->SendRpActionEmpty(RpNetAction::RequestSync);
            RefreshState();
            return;
        }
        const pcstr maps[5] = {"cordon", "garbage", "bar", "marsh", "zaton"};
        for (int i = 0; i < 5; ++i)
            if (pWnd == m_btn_map[i]) { m_owner->SendRpActionStr(RpNetAction::AdminTravel, maps[i]); HideDialog(); return; }
        const pcstr weathers[3] = {"genesis_weather_vivid", "genesis_weather_vivid_stormy", "genesis_weather_vivid_foggy"};
        for (int i = 0; i < 3; ++i)
            if (pWnd == m_btn_w[i]) { m_owner->SendRpActionStr(RpNetAction::AdminWeather, weathers[i]); return; }
        if (pWnd == m_btn_goto) { if (pcstr t = SelectedOnlineName()) m_owner->SendRpActionStr(RpNetAction::AdminGoto, t); return; }
        if (pWnd == m_btn_bring) { if (pcstr t = SelectedOnlineName()) m_owner->SendRpActionStr(RpNetAction::AdminBring, t); return; }
        if (pWnd == m_btn_heal) { if (pcstr t = SelectedOnlineName()) m_owner->SendRpActionStr(RpNetAction::AdminHeal, t); return; }
        if (pWnd == m_btn_give_ak) { if (pcstr t = SelectedOnlineName()) m_owner->SendRpActionStrStr(RpNetAction::AdminGive, t, "wpn_ak74"); return; }
        if (pWnd == m_btn_save) { m_owner->SendRpActionEmpty(RpNetAction::AdminSave); return; }
    }

    bool OnKeyboardAction(int dik, EUIMessages keyboard_action) override
    {
        if (keyboard_action == WINDOW_KEY_PRESSED)
        {
            if (dik == SDL_SCANCODE_ESCAPE)
            {
                HideDialog();
                return true;
            }
            if (dik == SDL_SCANCODE_F2)
            {
                if (m_tab == 0) HideDialog(); else SetTab(0);
                return true;
            }
            if (dik == SDL_SCANCODE_F3)
            {
                if (m_tab == 1) HideDialog(); else SetTab(1);
                return true;
            }
            if (dik == SDL_SCANCODE_F4 && !pInput->iGetAsyncKeyState(SDL_SCANCODE_LALT) && !pInput->iGetAsyncKeyState(SDL_SCANCODE_RALT))
            {
                if (m_tab == 2) HideDialog(); else SetTab(2);
                return true;
            }
        }
        return CUIDialogWnd::OnKeyboardAction(dik, keyboard_action);
    }
};

game_cl_Roleplay::game_cl_Roleplay()
{
    m_bBuyEnabled = FALSE;
    m_bSkinSelected = TRUE;
    m_bSpectatorSelected = FALSE;
    m_bFirstRun = FALSE;
}

game_cl_Roleplay::~game_cl_Roleplay()
{
    xr_delete(m_rp_menu);
}

pcstr game_cl_Roleplay::UiStr(pcstr key, pcstr fallback) const
{
    if (!key || !*key)
        return fallback ? fallback : "";
    const auto it = m_ui_strings.find(xr_string(key));
    return (it != m_ui_strings.end() && !it->second.empty()) ? it->second.c_str() : (fallback ? fallback : "");
}

void game_cl_Roleplay::Init()
{
    LoadTeamData("deathmatch_team0");
    m_bBuyEnabled = FALSE;
    m_bSkinSelected = TRUE;
    m_bSpectatorSelected = FALSE;
    m_bFirstRun = FALSE;
    m_ui_strings = RpLoadUiStringsConfig();
    m_factions = RpLoadFactionsConfig();
    m_trader_items = RpLoadEconomyConfig();
    if (!GEnv.isDedicatedServer && Console)
    {
        if (!g_key_bindings[kCHAT].m_keyboard[0] && !g_key_bindings[kCHAT].m_keyboard[1])
            Console->Execute("bind chat kT");
        if (!g_key_bindings[kCHAT_TEAM].m_keyboard[0] && !g_key_bindings[kCHAT_TEAM].m_keyboard[1])
            Console->Execute("bind chat_team kCOMMA");
    }
    Msg("* [RP] Client initialized (native UI F2/F3/F4 active)");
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

void game_cl_Roleplay::OpenMenuTab(int tab)
{
    if (GEnv.isDedicatedServer || !CurrentGameUI())
        return;
    if (!m_rp_menu)
        m_rp_menu = xr_new<CUIRpMenuWnd>(this);
    if (m_rp_menu->IsShown())
    {
        m_rp_menu->SetTab(tab);
        return;
    }
    if (CurrentGameUI()->TopInputReceiver())
        return;
    m_rp_menu->SetTab(tab);
    m_rp_menu->ShowDialog(true);
    SendRpActionEmpty(RpNetAction::RequestSync);
}

void game_cl_Roleplay::SendRpActionEmpty(RpNetAction action)
{
    if (CGameObject* go = smart_cast<CGameObject*>(Level().CurrentControlEntity()))
    {
        NET_Packet P;
        go->u_EventGen(P, GE_GAME_EVENT, go->ID());
        P.w_u16(GAME_EVENT_RP_ACTION);
        P.w_u8(static_cast<u8>(action));
        go->u_EventSend(P);
    }
}

void game_cl_Roleplay::SendRpActionStr(RpNetAction action, pcstr arg)
{
    if (CGameObject* go = smart_cast<CGameObject*>(Level().CurrentControlEntity()))
    {
        NET_Packet P;
        go->u_EventGen(P, GE_GAME_EVENT, go->ID());
        P.w_u16(GAME_EVENT_RP_ACTION);
        P.w_u8(static_cast<u8>(action));
        P.w_stringZ(arg ? arg : "");
        go->u_EventSend(P);
    }
}

void game_cl_Roleplay::SendRpActionInt(RpNetAction action, s32 val)
{
    if (CGameObject* go = smart_cast<CGameObject*>(Level().CurrentControlEntity()))
    {
        NET_Packet P;
        go->u_EventGen(P, GE_GAME_EVENT, go->ID());
        P.w_u16(GAME_EVENT_RP_ACTION);
        P.w_u8(static_cast<u8>(action));
        P.w_s32(val);
        go->u_EventSend(P);
    }
}

void game_cl_Roleplay::SendRpActionStrInt(RpNetAction action, pcstr arg, s32 val)
{
    if (CGameObject* go = smart_cast<CGameObject*>(Level().CurrentControlEntity()))
    {
        NET_Packet P;
        go->u_EventGen(P, GE_GAME_EVENT, go->ID());
        P.w_u16(GAME_EVENT_RP_ACTION);
        P.w_u8(static_cast<u8>(action));
        P.w_stringZ(arg ? arg : "");
        P.w_s32(val);
        go->u_EventSend(P);
    }
}

void game_cl_Roleplay::SendRpActionStrStr(RpNetAction action, pcstr arg1, pcstr arg2)
{
    if (CGameObject* go = smart_cast<CGameObject*>(Level().CurrentControlEntity()))
    {
        NET_Packet P;
        go->u_EventGen(P, GE_GAME_EVENT, go->ID());
        P.w_u16(GAME_EVENT_RP_ACTION);
        P.w_u8(static_cast<u8>(action));
        P.w_stringZ(arg1 ? arg1 : "");
        P.w_stringZ(arg2 ? arg2 : "");
        go->u_EventSend(P);
    }
}

void game_cl_Roleplay::TranslateGameMessage(u32 msg, NET_Packet& P)
{
    if (msg == GAME_EVENT_RP_SYNC)
    {
        shared_str fid, ftag, fname, lvl;
        P.r_stringZ(fid);
        P.r_stringZ(ftag);
        P.r_stringZ(fname);
        m_rp_state.faction_id = fid.c_str() ? fid.c_str() : "loner";
        m_rp_state.faction_tag = ftag.c_str() ? ftag.c_str() : "[?]";
        m_rp_state.faction_name = fname.c_str() ? fname.c_str() : "";
        m_rp_state.is_admin = P.r_u8() != 0;
        m_rp_state.in_safe_zone = P.r_u8() != 0;
        m_rp_state.near_trader = P.r_u8() != 0;
        m_rp_state.trader_dist_m = P.r_float();
        const bool firstJoin = P.r_u8() != 0;
        P.r_stringZ(lvl);
        m_rp_state.level_name = lvl.c_str() ? lvl.c_str() : "";
        const u16 count = P.r_u16();
        m_rp_state.online.clear();
        for (u16 i = 0; i < count; ++i)
        {
            shared_str n, t;
            P.r_stringZ(n);
            P.r_stringZ(t);
            const s32 money = P.r_s32();
            m_rp_state.online.push_back({
                n.c_str() ? n.c_str() : "?",
                t.c_str() ? t.c_str() : "[?]",
                money
            });
        }
        m_rp_state.synced = true;
        if (m_rp_menu && m_rp_menu->IsShown())
            m_rp_menu->RefreshState();
        if (firstJoin && !m_auto_opened_faction && !GEnv.isDedicatedServer && CurrentGameUI())
        {
            m_auto_opened_faction = true;
            OpenMenuTab(0);
        }
        return;
    }
    inherited::TranslateGameMessage(msg, P);
}

void game_cl_Roleplay::shedule_Update(u32 dt)
{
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

    if (pInput && CurrentGameUI() && !CurrentGameUI()->TopInputReceiver())
    {
        const bool f2 = pInput->iGetAsyncKeyState(SDL_SCANCODE_F2);
        const bool f3 = pInput->iGetAsyncKeyState(SDL_SCANCODE_F3);
        const bool alt = pInput->iGetAsyncKeyState(SDL_SCANCODE_LALT) || pInput->iGetAsyncKeyState(SDL_SCANCODE_RALT);
        const bool f4 = !alt && pInput->iGetAsyncKeyState(SDL_SCANCODE_F4);

        if (f2 && !m_prev_f2) OpenMenuTab(0);
        if (f3 && !m_prev_f3) OpenMenuTab(1);
        if (f4 && !m_prev_f4) OpenMenuTab(2);

        m_prev_f2 = f2;
        m_prev_f3 = f3;
        m_prev_f4 = f4;
    }
    else
    {
        m_prev_f2 = m_prev_f3 = m_prev_f4 = false;
    }
}

void game_cl_Roleplay::OnRender()
{
    if (GEnv.isDedicatedServer || !CurrentGameUI() || (m_rp_menu && m_rp_menu->IsShown()))
        return;
    if (!Level().CurrentControlEntity() || !smart_cast<CActor*>(Level().CurrentControlEntity()))
        return;

    CGameFont* font = GetRpFontSmall();
    if (!font)
        return;

    const float x = 18.f;
    const float y = static_cast<float>(Device.dwHeight) * 0.28f;
    font->OutSet(x, y);
    if (m_rp_state.synced)
    {
        font->SetColor(m_rp_state.in_safe_zone ? kTextGreen : kTextRed);
        font->OutNext("%s %s  |  %s",
            m_rp_state.faction_tag.c_str(),
            m_rp_state.faction_name.c_str(),
            m_rp_state.in_safe_zone ? UiStr("hud_safe", "SAFE") : UiStr("hud_pvp", "PvP"));
    }
    font->SetColor(kTextMuted);
    font->OutNext("%s", UiStr("hud_keys", "F2 Factions | F3 Trader | F4 PDA | T Chat"));

    if (m_rp_state.near_trader)
    {
        CGameFont* big = GetRpFontBig();
        if (big)
        {
            big->SetColor(kTextGold);
            big->OutSet(static_cast<float>(Device.dwWidth) * 0.44f, static_cast<float>(Device.dwHeight) * 0.78f);
            big->OutNext("%s", UiStr("hud_trade_hint", "[F] Trade"));
        }
    }
}

bool game_cl_Roleplay::OnKeyboardPress(int key)
{
    // Block Deathmatch scoreboard, buy menu, and skin menu.
    if (key == kSCORES || key == kBUY || key == kSKIN)
        return true;

    if (key == kUSE && m_rp_state.near_trader && CurrentGameUI() && !CurrentGameUI()->TopInputReceiver())
    {
        OpenMenuTab(1);
        return true;
    }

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
