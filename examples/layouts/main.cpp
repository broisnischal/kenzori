// Layouts — the CSS-grade layout system: flex justify, stretch, Grid with
// fr/px/auto tracks, Wrap, ZStack layering, and offset.
#include <yopp/yopp.hpp>

#include <format>

using namespace yopp;

struct LayoutsApp : App {
    static View box(std::string label, Color color, float w = 0, float h = 44) {
        View content = Center(Text(std::move(label)).fontSize(13).bold());
        return (w > 0 ? content.frame(w, h) : content.frame({}, h))
            .background(color, 8);
    }

    static View section(std::string title) {
        return Text(std::move(title)).fontSize(16).bold().color(theme::accent);
    }

    View body() override {
        const Color a = Color::rgb(0x3D7EFF), b = Color::rgb(0x8B5CF6),
                    c = Color::rgb(0x10B981);

        std::vector<ui::View> chips;
        for (const char* label : {"design", "cross-platform", "c++20", "owner-drawn",
                                  "flexbox", "grid", "declarative", "zero-deps", "yopp"}) {
            chips.push_back(View(Text(label).fontSize(12.5f))
                                .padding(10, 5)
                                .background(theme::surface, 999)
                                .border(theme::outline, 1, 999));
        }

        std::vector<ui::View> tiles;
        for (int i = 1; i <= 6; ++i) {
            tiles.push_back(box(std::format("tile {}", i), i % 2 ? a : b));
        }

        return ScrollView(
            View(VStack{
                Text("Layout system").fontSize(24).bold(),

                section("justify: SpaceBetween"),
                HStack{box("A", a, 90), box("B", b, 90), box("C", c, 90)}
                    .justify(Justify::SpaceBetween).frame(460),
                section("justify: Center / SpaceEvenly"),
                HStack{box("A", a, 90), box("B", b, 90)}
                    .justify(Justify::Center).frame(460),
                HStack{box("A", a, 90), box("B", b, 90), box("C", c, 90)}
                    .justify(Justify::SpaceEvenly).frame(460),

                section("align: Stretch (cards fill the column width)"),
                VStack{box("full-width row", a), box("another", b)}
                    .align(ui::Alignment::Stretch).spacing(8).frame(460),

                section("Grid: 3 equal fr columns"),
                Grid(tiles).columns(3).gap(10).align(ui::Alignment::Stretch).frame(460),

                section("Grid: px(110) | fr(1) | fr(2)"),
                Grid{box("110px", c), box("1fr", a), box("2fr", b),
                     box("110px", c), box("1fr", a), box("2fr", b)}
                    .columns({GridTrack::px(110), GridTrack::fr(1), GridTrack::fr(2)})
                    .gap(10)
                    .align(ui::Alignment::Stretch)
                    .frame(460),

                section("Wrap (flex-wrap chips)"),
                View(Wrap(chips).spacing(8).runSpacing(8)).frame(460),

                section("ZStack + offset (badge overlay)"),
                ZStack{
                    box("layered card", theme::surface, 200, 90),
                    Center(Text("3").fontSize(11).bold())
                        .frame(22, 22)
                        .background(Color::rgb(0xE5484D), 11)
                        .offset(96, -40),
                },
            }.spacing(14).align(ui::Alignment::Start))
                .padding(24));
    }
};

int main() {
    return run<LayoutsApp>({.title = "Yopp — Layouts", .size = {560, 640}});
}
