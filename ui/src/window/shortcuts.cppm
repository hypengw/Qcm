export module qcm.vui_ui:window.shortcuts;
import rstd;
import vui;

namespace qcm::vui_ui
{
export void install_window_shortcuts(vui::EventRouter& input) {
#if defined(__linux__) && ! defined(__ANDROID__)
    using enum vui::Key;
    constexpr vui::KeyPressAlias           bindings[] { { Left, { .alt = true }, Cancel },
                                                        { Backspace, {}, Cancel },
                                                        { Back, {}, Cancel },
                                                        { F4, { .control = true }, Cancel },
                                                        { W, { .control = true }, Cancel },
                                                        { Close, {}, Cancel } };
    rstd::prelude::Vec<vui::KeyPressAlias> aliases;
    for (auto binding : bindings) aliases.push(rstd::move(binding));
    input.set_key_press_aliases(rstd::move(aliases));
#else
    (void)input;
#endif
}

export auto quits_window(const vui::InputEvent& event) -> bool {
#if defined(__linux__) && ! defined(__ANDROID__)
    using enum vui::Key;
    return event.type == vui::EventType::KeyDown && ! event.repeat &&
           ((event.key == Exit && event.modifiers == vui::Modifiers {}) ||
            (event.key == Q && event.modifiers == vui::Modifiers { .control = true }));
#else
    (void)event;
    return false;
#endif
}
} // namespace qcm::vui_ui
