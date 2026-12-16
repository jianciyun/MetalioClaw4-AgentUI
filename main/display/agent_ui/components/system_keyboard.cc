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

// ---- 第29轮：多页大按键布局（320 宽适配）----
// 普通键不加宽度前缀（宽 1）；加 "\x02"、"\x03" 前缀 = 2/3 倍宽
// （lv_btnmatrix 的 map 宽度控制字节，渲染时自动剥除）。
// 控制键统一 ASCII（OK/DEL/SPC/页切换），避免自定义字体的中文覆盖问题。

constexpr const char* kMapLower[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "z", "x", "c", "v", "b", "n", "m", "\n",
    "123", "ABC", "#+=", "\x02" "SPC", "DEL", "\x02" "OK", "",
    nullptr,
};

constexpr const char* kMapUpper[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "Z", "X", "C", "V", "B", "N", "M", "\n",
    "123", "abc", "#+=", "\x02" "SPC", "DEL", "\x02" "OK", "",
    nullptr,
};

// 数字九宫格：3 大键/行（约 100px 宽），经典手机布局
constexpr const char* kMapNumber[] = {
    "\x02" "1", "\x02" "2", "\x02" "3", "\n",
    "\x02" "4", "\x02" "5", "\x02" "6", "\n",
    "\x02" "7", "\x02" "8", "\x02" "9", "\n",
    "#+=", "\x02" "0", "DEL", "\n",
    "abc", "-", ".", "SPC", "OK", "",
    nullptr,
};

constexpr const char* kMapSymbol[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "\n",
    "9", "0", ".", ",", "?", "!", "'", "\"", "\n",
    "-", "_", "@", "#", "$", "%", "&", "*", "\n",
    "+", "(", ")", ":", ";", "=", "/", "<", "\n",
    "abc", "123", "\x02" "SPC", "DEL", "\x02" "OK", "",
    nullptr,
};

// 剥除 btnm map 宽度控制前缀（\x01..\x0f 一字节）
const char* StripWidthPrefix(const char* text) {
    if (text == nullptr) return nullptr;
    if ((unsigned char)text[0] >= 0x01 && (unsigned char)text[0] <= 0x0f) {
        return text + 1;
    }
    return text;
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
    lv_buttonmatrix_set_map(btnm_, kMapLower);
    lv_buttonmatrix_set_one_checked(btnm_, false);
    lv_obj_add_event_cb(btnm_, ButtonCallback, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(root_, RootDeletedCallback, LV_EVENT_DELETE, this);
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
    // 输入框焦点时保持当前页（不重置为小写页，减少切页操作）
    if (mode == LV_KEYBOARD_MODE_NUMBER) {
        SwitchPage(Page::Number);
    } else if (page_ != Page::Upper && page_ != Page::Lower) {
        SwitchPage(Page::Lower);
    }
    textarea_ = textarea;
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(root_);
}

void Keyboard::Hide() {
    if (root_ == nullptr) return;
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
    switch (page) {
        case Page::Lower:
            lv_buttonmatrix_set_map(btnm_, kMapLower);
            break;
        case Page::Upper:
            lv_buttonmatrix_set_map(btnm_, kMapUpper);
            break;
        case Page::Number:
            lv_buttonmatrix_set_map(btnm_, kMapNumber);
            break;
        case Page::Symbol:
            lv_buttonmatrix_set_map(btnm_, kMapSymbol);
            break;
    }
}

void Keyboard::ButtonCallback(lv_event_t* event) {
    auto* self = static_cast<Keyboard*>(lv_event_get_user_data(event));
    if (self == nullptr || self->btnm_ == nullptr) return;
    PlayHaptic(HapticStrength::Light);

    const char* raw = lv_buttonmatrix_get_button_text(
        self->btnm_, lv_buttonmatrix_get_selected_button(self->btnm_));
    const char* txt = StripWidthPrefix(raw);
    if (txt == nullptr || self->textarea_ == nullptr) return;

    if (strcmp(txt, "OK") == 0) {
        lv_obj_t* textarea = self->textarea_;
        self->Hide();
        lv_obj_send_event(textarea, LV_EVENT_READY, nullptr);
        return;
    }
    if (strcmp(txt, "DEL") == 0) {
        lv_textarea_delete_char(self->textarea_);
        return;
    }
    if (strcmp(txt, "SPC") == 0) {
        lv_textarea_add_char(self->textarea_, ' ');
        return;
    }
    if (strcmp(txt, "123") == 0) {
        self->SwitchPage(Page::Number);
        return;
    }
    if (strcmp(txt, "abc") == 0) {
        self->SwitchPage(Page::Lower);
        return;
    }
    if (strcmp(txt, "ABC") == 0) {
        // 再按一次回小写（大小写循环切换）
        if (self->page_ == Page::Upper) {
            self->SwitchPage(Page::Lower);
        } else {
            self->SwitchPage(Page::Upper);
        }
        return;
    }
    if (strcmp(txt, "#+=") == 0) {
        self->SwitchPage(Page::Symbol);
        return;
    }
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
}

}  // namespace agent_ui
