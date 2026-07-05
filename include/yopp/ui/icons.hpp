#pragma once

#include "yopp/ui/view.hpp"

// Built-in icon library. Glyphs come from the platform icon font — a font
// guaranteed by each backend to provide Fluent-style icon codepoints
// (Windows: "Segoe MDL2 Assets", shipped with the OS; other backends bundle
// a compatible font). Usage:
//
//   Icon(icons::Search)
//   Icon(icons::Delete).size(18).color(theme::textDim).onTap([...]{ ... })

namespace yopp::ui {

enum class IconGlyph : char32_t {
    GlobalNav = 0xE700, // hamburger menu
    ChevronDown = 0xE70D,
    ChevronUp = 0xE70E,
    Wifi = 0xE701,
    Bluetooth = 0xE702,
    Edit = 0xE70F,
    Add = 0xE710,
    Cancel = 0xE711, // ✕
    More = 0xE712,   // …
    Settings = 0xE713,
    Mail = 0xE715,
    Phone = 0xE717,
    Pin = 0xE718,
    Link = 0xE71B,
    Filter = 0xE71C,
    Search = 0xE721,
    Camera = 0xE722,
    Send = 0xE724,
    Forward = 0xE72A,
    Back = 0xE72B,
    Refresh = 0xE72C,
    Share = 0xE72D,
    Lock = 0xE72E,
    Star = 0xE734,
    Accept = 0xE73E, // ✓
    Delete = 0xE74D, // trash can
    Save = 0xE74E,
    Volume = 0xE767,
    Play = 0xE768,
    Pause = 0xE769,
    Globe = 0xE774,
    Contact = 0xE77B, // person
    Warning = 0xE7BA,
    Calendar = 0xE787,
    Home = 0xE80F,
    Clock = 0xE823,
    Battery = 0xE83F,
    View = 0xE890, // eye
    Download = 0xE896,
    Upload = 0xE898,
    Document = 0xE8A5,
    Folder = 0xE8B7,
    Copy = 0xE8C8,
    Info = 0xE946,
    Heart = 0xEB51,
};

class Icon : public View {
public:
    explicit Icon(IconGlyph glyph);

    Icon size(float px) const;
    Icon color(Color c) const;
};

} // namespace yopp::ui

// Short spelling for app code: Icon(icons::Search)
namespace yopp::icons {
using enum yopp::ui::IconGlyph;
} // namespace yopp::icons
