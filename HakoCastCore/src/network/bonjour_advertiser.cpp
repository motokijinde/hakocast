#include "network/bonjour_advertiser.hpp"

#include <arpa/inet.h>

bool BonjourAdvertiser::start(int port, const std::string& serverId) {
    stop();
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, nullptr);
    TXTRecordSetValue(&txt, "id", (uint8_t)serverId.size(), serverId.data());
    auto noop = [](DNSServiceRef, DNSServiceFlags, DNSServiceErrorType, const char*, const char*, const char*, void*) {};
    // 名前を省略するとコンピュータ名になり、同名のサーバーがあれば自動で番号が付く
    auto e = DNSServiceRegister(&ref_, 0, 0, nullptr, "_hakocast._tcp", nullptr, nullptr, htons((uint16_t)port),
                                TXTRecordGetLength(&txt), TXTRecordGetBytesPtr(&txt), noop, nullptr);
    TXTRecordDeallocate(&txt);
    if (e != kDNSServiceErr_NoError) {
        ref_ = nullptr;
        return false;
    }
    return DNSServiceSetDispatchQueue(ref_, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0)) == kDNSServiceErr_NoError;
}
void BonjourAdvertiser::stop() {
    if (ref_) DNSServiceRefDeallocate(ref_);
    ref_ = nullptr;
}
