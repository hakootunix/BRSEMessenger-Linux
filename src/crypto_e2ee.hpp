#pragma once
#include <string>
#include <utility>

namespace brse {

class CryptoE2EE {
public:
    static std::string sha256Hex(const std::string& input);
    static std::string generateUuidV4();
    static std::string normalizeAlias(const std::string& raw);
    static std::string encryptMessage(const std::string& plainText, const std::string& roomId);
    static std::pair<std::string, bool> decryptMessage(const std::string& payload, const std::string& roomId);
};

} // namespace brse
