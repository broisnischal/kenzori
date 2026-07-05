#pragma once

// yopp — a cross-platform, owner-drawn, declarative application framework
// for C++20. Single include for applications.

#include "yopp/app/app.hpp"
#include "yopp/async/dispatch.hpp"
#include "yopp/core/color.hpp"
#include "yopp/core/event.hpp"
#include "yopp/core/geometry.hpp"
#include "yopp/device/device.hpp"
#include "yopp/dialogs/dialogs.hpp"
#include "yopp/fs/paths.hpp"
#include "yopp/graphics/canvas.hpp"
#include "yopp/net/http.hpp"
#include "yopp/secure/secure.hpp"
#include "yopp/term/terminal.hpp"
#include "yopp/tray/tray.hpp"
#include "yopp/ui/animation.hpp"
#include "yopp/ui/icons.hpp"
#include "yopp/ui/view.hpp"
#include "yopp/ui/widgets.hpp"

namespace yopp {

// Lift the widget vocabulary into yopp:: so app code reads naturally.
using ui::Alignment;
using ui::Button;
using ui::Center;
using ui::Checkbox;
using ui::Grid;
using ui::GridTrack;
using ui::HStack;
using ui::Icon;
using ui::Image;
using ui::ImageFit;
using ui::Justify;
using ui::ListView;
using ui::Menu;
using ui::MenuItem;
using ui::ProgressBar;
using ui::Radio;
using ui::ScrollView;
using ui::Select;
using ui::Slider;
using ui::Spacer;
using ui::Switch;
using ui::Text;
using ui::TextArea;
using ui::TextField;
using ui::View;
using ui::VStack;
using ui::Wrap;
using ui::ZStack;

namespace theme = ui::theme;

} // namespace yopp
