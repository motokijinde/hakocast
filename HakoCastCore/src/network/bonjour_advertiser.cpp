#include "network/bonjour_advertiser.hpp"

#ifdef __APPLE__
#include <arpa/inet.h>
#include <dispatch/dispatch.h>
#include <dns_sd.h>

struct BonjourAdvertiser::Impl {
    DNSServiceRef ref = nullptr;
    ~Impl() { stop(); }

    bool start(int port, const std::string& serverId) {
        stop();
        TXTRecordRef txt;
        TXTRecordCreate(&txt, 0, nullptr);
        TXTRecordSetValue(&txt, "id", (uint8_t)serverId.size(), serverId.data());
        auto noop = [](DNSServiceRef, DNSServiceFlags, DNSServiceErrorType, const char*, const char*, const char*, void*) {};
        // 名前を省略するとコンピュータ名になり、同名のサーバーがあれば自動で番号が付く
        auto e = DNSServiceRegister(&ref, 0, 0, nullptr, "_hakocast._tcp", nullptr, nullptr, htons((uint16_t)port),
                                    TXTRecordGetLength(&txt), TXTRecordGetBytesPtr(&txt), noop, nullptr);
        TXTRecordDeallocate(&txt);
        if (e != kDNSServiceErr_NoError) {
            ref = nullptr;
            return false;
        }
        return DNSServiceSetDispatchQueue(ref, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0)) == kDNSServiceErr_NoError;
    }

    void stop() {
        if (ref) DNSServiceRefDeallocate(ref);
        ref = nullptr;
    }
};

BonjourAdvertiser::BonjourAdvertiser() : impl_(std::make_unique<Impl>()) {}
BonjourAdvertiser::~BonjourAdvertiser() = default;
bool BonjourAdvertiser::start(int port, const std::string& serverId) { return impl_->start(port, serverId); }
void BonjourAdvertiser::stop() { impl_->stop(); }
#elif defined(_WIN32)
#include <windows.h>
#include <windns.h>

#include <mutex>

#include "infra/utf8_path.hpp"

namespace {
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::wstring localHostName() {
    DWORD size = 0;
    GetComputerNameExW(ComputerNameDnsHostname, nullptr, &size);
    if (size == 0) return L"HakoCast";
    std::wstring name(size, L'\0');
    if (!GetComputerNameExW(ComputerNameDnsHostname, name.data(), &size)) return L"HakoCast";
    name.resize(size);
    return name;
}
}  // namespace

struct BonjourAdvertiser::Impl {
    bool registered = false;
    std::wstring instanceName;
    std::wstring hostName;
    std::wstring txtKey = L"id";
    std::wstring txtVal;
    PWSTR keys[1] = {nullptr};
    PWSTR vals[1] = {nullptr};
    DNS_SERVICE_INSTANCE instance{};
    DNS_SERVICE_CANCEL cancel{};

    ~Impl() { stop(); }

    static void WINAPI onRegister(DWORD, PVOID, PDNS_SERVICE_INSTANCE inst) {
        if (inst) DnsServiceFreeInstance(inst);
    }

    bool start(int port, const std::string& serverId) {
        stop();
        auto host = localHostName();
        instanceName = host + L"._hakocast._tcp.local";
        hostName = host + L".local";
        txtVal = utf8ToWide(serverId);
        keys[0] = txtKey.data();
        vals[0] = txtVal.data();

        instance = {};
        instance.pszInstanceName = instanceName.data();
        instance.pszHostName = hostName.data();
        instance.wPort = static_cast<WORD>(port);
        instance.dwPropertyCount = 1;
        instance.keys = keys;
        instance.values = vals;

        DNS_SERVICE_REGISTER_REQUEST req{};
        req.Version = DNS_QUERY_REQUEST_VERSION1;
        req.pServiceInstance = &instance;
        req.pRegisterCompletionCallback = onRegister;

        DWORD status = DnsServiceRegister(&req, &cancel);
        registered = (status == DNS_REQUEST_PENDING || status == ERROR_SUCCESS);
        return registered;
    }

    void stop() {
        if (!registered) return;
        DNS_SERVICE_REGISTER_REQUEST req{};
        req.Version = DNS_QUERY_REQUEST_VERSION1;
        req.pServiceInstance = &instance;
        req.pRegisterCompletionCallback = onRegister;
        DnsServiceDeRegister(&req, nullptr);
        registered = false;
    }
};

BonjourAdvertiser::BonjourAdvertiser() : impl_(std::make_unique<Impl>()) {}
BonjourAdvertiser::~BonjourAdvertiser() = default;
bool BonjourAdvertiser::start(int port, const std::string& serverId) { return impl_->start(port, serverId); }
void BonjourAdvertiser::stop() { impl_->stop(); }
#endif
