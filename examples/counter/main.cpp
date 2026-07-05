// Counter — demonstrates state-driven rebuilds, stacks, spacing, and modifiers.
#include <yopp/yopp.hpp>

#include <format>

using namespace yopp;

struct CounterApp : App {
    int count = 0;

    View body() override {
        return Center(
            VStack{
                Text("Yopp").fontSize(34).bold(),
                Text("cross-platform UI, drawn from scratch").color(theme::textDim),
                Text(std::format("{}", count)).fontSize(64).bold().color(theme::accent),
                HStack{
                    Button("−", [this] { count--; invalidate(); }).fontSize(20),
                    Button("Reset", [this] { count = 0; invalidate(); }).tint(theme::surface),
                    Button("+", [this] { count++; invalidate(); }).fontSize(20),
                }.spacing(10),
            }.spacing(18)
        );
    }
};

int main() {
    return run<CounterApp>({.title = "Yopp — Counter", .size = {520, 440}});
}
