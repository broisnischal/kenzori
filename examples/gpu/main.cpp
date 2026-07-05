// GPU — the same declarative UI, rendered by the hardware-accelerated
// Direct2D canvas instead of the software rasterizer. Only one line differs
// from a normal app: AppConfig::renderer = Renderer::Gpu.
#include <yopp/yopp.hpp>

#include <format>

using namespace yopp;

struct GpuApp : App {
    int count = 0;
    float slider = 0.4f;
    bool on = true;

    View body() override {
        std::vector<ui::View> tiles;
        for (int i = 1; i <= 6; ++i) {
            tiles.push_back(Center(Text(std::format("tile {}", i)).fontSize(13).bold())
                                .frame({}, 46)
                                .background(i % 2 ? theme::accent : Color::rgb(0x8B5CF6), 10));
        }

        return ScrollView(
            View(VStack{
                Text("GPU canvas (Direct2D)").fontSize(24).bold(),
                Text("hardware-accelerated — rounded rects, text, grid, controls")
                    .color(theme::textDim),

                HStack{
                    Button(std::format("Clicked {}", count),
                           [this] { count++; invalidate(); }),
                    Switch(on, [this](bool v) { on = v; invalidate(); }),
                    Text(on ? "on" : "off").color(theme::textDim),
                }.spacing(12).align(Alignment::Center),

                Slider(slider, [this](float v) { slider = v; invalidate(); }).width(300),
                ProgressBar(slider).width(300),

                Text("Grid").fontSize(16).bold().color(theme::accent),
                Grid(tiles).columns(3).gap(10).align(Alignment::Stretch).frame(440),

                View(Text("Rounded card with a clipped, gamma-lit label rendered "
                          "entirely on the GPU via Direct2D + DirectWrite.")
                         .wrap()
                         .color(theme::text))
                    .frame(440)
                    .padding(16)
                    .background(theme::surface, 14)
                    .border(theme::outline, 1, 14),
            }.spacing(14).align(Alignment::Start))
                .padding(24));
    }
};

int main() {
    return run<GpuApp>({.title = "Yopp — GPU (Direct2D)",
                        .size = {540, 620},
                        .renderer = Renderer::Gpu});
}
