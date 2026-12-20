#pragma once
#include <memory>
#include <string>

// _hakocast._tcp として自動検出に応答する。TXT には SERVER_ID だけを載せ、トークンは含めない
class BonjourAdvertiser {
public:
    BonjourAdvertiser();
    ~BonjourAdvertiser();
    bool start(int port, const std::string& serverId);
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
