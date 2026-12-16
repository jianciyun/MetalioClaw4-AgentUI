#pragma once

#include "lvgl.h"

namespace agent_ui {

// 第29轮（坑19）：原键盘为 LVGL 内置 QWERTY 小键盘（lv_keyboard），在 320 宽
// 屏上 10 键/行仅 ~30px/键，无法触控；整体重做为多页大按键按钮矩阵：
// 小写/大写/数字九宫格/符号 四页（手机键盘交互习惯），公共接口不变。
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
    enum class Page : uint8_t { Lower = 0, Upper, Number, Symbol };

    Keyboard() = default;
    static void FocusCallback(lv_event_t* event);
    static void ButtonCallback(lv_event_t* event);
    static void RootDeletedCallback(lv_event_t* event);
    void SwitchPage(Page page);
    void ApplyTheme();

    lv_obj_t* root_ = nullptr;
    lv_obj_t* btnm_ = nullptr;
    lv_obj_t* textarea_ = nullptr;
    Page page_ = Page::Lower;
};

}  // namespace agent_ui
