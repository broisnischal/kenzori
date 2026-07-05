// Device dashboard — exercises the whole application stack:
// async HTTP, device/hardware info, clipboard, secure storage, text input,
// checkboxes, sliders, and scrolling.
#include <yopp/yopp.hpp>

#include <format>

using namespace yopp;

struct DevicesApp : App {
    // Enforce a single running instance of this app.
    secure::InstanceLock lock{"dev.yopp.examples.devices"};

    std::string httpStatus = "press Fetch to GET https://api.github.com/zen";
    std::string name;
    std::string secretStatus = "no secret operations yet";
    bool notifications = true;
    float volume = 0.6f;

    void onStart() override {
        if (!lock.acquired()) {
            httpStatus = "note: another instance is already running";
            invalidate();
        }
    }

    void doFetch() {
        httpStatus = "fetching…";
        invalidate();
        net::fetch("https://api.github.com/zen", [this](net::HttpResponse r) {
            // We're on the UI thread here — safe to touch state directly.
            httpStatus = r.ok() ? std::format("HTTP {}: \"{}\"", r.status, r.body)
                                : std::format("failed: {} {}", r.status, r.error);
            invalidate();
        });
    }

    View row(std::string label, View control) {
        return HStack{
            Text(std::move(label)).color(theme::textDim).frame(130),
            control,
        }.spacing(10).align(Alignment::Center);
    }

    View body() override {
        const auto sys = device::systemInfo();
        const auto bat = device::battery();
        const auto screens = device::displays();

        const std::string batteryLine =
            !bat.hasBattery ? "no battery (desktop)"
                            : std::format("{}%{}", bat.percent, bat.charging ? " (charging)" : "");

        std::string displayLine;
        for (const auto& d : screens) {
            displayLine += std::format("{}{}x{} @{}x", displayLine.empty() ? "" : ", ",
                                       int(d.bounds.w), int(d.bounds.h), d.scale);
        }

        return ScrollView(
            VStack{
                Text("Device Dashboard").fontSize(28).bold(),
                Text("yopp system services demo").color(theme::textDim),

                Text("System").fontSize(18).bold().color(theme::accent),
                row("OS", Text(std::format("{} {}", sys.osName, sys.osVersion))),
                row("Machine", Text(std::format("{} ({})", sys.machineName, sys.userName))),
                row("Hardware", Text(std::format("{} cores, {:.1f} GB RAM", sys.cpuCores,
                                                 double(sys.totalRamBytes) / (1 << 30)))),
                row("Battery", Text(batteryLine)),
                row("Displays", Text(displayLine)),

                Text("Network").fontSize(18).bold().color(theme::accent),
                HStack{
                    Button("Fetch", [this] { doFetch(); }),
                    Button("Open in browser",
                           [] { device::openUrl("https://api.github.com/zen"); })
                        .tint(theme::surface),
                }.spacing(10),
                Text(httpStatus).color(theme::textDim),

                Text("Input & clipboard").fontSize(18).bold().color(theme::accent),
                TextField(name, [this](std::string v) {
                    name = std::move(v);
                    invalidate();
                }).placeholder("type your name…").width(280).key("name"),
                HStack{
                    Button("Copy",
                           [this] {
                               device::setClipboardText(name);
                               device::beep();
                           })
                        .tint(theme::surface),
                    Button("Paste",
                           [this] {
                               name = device::clipboardText();
                               invalidate();
                           })
                        .tint(theme::surface),
                    Text(name.empty() ? "(empty)" : "hello, " + name).color(theme::textDim),
                }.spacing(10),

                Text("Secure storage").fontSize(18).bold().color(theme::accent),
                HStack{
                    Button("Save secret",
                           [this] {
                               const bool ok = secure::storeSecret("dev.yopp.examples",
                                                                   "api-token", name);
                               secretStatus = ok ? "stored in OS credential vault"
                                                 : "store failed";
                               invalidate();
                           }),
                    Button("Load",
                           [this] {
                               auto s = secure::loadSecret("dev.yopp.examples", "api-token");
                               secretStatus = s ? "loaded: \"" + *s + "\"" : "no secret stored";
                               invalidate();
                           })
                        .tint(theme::surface),
                    Button("Delete",
                           [this] {
                               secure::deleteSecret("dev.yopp.examples", "api-token");
                               secretStatus = "deleted";
                               invalidate();
                           })
                        .tint(theme::surface),
                }.spacing(10),
                Text(secretStatus).color(theme::textDim),

                Text("Controls").fontSize(18).bold().color(theme::accent),
                Checkbox("Enable notifications", notifications,
                         [this](bool v) {
                             notifications = v;
                             invalidate();
                         }),
                row(std::format("Volume {}%", int(volume * 100)),
                    Slider(volume, [this](float v) {
                        volume = v;
                        invalidate();
                    }).width(220)),
                row("", ProgressBar(volume).width(220)),

                Text(std::format("data dir: {}", fs::appDataDir("yopp-devices")))
                    .color(theme::textDim)
                    .fontSize(12),
            }
                .spacing(12)
                .align(Alignment::Start)
                .padding(24));
    }
};

int main() {
    return run<DevicesApp>({.title = "Yopp — Device Dashboard", .size = {620, 640}});
}
