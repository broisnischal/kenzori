// Gallery — exercises Image decoding, wrapping Text, TextArea, the animation
// system, ScrollView (wheel + draggable scrollbar + PageUp/Down), and toasts.
#include <yopp/yopp.hpp>

#include <filesystem>
#include <format>

using namespace yopp;

struct GalleryApp : App {
    std::string notes = "Line one.\nLine two — use Up/Down, Enter,\nand drag to select.";
    anim::Value progress{0.15f};
    bool pumped = false;

    std::string logoPath() const {
        // gallery-logo.png next to the executable (optional).
        return (std::filesystem::path(fs::executablePath()).parent_path() /
                "gallery-logo.png")
            .string();
    }

    View filler() const {
        std::vector<ui::View> rows;
        for (int i = 1; i <= 12; ++i) {
            rows.push_back(View(HStack{
                                    Icon(icons::Document).size(14).color(theme::textDim),
                                    Text(std::format("List item {}", i)),
                                }.spacing(8))
                               .padding(10, 8)
                               .background(theme::surface, 8)
                               .frame(420));
        }
        return VStack(rows).spacing(8).align(ui::Alignment::Start);
    }

    View body() override {
        return ScrollView(
            View(VStack{
                Text("Gallery").fontSize(26).bold(),
                Text("images · multi-line text · animation · scrolling · toasts")
                    .color(theme::textDim),

                Text("Image").fontSize(17).bold().color(theme::accent),
                HStack{
                    Image(logoPath()).size(96, 96).cornerRadius(18),
                    Image(logoPath()).size(96, 96).cornerRadius(48).fit(ImageFit::Cover),
                    Image(logoPath()).size(140, 96).cornerRadius(10).fit(ImageFit::Contain),
                }.spacing(14),

                Text("Wrapping text").fontSize(17).bold().color(theme::accent),
                View(Text("This paragraph word-wraps to the width its parent offers, "
                          "which is what real layouts need for descriptions, empty "
                          "states, and settings hints. Resize the window and it "
                          "reflows with the column.")
                         .wrap()
                         .color(theme::textDim))
                    .frame(420),

                Text("TextArea").fontSize(17).bold().color(theme::accent),
                TextArea(notes, [this](std::string v) { notes = std::move(v); invalidate(); })
                    .rows(5)
                    .width(420)
                    .placeholder("Write something…")
                    .key("notes"),

                Text("Animation").fontSize(17).bold().color(theme::accent),
                HStack{
                    Button("Animate", [this] {
                        pumped = !pumped;
                        progress.animateTo(pumped ? 0.95f : 0.15f,
                                           std::chrono::milliseconds(900));
                        invalidate();
                    }),
                    Button("Toast", [this] { showToast("Saved! This is a toast."); })
                        .tint(theme::surface),
                }.spacing(10),
                ProgressBar(progress).width(420),
                Text(std::format("value: {:.2f}", float(progress))).color(theme::textDim),

                Text("Filler (scroll me — wheel, PageDown, or drag the bar)")
                    .fontSize(17).bold().color(theme::accent),
                filler(),
            }.spacing(12).align(Alignment::Start))
                .padding(24));
    }
};

int main() {
    return run<GalleryApp>({.title = "Yopp — Gallery", .size = {760, 560}});
}
