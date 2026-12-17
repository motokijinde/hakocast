#pragma once
#include <dns_sd.h>

#include <string>

// _hakocast._tcp として自動検出に応答する。TXT には SERVER_ID だけを載せ、トークンは含めない
class BonjourAdvertiser {
public:
    ~BonjourAdvertiser() { stop(); }
    bool start(int port, const std::string& serverId);
    void stop();

private:
    DNSServiceRef ref_ = nullptr;
};
