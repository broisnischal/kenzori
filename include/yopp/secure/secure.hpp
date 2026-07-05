#pragma once

#include <optional>
#include <string>

// Security primitives backed by the OS:
//   secrets   — Windows Credential Manager / macOS Keychain / libsecret.
//               The OS encrypts at rest and scopes access to the user account,
//               which is the right home for API tokens, refresh tokens, and
//               saved credentials (never write those to plain config files).
//   instances — cross-process single-instance locking.

namespace yopp::secure {

// `service` groups secrets per app (e.g. "com.example.myapp"); `account`
// names the entry (e.g. "api-token" or a user email).
bool storeSecret(const std::string& service, const std::string& account,
                 const std::string& secret);
std::optional<std::string> loadSecret(const std::string& service,
                                      const std::string& account);
bool deleteSecret(const std::string& service, const std::string& account);

// Holds an OS-level named lock for the lifetime of the object. Use it to
// enforce a single running instance of your app:
//
//   yopp::secure::InstanceLock lock("com.example.myapp");
//   if (!lock.acquired()) return 0; // another instance is running
class InstanceLock {
public:
    explicit InstanceLock(const std::string& name);
    ~InstanceLock();

    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;

    bool acquired() const { return acquired_; }

private:
    void* handle_ = nullptr;
    bool acquired_ = false;
};

} // namespace yopp::secure
