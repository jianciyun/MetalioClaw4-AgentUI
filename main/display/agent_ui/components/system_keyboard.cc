#include "system_keyboard.h"

#include <cstring>

#include "fonts.h"
#include "haptic_feedback.h"
#include "theme.h"

namespace agent_ui {

namespace {

constexpr lv_style_selector_t Selector(lv_part_t part, lv_state_t state) {
    return static_cast<lv_style_selector_t>(part | state);
}

// ---- 第30轮：T9 九宫格（multitap 连按循环）----
// 布局：4x3 大键（约 97px/键）+ 控制行。键文本如 "2abc"：按键先出
// 第一个字符（数字），再按同键依次循环后续字符，900ms 无操作锁定。
constexpr const char* kMapT9[] = {
    "1,.?!", "2abc", "3def", "\n",
    "4ghi", "5jkl", "6mno", "\n",
    "7pqrs", "8tuv", "9wxyz", "\n",
    ",;'", "0 -", "#+=", "\n",
    "Aa", "\x02" "SPC", "DEL", "\x02" "OK", "",
    nullptr,
};

// 符号页（密集小键，输 @ . _ - 等用）
constexpr const char* kMapSymbol[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "\n",
    "9", "0", ".", ",", "?", "!", "'", "\"", "\n",
    "-", "_", "@", "#", "$", "%", "&", "*", "\n",
    "+", "(", ")", ":", "/", "\\", "=", "<", ">", "\n",
    "abc", "\x02" "SPC", "DEL", "\x02" "OK", "",
    nullptr,
};

// multitap 字符表（键文本 -> 循环序列；与 kMapT9 一一对应）
struct MultitapKey {
    const char* label;
    const char* chars;
};

constexpr MultitapKey kMultitapKeys[] = {
    {"1,.?!", "1,.?!"},
    {"2abc", "2abc"},
    {"3def", "3def"},
    {"4ghi", "4ghi"},
    {"5jkl", "5jkl"},
    {"6mno", "6mno"},
    {"7pqrs", "7pqrs"},
    {"8tuv", "8tuv"},
    {"9wxyz", "9wxyz"},
    {",;'", ",;'"},
    {"0 -", "0 "},
};

// 第39轮顺滑优化：锁定 900→600ms（双字母/同键换字等待减半，实测不误収的较稳健值）
constexpr uint32_t kMultitapLockMs = 600;

const char* StripWidthPrefix(const char* text) {
    if (text == nullptr) return nullptr;
    if ((unsigned char)text[0] >= 0x01 && (unsigned char)text[0] <= 0x0f) {
        return text + 1;
    }
    return text;
}

const MultitapKey* FindMultitapKey(const char* txt) {
    if (txt == nullptr) return nullptr;
    for (const auto& k : kMultitapKeys) {
        if (strcmp(k.label, txt) == 0) return &k;
    }
    return nullptr;
}

}  // namespace

Keyboard& Keyboard::Get() {
    static Keyboard instance;
    return instance;
}

void Keyboard::Initialize() {
    if (root_ != nullptr) return;
    root_ = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, metrics::kDisplaySize, 268);
    lv_obj_align(root_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(root_, 1, LV_PART_MAIN);
    lv_obj_set_style_border_side(root_, LV_BORDER_SIDE_TOP, LV_PART_MAIN);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    btnm_ = lv_buttonmatrix_create(root_);
    lv_obj_set_size(btnm_, metrics::kDisplaySize, 268);
    lv_obj_set_pos(btnm_, 0, 0);
    lv_obj_set_style_bg_opa(btnm_, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btnm_, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_row(btnm_, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_column(btnm_, 4, LV_PART_MAIN);
    lv_obj_set_style_text_font(btnm_, fonts::Keyboard(), LV_PART_ITEMS);
    lv_obj_set_style_border_width(btnm_, 1, LV_PART_ITEMS);
    lv_obj_set_style_radius(btnm_, 6, LV_PART_ITEMS);
    lv_obj_set_style_translate_y(
        btnm_, 2, Selector(LV_PART_ITEMS, LV_STATE_PRESSED));
    lv_buttonmatrix_set_map(btnm_, kMapT9);
    lv_buttonmatrix_set_one_checked(btnm_, false);
    lv_obj_add_event_cb(btnm_, ButtonCallback, LV_EVENT_VALUE_CHANGED, this);

    // multitap 锁定定时器：常驻 + 暂停（按 multitap 键时 reset+resume）
    multitap_timer_ = lv_timer_create(MultitapLockCallback, kMultitapLockMs, this);
    lv_timer_pause(multitap_timer_);

    lv_obj_add_event_cb(root_, RootDeletedCallback, LV_EVENT_DELETE, this);
    // 第39轮：DEL 键长按连删——抬手/滑出立即停（注册在 btnm 上，任何按键姿态变化都走它）
    lv_obj_add_event_cb(btnm_, BtnmGestureCallback, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(btnm_, BtnmGestureCallback, LV_EVENT_PRESS_LOST, this);
    lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
    ApplyTheme();
}

void Keyboard::Bind(lv_obj_t* textarea, const char*,
                    lv_keyboard_mode_t) {
    if (textarea == nullptr) return;
    lv_obj_add_event_cb(textarea, FocusCallback, LV_EVENT_FOCUSED, this);
}

void Keyboard::Show(lv_obj_t* textarea, const char*,
                    lv_keyboard_mode_t mode) {
    Initialize();
    if (textarea == nullptr) return;
    ApplyTheme();
    // 第39轮：默认固定 T9 九宫格（数字模式同样走 T9——首字符就是数字）
    if (page_ != Page::T9) {
        SwitchPage(Page::T9);
    }
    (void)mode;
    textarea_ = textarea;
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(root_);
    SlideIn(); // 第39轮：弹入滑入动画（屏底滑入 220ms ease-out）
}

void Keyboard::Hide() {
    if (root_ == nullptr) return;
    LockMultitap();
    StopDelRepeat();
    textarea_ = nullptr;
    lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
}

bool Keyboard::visible() const {
    return root_ != nullptr && !lv_obj_has_flag(root_, LV_OBJ_FLAG_HIDDEN);
}

void Keyboard::FocusCallback(lv_event_t* event) {
    auto* self = static_cast<Keyboard*>(lv_event_get_user_data(event));
    lv_obj_t* textarea = lv_event_get_target_obj(event);
    if (self == nullptr || textarea == nullptr) return;
    self->Show(textarea);
}

void Keyboard::SwitchPage(Page page) {
    page_ = page;
    if (btnm_ == nullptr) return;
    LockMultitap();
    switch (page) {
        case Page::T9:
            lv_buttonmatrix_set_map(btnm_, kMapT9);
            break;
        case Page::Symbol:
            lv_buttonmatrix_set_map(btnm_, kMapSymbol);
            break;
    }
}

void Keyboard::LockMultitap() {
    if (multitap_timer_ != nullptr) {
        lv_timer_pause(multitap_timer_);
    }
    multitap_btn_ = -1;
    multitap_cycle_ = 0;
}

void Keyboard::MultitapLockCallback(lv_timer_t* timer) {
    auto* self = static_cast<Keyboard*>(lv_timer_get_user_data(timer));
    if (self == nullptr) return;
    self->multitap_btn_ = -1;
    self->multitap_cycle_ = 0;
    lv_timer_pause(timer);
}

void Keyboard::StartDelRepeat() {
    del_tick_ = 0;
    if (del_repeat_timer_ != nullptr) {
        lv_timer_reset(del_repeat_timer_);
        return;
    }
    del_repeat_timer_ = lv_timer_create(DelRepeatCallback, 120, this);
}

void Keyboard::StopDelRepeat() {
    if (del_repeat_timer_ != nullptr) {
        lv_timer_delete(del_repeat_timer_);
        del_repeat_timer_ = nullptr;
    }
}

void Keyboard::DelRepeatCallback(lv_timer_t* timer) {
    auto* self = static_cast<Keyboard*>(lv_timer_get_user_data(timer));
    if (self == nullptr || self->textarea_ == nullptr) return;
    ++self->del_tick_;
    if (self->del_tick_ <= 3) return; // 约 360ms 延迟后进入连删（防误触）
    lv_textarea_delete_char(self->textarea_);
}

void Keyboard::BtnmGestureCallback(lv_event_t* event) {
    auto* self = static_cast<Keyboard*>(lv_event_get_user_data(event));
    if (self == nullptr) return;
    self->StopDelRepeat();
}

void Keyboard::SlideIn() {
    if (root_ == nullptr) return;
    lv_obj_set_y(root_, 268); // 屏外起始（键盘高 268）
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, root_);
    lv_anim_set_exec_cb(&a, [](void* obj, int32_t v) { // LVGL exec_cb 签名是 void*（39b 编译修复）
        lv_obj_set_y(static_cast<lv_obj_t*>(obj), v); });
    lv_anim_set_values(&a, 268, 0);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void Keyboard::ButtonCallback(lv_event_t* event) {
    auto* self = static_cast<Keyboard*>(lv_event_get_user_data(event));
    if (self == nullptr || self->btnm_ == nullptr) return;
    PlayHaptic(HapticStrength::Light);

    const int btn = lv_buttonmatrix_get_selected_button(self->btnm_);
    const char* raw = lv_buttonmatrix_get_button_text(self->btnm_, btn);
    const char* txt = StripWidthPrefix(raw);
    if (txt == nullptr || self->textarea_ == nullptr) return;

    // T9 multitap 键：连按同键循环
    if (const MultitapKey* mk = FindMultitapKey(txt)) {
        self->StopDelRepeat(); // 第39轮：任何非 DEL 输入立即停止连删
        if (self->multitap_btn_ == btn) {
            // 同键再按：删除上一字符，循环下一个
            self->multitap_cycle_ =
                (self->multitap_cycle_ + 1) % strlen(mk->chars);
            lv_textarea_delete_char(self->textarea_);
        } else {
            self->multitap_cycle_ = 0;
        }
        self->multitap_btn_ = btn;
        char buf[2] = {mk->chars[self->multitap_cycle_], 0};
        if (self->upper_ && buf[0] >= 'a' && buf[0] <= 'z') {
            buf[0] = static_cast<char>(buf[0] - 'a' + 'A');
        }
        lv_textarea_add_text(self->textarea_, buf);
        if (self->multitap_timer_ != nullptr) {
            lv_timer_reset(self->multitap_timer_);
            lv_timer_resume(self->multitap_timer_);
        }
        return;
    }

    // 控制键/符号页小键：先锁定循环状态
    self->LockMultitap();
    self->StopDelRepeat(); // 第39轮：换键即停连删
    if (strcmp(txt, "OK") == 0) {
        lv_obj_t* textarea = self->textarea_;
        self->Hide();
        lv_obj_send_event(textarea, LV_EVENT_READY, nullptr);
        return;
    }
    if (strcmp(txt, "DEL") == 0) {
        lv_textarea_delete_char(self->textarea_);
        if (self->textarea_ != nullptr && lv_textarea_get_text(self->textarea_)[0] != '\0') {
            self->StartDelRepeat(); // 第39轮：首删立即，长按约 360ms 后连删
        }
        return;
    }
    if (strcmp(txt, "SPC") == 0) {
        lv_textarea_add_text(self->textarea_, " ");
        return;
    }
    if (strcmp(txt, "Aa") == 0) {
        // 大小写切换（锁定整个键盘状态，比 per 字符简单可用）
        self->upper_ = !self->upper_;
        return;
    }
    if (strcmp(txt, "#+=") == 0) {
        self->SwitchPage(Page::Symbol);
        return;
    }
    if (strcmp(txt, "abc") == 0) {
        self->SwitchPage(Page::T9);
        return;
    }
    // 符号页小键直接输入
    lv_textarea_add_text(self->textarea_, txt);
}

void Keyboard::ApplyTheme() {
    if (root_ == nullptr || btnm_ == nullptr) return;
    const auto& theme = Theme::Get();
    const auto& colors = theme.colors();
    const bool dark = theme.appearance_mode() == AppearanceMode::Dark;
    const uint32_t background = dark ? 0x080A09 : 0xE7E9E6;
    const uint32_t key = dark ? 0x202421 : 0xFFFFFF;
    lv_obj_set_style_bg_color(root_, lv_color_hex(background), LV_PART_MAIN);
    lv_obj_set_style_border_color(root_, lv_color_hex(colors.border), LV_PART_MAIN);
    lv_obj_set_style_bg_color(btnm_, lv_color_hex(background), LV_PART_MAIN);
    lv_obj_set_style_bg_color(btnm_, lv_color_hex(key), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(btnm_, lv_color_hex(colors.accent_pressed),
                              Selector(LV_PART_ITEMS, LV_STATE_PRESSED));
    lv_obj_set_style_text_color(btnm_, lv_color_hex(colors.text), LV_PART_ITEMS);
    lv_obj_set_style_text_color(btnm_, lv_color_hex(colors.accent_ink),
                                Selector(LV_PART_ITEMS, LV_STATE_PRESSED));
    lv_obj_set_style_border_color(btnm_, lv_color_hex(colors.border), LV_PART_ITEMS);
}

void Keyboard::RootDeletedCallback(lv_event_t* event) {
    auto* self = static_cast<Keyboard*>(lv_event_get_user_data(event));
    if (self == nullptr) return;
    self->root_ = nullptr;
    self->btnm_ = nullptr;
    self->textarea_ = nullptr;
    if (self->multitap_timer_ != nullptr) {
        lv_timer_delete(self->multitap_timer_);
        self->multitap_timer_ = nullptr;
    }
    if (self->del_repeat_timer_ != nullptr) {
        lv_timer_delete(self->del_repeat_timer_);
        self->del_repeat_timer_ = nullptr;
    }
}

}  // namespace agent_ui
