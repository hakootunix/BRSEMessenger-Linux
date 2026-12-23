#include "supabase_client.hpp"
#include "crypto_e2ee.hpp"
#include <curl/curl.h>
#include <regex>
#include <set>

namespace brse {

namespace {
size_t writeCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    static_cast<std::string*>(userp)->append(static_cast<char*>(contents), total);
    return total;
}

std::string jsonExtractString(const std::string& json, const std::string& key) {
    std::regex re("\"" + key + "\"\\s*:\\s*\"((?:[^\"\\\\]|\\\\.)*)\"");
    std::smatch m;
    if (std::regex_search(json, m, re) && m.size() > 1) {
        std::string val = m[1].str();
        std::string unescaped;
        for (size_t i = 0; i < val.size(); ++i) {
            if (val[i] == '\\' && i + 1 < val.size()) {
                char next = val[++i];
                if (next == 'n') unescaped.push_back('\n');
                else if (next == 'r') unescaped.push_back('\r');
                else if (next == 't') unescaped.push_back('\t');
                else unescaped.push_back(next);
            } else {
                unescaped.push_back(val[i]);
            }
        }
        return unescaped;
    }
    return "";
}

std::string jsonEscape(const std::string& raw) {
    std::string out;
    for (char c : raw) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}
} // namespace

SupabaseClient::SupabaseClient()
    : url_("https://supabase.co"),
      anonKey_("eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJpc3MiOiJzdXBhYmFzZSIsInJlZiI6ImVkbXZ1YmJyaWVzZWhhenVnbHp5Iiwicm9sZSI6ImFub24iLCJpYXQiOjE3OTYyNjI2OTQsImV4cCI6MjExMTgzODY5NH0.e3lU379MqJO5mee7KUXOZ4AYJLzxAa3sI9FEhx5ByWs") {}

std::string SupabaseClient::httpRequest(const std::string& method, const std::string& endpoint, const std::string& body, const std::string& bearerToken) {
    CURL* curl = curl_easy_init();
    if (!curl) return "";

    std::string response;
    std::string fullUrl = url_ + endpoint;
    struct curl_slist* headers = nullptr;
    std::string apiHeader = "apikey: " + anonKey_;
    headers = curl_slist_append(headers, apiHeader.c_str());
    headers = curl_slist_append(headers, "Content-Type: application/json");

    std::string authHeader;
    if (!bearerToken.empty()) {
        authHeader = "Authorization: Bearer " + bearerToken;
        headers = curl_slist_append(headers, authHeader.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, fullUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);

    if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    }

    curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return response;
}

bool SupabaseClient::signInWithEmail(const std::string& email, const std::string& password, UserSession& outSession, std::string& outError) {
    std::string payload = "{\"email\":\"" + jsonEscape(email) + "\",\"password\":\"" + jsonEscape(password) + "\"}";
    std::string resp = httpRequest("POST", "/auth/v1/token?grant_type=password", payload, "");
    std::string token = jsonExtractString(resp, "access_token");
    if (token.empty()) {
        std::string err = jsonExtractString(resp, "error_description");
        if (err.empty()) err = jsonExtractString(resp, "msg");
        outError = err.empty() ? "Falha ao autenticar no Supabase." : err;
        return false;
    }

    outSession.accessToken = token;
    outSession.userId = jsonExtractString(resp, "id");
    outSession.email = email;
    std::string dn = jsonExtractString(resp, "display_name");
    if (dn.empty()) dn = jsonExtractString(resp, "full_name");
    if (dn.empty()) dn = email.substr(0, email.find('@'));
    outSession.displayName = dn;
    outSession.alias = CryptoE2EE::normalizeAlias(dn);
    outSession.planTier = (resp.find("\"role\":\"admin\"") != std::string::npos) ? "admin" : "community";

    if (!outSession.userId.empty()) {
        std::string profResp = httpRequest("GET", "/rest/v1/profiles?id=eq." + outSession.userId + "&select=display_name,alias,plan_tier", "", token);
        std::string pDn = jsonExtractString(profResp, "display_name");
        std::string pAl = jsonExtractString(profResp, "alias");
        std::string pTier = jsonExtractString(profResp, "plan_tier");
        if (!pDn.empty()) outSession.displayName = pDn;
        if (!pAl.empty()) outSession.alias = pAl;
        if (!pTier.empty() && outSession.planTier != "admin") outSession.planTier = pTier;
    }
    return true;
}

