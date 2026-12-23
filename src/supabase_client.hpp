#pragma once
#include <string>
#include <vector>

namespace brse {

struct UserSession {
    std::string accessToken;
    std::string userId;
    std::string email;
    std::string displayName;
    std::string alias;
    std::string planTier;
};

struct RoomInfo {
    std::string id;
    std::string name;
    std::string category;
};

struct ChatMessage {
    std::string id;
    std::string roomId;
    std::string sender;
    std::string text;
    std::string time;
    bool encrypted = false;
};

class SupabaseClient {
public:
    SupabaseClient();
    bool signInWithEmail(const std::string& email, const std::string& password, UserSession& outSession, std::string& outError);
    std::vector<RoomInfo> fetchRooms(const UserSession& session);
    std::vector<ChatMessage> fetchMessages(const UserSession& session, const std::string& roomId);
    bool sendMessage(const UserSession& session, const std::string& roomId, const std::string& plainText);

private:
    std::string url_;
    std::string anonKey_;
    std::string httpRequest(const std::string& method, const std::string& endpoint, const std::string& body, const std::string& bearerToken);
};

} // namespace brse
