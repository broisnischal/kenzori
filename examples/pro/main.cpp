// Pro — the application-shell features: context menus, tooltips, virtualized
// ListView, file dialogs, drag-and-drop, tray + notifications, multi-window,
// screen transitions, and soft-wrapped TextArea.
#include <yopp/yopp.hpp>

#include <format>

using namespace yopp;

struct MiniApp : App {
    View body() override {
        return Center(VStack{
            Text("Second window").fontSize(20).bold(),
            Text("Each window runs its own App.").color(theme::textDim),
            Button("Close", [this] { quit(); }), // quits when last window closes
        }.spacing(12));
    }
};

struct ProApp : App {
    std::string status = "right-click the card · hover the buttons · drop a file here";
    std::string notes =
        "This textarea soft-wraps long lines now, so a sentence like this one keeps "
        "flowing onto the next visual line without any manual breaks.";
    int selectedRow = -1;

    void onStart() override {
        tray::show("Yopp Pro demo",
                   [this] {
                       status = "tray icon clicked";
                       invalidate();
                   },
                   {{"Say hello", [this] { showToast("Hello from the tray!"); }},
                    {"Quit", [this] { quit(); }}});
    }

    void onFilesDropped(const std::vector<std::string>& paths, Point) override {
        status = std::format("dropped: {}", paths.empty() ? "?" : paths.front());
        invalidate();
    }

    View detailScreen(int row) {
        return Center(VStack{
            HStack{
                Icon(icons::Back).size(14).color(theme::textDim),
                Text("Back").fontSize(13.5f).color(theme::textDim),
            }.spacing(6).padding(4).onTap([this] { pop(); }),
            Text(std::format("Detail for row {}", row)).fontSize(22).bold(),
            Text("Pushed with an animated screen transition.").color(theme::textDim),
        }.spacing(12).align(ui::Alignment::Start));
    }

    View body() override {
        return ScrollView(
            View(VStack{
                Text("Pro features").fontSize(24).bold(),
                Text(status).fontSize(13).color(theme::textDim),

                HStack{
                    Button("Open file…",
                           [this] {
                               auto f = dialogs::openFile({{"Images", "*.png;*.jpg"},
                                                           {"All files", "*.*"}});
                               status = f ? "picked: " + *f : "dialog cancelled";
                               invalidate();
                           })
                        .tooltip("Native IFileDialog"),
                    Button("New window",
                           [] {
                               openWindow(std::make_unique<MiniApp>(),
                                          {.title = "Yopp — Second window",
                                           .size = {380, 240}});
                           })
                        .tint(theme::surface)
                        .tooltip("Each window runs its own App"),
                    Button("Notify",
                           [] { tray::notify("Yopp", "Native notification from yopp."); })
                        .tint(theme::surface)
                        .tooltip("Balloon/toast via the tray icon"),
                }.spacing(10),

                Text("Context menu").fontSize(16).bold().color(theme::accent),
                View(Center(Text("right-click me").color(theme::textDim))
                         .frame(460, 64)
                         .background(theme::surface, 10)
                         .border(theme::outline, 1, 10))
                    .onContextMenu([this](Point pos) {
                        showPopup(pos, [this] {
                            return Menu({
                                {"Copy", [this] { showToast("Copied!"); }},
                                {"Rename…", [this] { showToast("Rename clicked"); }},
                                {"Delete", [this] { showToast("Deleted (not really)"); }},
                            });
                        });
                    }),

                Text("Virtualized list (100,000 rows)")
                    .fontSize(16).bold().color(theme::accent),
                View(ListView(100000,
                              [this](int i) {
                                  return View(HStack{
                                                  Icon(icons::Document)
                                                      .size(13)
                                                      .color(theme::textDim),
                                                  Text(std::format("Row {}", i))
                                                      .fontSize(13.5f),
                                                  Spacer(),
                                                  Text(i == selectedRow ? "selected" : "")
                                                      .fontSize(12)
                                                      .color(theme::accent),
                                              }.spacing(8))
                                      .padding(10, 0)
                                      .background(i % 2 ? colors::transparent
                                                        : Color::rgba(0xFFFFFF, 8))
                                      .onTap([this, i] {
                                          selectedRow = i;
                                          push([this, i] { return detailScreen(i); });
                                      });
                              })
                         .itemHeight(32))
                    .frame(460, 240)
                    .border(theme::outline, 1, 8),

                Text("Soft-wrapping TextArea").fontSize(16).bold().color(theme::accent),
                TextArea(notes, [this](std::string v) { notes = std::move(v); invalidate(); })
                    .rows(4)
                    .width(460)
                    .key("notes"),
            }.spacing(12).align(ui::Alignment::Start))
                .padding(24));
    }
};

int main() {
    return run<ProApp>({.title = "Yopp — Pro", .size = {560, 660}});
}