std::vector<RoomInfo> SupabaseClient::fetchRooms(const UserSession& session) {
    std::vector<RoomInfo> rooms = {
        {"geral", "comunidade-geral", "Canais da Comunidade"},
        {"cpp-rust", "cpp23-rust-nativo", "Canais da Comunidade"},
        {"protheus", "totvs-protheus-advpl", "Canais da Comunidade"},
        {"corp-ops", "Workspace Empresa (Operacoes)", "Workspace B2B / ERP"}
    };

    std::string dmResp = httpRequest("GET", "/rest/v1/chat_messages?room_id=ilike.dm-*&select=room_id&order=created_at.desc&limit=60", "", session.accessToken);
    std::regex re("\"room_id\"\\s*:\\s*\"([^\"]+)\"");
    std::set<std::string> seen = {"geral", "cpp-rust", "protheus", "corp-ops"};
    std::string myAlias = session.alias;

    auto begin = std::sregex_iterator(dmResp.begin(), dmResp.end(), re);
    auto end = std::sregex_iterator();
    for (auto it = begin; it != end; ++it) {
        std::string rid = (*it)[1].str();
        if (seen.contains(rid)) continue;
        if (!myAlias.empty() && rid.find(myAlias) != std::string::npos) {
            seen.insert(rid);
            rooms.push_back({rid, "Direto (" + rid + ")", "Workspace B2B / ERP"});
        }
    }
    return rooms;
}

std::vector<ChatMessage> SupabaseClient::fetchMessages(const UserSession& session, const std::string& roomId) {
    std::vector<ChatMessage> out;
    std::string resp = httpRequest("GET", "/rest/v1/chat_messages?room_id=eq." + roomId + "&select=id,sender,text,created_at&order=created_at.asc&limit=100", "", session.accessToken);

    std::vector<std::string> items;
    int depth = 0;
    size_t start = std::string::npos;
    bool inStr = false;
    for (size_t i = 0; i < resp.size(); ++i) {
        char c = resp[i];
        if (c == '"' && (i == 0 || resp[i - 1] != '\\')) inStr = !inStr;
        if (!inStr) {
            if (c == '{') { if (depth++ == 0) start = i; }
            else if (c == '}') {
                if (--depth == 0 && start != std::string::npos) {
                    items.push_back(resp.substr(start, i - start + 1));
                    start = std::string::npos;
                }
            }
        }
    }
    for (const auto& item : items) {
        if (item.find("\"sender\"") == std::string::npos) continue;
        ChatMessage m;
        m.id = jsonExtractString(item, "id");
        m.roomId = roomId;
        m.sender = jsonExtractString(item, "sender");
        std::string rawText = jsonExtractString(item, "text");
        auto [clearText, enc] = CryptoE2EE::decryptMessage(rawText, roomId);
        m.text = clearText;
        m.encrypted = enc;
        std::string created = jsonExtractString(item, "created_at");
        if (created.size() >= 16) m.time = created.substr(11, 5);
        out.push_back(m);
    }
    return out;
}

bool SupabaseClient::sendMessage(const UserSession& session, const std::string& roomId, const std::string& plainText) {
    if (plainText.empty()) return false;
    std::string cipher = CryptoE2EE::encryptMessage(plainText, roomId);
    std::string body = "{\"room_id\":\"" + jsonEscape(roomId) + "\",\"sender\":\"" + jsonEscape(session.displayName) + "\",\"text\":\"" + jsonEscape(cipher) + "\"}";
    std::string resp = httpRequest("POST", "/rest/v1/chat_messages", body, session.accessToken);
    return resp.find("\"error\"") == std::string::npos;
}

} // namespace brse
