#include "crypto_e2ee.hpp"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <vector>
#include <sstream>
#include <iomanip>
#include <cctype>
#include <cstring>

namespace brse {

namespace {
constexpr const char* ENCRYPTED_PREFIX = "enc:v1:";
constexpr const char* APP_SALT = "BRSE-LABS-E2EE-SALT-2026";

std::string toBase64(const unsigned char* data, size_t len) {
    if (len == 0) return "";
    size_t outLen = 4 * ((len + 2) / 3);
    std::string out(outLen, '\0');
    int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data, static_cast<int>(len));
    if (written > 0) out.resize(static_cast<size_t>(written));
    return out;
}

std::vector<unsigned char> fromBase64(const std::string& b64) {
    if (b64.empty()) return {};
    std::vector<unsigned char> out((b64.size() * 3) / 4 + 4);
    int len = EVP_DecodeBlock(out.data(), reinterpret_cast<const unsigned char*>(b64.data()), static_cast<int>(b64.size()));
    if (len < 0) return {};
    size_t pad = 0;
    if (!b64.empty() && b64.back() == '=') pad++;
    if (b64.size() > 1 && b64[b64.size() - 2] == '=') pad++;
    if (static_cast<size_t>(len) >= pad) out.resize(static_cast<size_t>(len) - pad);
    return out;
}

std::vector<unsigned char> deriveRoomKey(const std::string& roomId) {
    std::string pass = "BRSE-DEFAULT-KEY::" + roomId;
    std::vector<unsigned char> key(32);
    PKCS5_PBKDF2_HMAC(
        pass.c_str(), static_cast<int>(pass.size()),
        reinterpret_cast<const unsigned char*>(APP_SALT), static_cast<int>(std::strlen(APP_SALT)),
        100000,
        EVP_sha256(),
        32,
        key.data()
    );
    return key;
}
} // namespace

std::string CryptoE2EE::sha256Hex(const std::string& input) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(input.data()), input.size(), hash);
    std::ostringstream oss;
    for (unsigned char b : hash) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    }
    return oss.str();
}

std::string CryptoE2EE::generateUuidV4() {
    unsigned char buf[16];
    RAND_bytes(buf, 16);
    buf[6] = (buf[6] & 0x0F) | 0x40;
    buf[8] = (buf[8] & 0x3F) | 0x80;
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) oss << "-";
        oss << std::setw(2) << static_cast<int>(buf[i]);
    }
    return oss.str();
}

std::string CryptoE2EE::normalizeAlias(const std::string& raw) {
    std::string out;
    for (unsigned char c : raw) {
        if (c == '@') continue;
        if (std::isspace(c)) out.push_back('_');
        else if (std::isalnum(c) || c == '.' || c == '_' || c == '-') out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string CryptoE2EE::encryptMessage(const std::string& plainText, const std::string& roomId) {
    if (plainText.empty()) return "";
    auto key = deriveRoomKey(roomId);
    unsigned char iv[12];
    RAND_bytes(iv, sizeof(iv));

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    std::vector<unsigned char> cipher(plainText.size() + 16);
    int len = 0, totalLen = 0;

    EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr);
    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr);
    EVP_EncryptInit_ex(ctx, nullptr, nullptr, key.data(), iv);
    EVP_EncryptUpdate(ctx, cipher.data(), &len, reinterpret_cast<const unsigned char*>(plainText.data()), static_cast<int>(plainText.size()));
    totalLen = len;
    EVP_EncryptFinal_ex(ctx, cipher.data() + len, &len);
    totalLen += len;
    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, cipher.data() + totalLen);
    totalLen += 16;
    cipher.resize(static_cast<size_t>(totalLen));
    EVP_CIPHER_CTX_free(ctx);

    return std::string(ENCRYPTED_PREFIX) + toBase64(iv, 12) + ":" + toBase64(cipher.data(), cipher.size());
}

std::pair<std::string, bool> CryptoE2EE::decryptMessage(const std::string& payload, const std::string& roomId) {
    if (payload.rfind(ENCRYPTED_PREFIX, 0) != 0) return {payload, false};
    std::string body = payload.substr(std::strlen(ENCRYPTED_PREFIX));
    auto sep = body.find(':');
    if (sep == std::string::npos) return {"[Mensagem Cifrada E2EE]", true};

    auto iv = fromBase64(body.substr(0, sep));
    auto cipherAndTag = fromBase64(body.substr(sep + 1));
    if (iv.size() != 12 || cipherAndTag.size() < 16) return {"[Mensagem Cifrada E2EE]", true};

    size_t cipherLen = cipherAndTag.size() - 16;
    const unsigned char* tag = cipherAndTag.data() + cipherLen;
    auto key = deriveRoomKey(roomId);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    std::vector<unsigned char> plain(cipherLen + 1);
    int len = 0, totalLen = 0;

    EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr);
    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr);
    EVP_DecryptInit_ex(ctx, nullptr, nullptr, key.data(), iv.data());
    EVP_DecryptUpdate(ctx, plain.data(), &len, cipherAndTag.data(), static_cast<int>(cipherLen));
    totalLen = len;
    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, const_cast<unsigned char*>(tag));
    int ok = EVP_DecryptFinal_ex(ctx, plain.data() + len, &len);
    EVP_CIPHER_CTX_free(ctx);

    if (ok <= 0) return {"[Mensagem Cifrada E2EE]", true};
    totalLen += len;
    return {std::string(reinterpret_cast<char*>(plain.data()), static_cast<size_t>(totalLen)), true};
}

} // namespace brse
