#include "fonts.h"

LV_FONT_DECLARE(font_agent_small_18);
LV_FONT_DECLARE(font_agent_medium_28);
LV_FONT_DECLARE(font_agent_large_56);
LV_FONT_DECLARE(font_agent_small_bold_18);
LV_FONT_DECLARE(font_agent_medium_bold_28);
LV_FONT_DECLARE(font_agent_large_bold_56);
LV_FONT_DECLARE(font_agent_emoji_18);
LV_FONT_DECLARE(font_agent_emoji_28);
LV_FONT_DECLARE(font_agent_emoji_56);
LV_FONT_DECLARE(lv_font_montserrat_18);
LV_FONT_DECLARE(font_agent_home_name_bold_35);
LV_FONT_DECLARE(font_agent_home_number_bold_70);
LV_FONT_DECLARE(font_awesome_20_4);
LV_FONT_DECLARE(font_awesome_30_4);

namespace agent_ui::fonts {

// 320x480 panel: the 720-designed UI sizes are re-mapped onto the existing
// 18/28/35px rendered font faces (Small/Medium/Large roles collapse to 18/18/28
// with shared emoji fallback pairs at the same pixel size).
const lv_font_t* Large() {
    static lv_font_t font = [] {
        lv_font_t value = font_agent_medium_28;
        value.fallback = &font_agent_emoji_28;
        return value;
    }();
    return &font;
}
const lv_font_t* Medium() {
    static lv_font_t font = [] {
        lv_font_t value = font_agent_small_18;
        value.fallback = &font_agent_emoji_18;
        return value;
    }();
    return &font;
}
const lv_font_t* Small() {
    static lv_font_t font = [] {
        lv_font_t value = font_agent_small_18;
        value.fallback = &font_agent_emoji_18;
        return value;
    }();
    return &font;
}
const lv_font_t* LargeBold() {
    static lv_font_t font = [] {
        lv_font_t value = font_agent_medium_bold_28;
        value.fallback = &font_agent_emoji_28;
        return value;
    }();
    return &font;
}
const lv_font_t* MediumBold() {
    static lv_font_t font = [] {
        lv_font_t value = font_agent_small_bold_18;
        value.fallback = Medium();
        return value;
    }();
    return &font;
}
const lv_font_t* SmallBold() {
    static lv_font_t font = [] {
        lv_font_t value = font_agent_small_bold_18;
        value.fallback = Small();
        return value;
    }();
    return &font;
}
const lv_font_t* Keyboard() { return &lv_font_montserrat_18; }
const lv_font_t* HomeNameBold() { return &font_agent_small_bold_18; }
const lv_font_t* HomeNumberBold() { return &font_agent_home_name_bold_35; }
const lv_font_t* Icon() { return &font_awesome_20_4; }
const lv_font_t* IconLarge() { return &font_awesome_30_4; }

}  // namespace agent_ui::fonts
