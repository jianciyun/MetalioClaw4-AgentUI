#pragma once

#include "lvgl.h"

namespace agent_ui {

// 第30轮（坑20）：主人明确要求九宫格（不要 26 键 QWERTY）。重做为 T9
// multitap 九宫格：默认页 4x3 大键（约 97px/键），连按同键循环字符
// （2→a→b→c→2…），900ms 无操作锁定；Aa 键切大小写；符号页小键。
class Keyboard {
public:
    static Keyboard& Get();

    void Initialize();
    void Bind(lv_obj_t* textarea, const char* field_name = nullptr,
              lv_keyboard_mode_t mode = LV_KEYBOARD_MODE_TEXT_LOWER);
    void Show(lv_obj_t* textarea, const char* field_name = nullptr,
              lv_keyboard_mode_t mode = LV_KEYBOARD_MODE_TEXT_LOWER);
    void Hide();
    bool visible() const;

private:
    enum class Page : uint8_t { T9 = 0, Symbol };

    Keyboard() = default;
    static void FocusCallback(lv_event_t* event);
    static void ButtonCallback(lv_event_t* event);
    static void RootDeletedCallback(lv_event_t* event);
    static void MultitapLockCallback(lv_timer_t* timer);
    void SwitchPage(Page page);
    void LockMultitap();
    void ApplyTheme();

    lv_obj_t* root_ = nullptr;
    lv_obj_t* btnm_ = nullptr;
    lv_obj_t* textarea_ = nullptr;
    lv_timer_t* multitap_timer_ = nullptr;
    int multitap_btn_ = -1;
    uint8_t multitap_cycle_ = 0;
    bool upper_ = false;
    Page page_ = Page::T9;
};

}  // namespace agent_ui
