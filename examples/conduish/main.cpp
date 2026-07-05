// Conduish — a realistic sign-in screen built with yopp.
// Demonstrates: icon library, password masking, .onTap() links, secure
// credential storage for "Remembered accounts", and composed layouts.
#include <yopp/yopp.hpp>

using namespace yopp;

namespace pal {
constexpr Color bg = Color::rgb(0x0A0A0C);
constexpr Color tile = Color::rgb(0x1D1D22);
constexpr Color tileGlyph = Color::rgb(0xB9BAC3);
constexpr Color label = Color::rgb(0xC9CAD1);
constexpr Color required = Color::rgb(0xE5484D);
constexpr Color rowBg = Color::rgb(0x16161A);
constexpr Color chipBg = Color::rgb(0x2B2B31);
constexpr Color button = Color::rgb(0xE9E9EB);
constexpr Color buttonText = Color::rgb(0x141416);
constexpr Color link = Color::rgb(0xEDEDEF);
constexpr Color avatar = Color::rgb(0x3B82F6);
} // namespace pal

constexpr float kColumn = 320;
constexpr const char* kService = "dev.yopp.conduish";

struct ConduishApp : App {
    std::string email, password, status;
    std::string remembered; // username saved in the OS credential vault

    void onStart() override {
        if (auto user = secure::loadSecret(kService, "remembered-user")) {
            remembered = *user;
            invalidate();
        }
    }

    void signIn() {
        if (email.empty() || password.empty()) {
            status = "Please fill in both fields.";
            invalidate();
            return;
        }
        secure::storeSecret(kService, "remembered-user", email);
        secure::storeSecret(kService, "cred:" + email, password);
        remembered = email;
        password.clear();
        status.clear();
        showOverlay([this] {
            return dialog("Signed in", "Welcome back, " + remembered +
                                           "! Credentials are in the OS vault.");
        });
    }

    void forget() {
        secure::deleteSecret(kService, "cred:" + remembered);
        secure::deleteSecret(kService, "remembered-user");
        remembered.clear();
        status = "Remembered account removed.";
        invalidate();
    }

    static View fieldLabel(const std::string& text) {
        return HStack{
            Text(text).fontSize(13.5f).color(pal::label),
            Text("*").fontSize(13.5f).color(pal::required),
        }.spacing(2);
    }

    static View link(std::string text, std::function<void()> onClick) {
        return Text(std::move(text)).fontSize(13.5f).color(pal::link).onTap(std::move(onClick));
    }

    View dialog(std::string title, std::string message) {
        return View(VStack{
                        Text(std::move(title)).fontSize(17).bold(),
                        Text(std::move(message)).fontSize(13.5f).color(theme::textDim),
                        Button("OK", [this] { dismissOverlay(); }).frame(200),
                    }.spacing(14))
            .padding(26)
            .background(Color::rgb(0x1A1A1F), 14)
            .border(theme::outline, 1, 14);
    }

    // --- Sign-up screen (pushed onto the navigation stack) ------------------
    std::string suEmail, suPass;
    int suRole = -1;
    bool suUpdates = true;
    int suPlan = 0;

    View signupScreen() {
        return Center(
            VStack{
                HStack{
                    Icon(icons::Back).size(14).color(theme::textDim),
                    Text("Back").fontSize(13.5f).color(theme::textDim),
                }.spacing(6).padding(4).onTap([this] { pop(); }),
                Spacer().frame({}, 4),
                Text("Create your account").fontSize(20).bold(),
                Text("Takes less than a minute.").fontSize(13.5f).color(theme::textDim),
                Spacer().frame({}, 6),

                fieldLabel("Email"),
                TextField(suEmail, [this](std::string v) { suEmail = std::move(v); invalidate(); })
                    .placeholder("you@company.com").width(kColumn).key("su-email"),
                fieldLabel("Password"),
                TextField(suPass, [this](std::string v) { suPass = std::move(v); invalidate(); })
                    .placeholder("Choose a password...").password().width(kColumn).key("su-pass"),
                fieldLabel("Role"),
                Select({"Developer", "Designer", "Product", "Founder"}, suRole,
                       [this](int i) { suRole = i; invalidate(); })
                    .placeholder("Select your role…").width(kColumn),

                Spacer().frame({}, 2),
                HStack{
                    Radio("Free", suPlan == 0, [this] { suPlan = 0; invalidate(); }),
                    Radio("Pro", suPlan == 1, [this] { suPlan = 1; invalidate(); }),
                    Radio("Team", suPlan == 2, [this] { suPlan = 2; invalidate(); }),
                }.spacing(16),
                HStack{
                    Switch(suUpdates, [this](bool v) { suUpdates = v; invalidate(); }),
                    Text("Email me product updates").fontSize(13.5f).color(pal::label),
                }.spacing(8),

                Spacer().frame({}, 6),
                Button("Create account",
                       [this] {
                           showOverlay([this] {
                               return dialog("Welcome to Conduish 🎉",
                                             "Account created for " +
                                                 (suEmail.empty() ? "you" : suEmail) + ".");
                           });
                       })
                    .tint(pal::button).textColor(pal::buttonText).cornerRadius(9)
                    .frame(kColumn),
            }.spacing(9).align(Alignment::Start));
    }

