// The smallest possible yopp app.
#include <yopp/yopp.hpp>

using namespace yopp;

struct HelloApp : App {
    View body() override {
        return Center(Text("Hello, Yopp!").fontSize(28));
    }
};

int main() {
    return run<HelloApp>({.title = "Hello", .size = {420, 260}});
}