    View rememberedRow() {
        const std::string initial = remembered.substr(0, 1);
        return HStack{
            Center(Text(initial).fontSize(12).bold()).frame(24, 24).background(pal::avatar, 12),
            Text(remembered).fontSize(14),
            Spacer(),
            HStack{
                Icon(icons::Lock).size(11).color(pal::label),
                Text("Locked").fontSize(11.5f).color(pal::label),
            }.spacing(4).padding(8, 4).background(pal::chipBg, 5),
            Icon(icons::Delete)
                .size(14)
                .color(theme::textDim)
                .padding(4)
                .onTap([this] { forget(); }),
        }
            .spacing(10)
            .align(Alignment::Center)
            .padding(10, 7)
            .background(pal::rowBg, 8)
            .frame(kColumn)
            .onTap([this] {
                email = remembered;
                status = "Enter the password for " + remembered + ".";
                invalidate();
            });
    }

    View body() override {
        std::vector<ui::View> column;

        column.push_back(Center(Icon(icons::Contact).size(22).color(pal::tileGlyph))
                             .frame(44, 44)
                             .background(pal::tile, 10));
        column.push_back(Spacer().frame({}, 6));
        column.push_back(Text("Sign in to your account").fontSize(20).bold());
        column.push_back(HStack{
            Text("No account?").fontSize(13.5f).color(theme::textDim),
            link("Create one", [this] { push([this] { return signupScreen(); }); }),
        }.spacing(5));
        column.push_back(Spacer().frame({}, 10));

        column.push_back(fieldLabel("Email or username"));
        column.push_back(TextField(email,
                                   [this](std::string v) {
                                       email = std::move(v);
                                       invalidate();
                                   })
                             .placeholder("Enter email or username...")
                             .width(kColumn)
                             .key("email"));
        column.push_back(Spacer().frame({}, 4));

        column.push_back(fieldLabel("Password"));
        column.push_back(TextField(password,
                                   [this](std::string v) {
                                       password = std::move(v);
                                       invalidate();
                                   })
                             .placeholder("Enter password...")
                             .password()
                             .width(kColumn)
                             .key("password")
                             .onSubmit([this](std::string) { signIn(); }));
        column.push_back(Spacer().frame({}, 8));

        column.push_back(Button("Sign in", [this] { signIn(); })
                             .tint(pal::button)
                             .textColor(pal::buttonText)
                             .cornerRadius(9)
                             .frame(kColumn));

        if (!status.empty()) {
            column.push_back(Text(status).fontSize(12.5f).color(theme::textDim));
        }

        if (!remembered.empty()) {
            column.push_back(Spacer().frame({}, 6));
            column.push_back(Text("Remembered accounts").fontSize(13).color(theme::textDim));
            column.push_back(rememberedRow());
        }

        column.push_back(Spacer().frame({}, 10));
        column.push_back(
            Center(HStack{
                Text("By continuing, you agree to our").fontSize(13).color(theme::textDim),
                link("terms of service",
                     [] { device::openUrl("https://example.com/terms"); }),
            }.spacing(4)).frame(kColumn));
        column.push_back(
            Center(HStack{
                Text("and").fontSize(13).color(theme::textDim),
                link("privacy policy", [] { device::openUrl("https://example.com/privacy"); }),
                Text(".").fontSize(13).color(theme::textDim),
            }.spacing(4)).frame(kColumn));

        return Center(VStack(column).spacing(8).align(Alignment::Start));
    }
};

int main() {
    secure::InstanceLock lock("dev.yopp.conduish");
    if (!lock.acquired()) return 0; // already running

    // Rebrand every widget (fields, outlines, backgrounds) to match the
    // Conduish design language.
    theme::windowBackground = pal::bg;
    theme::surface = Color::rgb(0x131316);
    theme::outline = Color::rgb(0x2E2E33);

    return run<ConduishApp>({
        .title = "Conduish v0.1.0",
        .size = {800, 615},
        .background = pal::bg,
    });
}
