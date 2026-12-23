#include <gtk/gtk.h>
#include "crypto_e2ee.hpp"
#include "supabase_client.hpp"
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <memory>

struct AppState {
    brse::SupabaseClient client;
    brse::UserSession session;
    std::vector<brse::RoomInfo> rooms;
    std::string activeRoomId = "geral";
    std::string lastRenderedHash;
    std::atomic<bool> isLoggedIn{false};
    std::atomic<bool> alive{true};
    std::mutex stateMutex;
    std::jthread pollThread;

    GtkWidget* window = nullptr;
    GtkWidget* stack = nullptr;
    GtkWidget* emailEntry = nullptr;
    GtkWidget* passEntry = nullptr;
    GtkWidget* loginBtn = nullptr;
    GtkWidget* statusLabel = nullptr;

    GtkWidget* roomListBox = nullptr;
    GtkWidget* roomHeaderLabel = nullptr;
    GtkWidget* messagesBox = nullptr;
    GtkWidget* msgEntry = nullptr;
    GtkWidget* sendBtn = nullptr;
    GtkWidget* userFooterLabel = nullptr;
};

struct UiMessageBatch {
    AppState* app;
    std::string roomId;
    std::vector<brse::ChatMessage> messages;
};

static std::string computeBatchHash(const std::string& roomId, const std::vector<brse::ChatMessage>& msgs) {
    std::string acc = roomId + "|" + std::to_string(msgs.size()) + "|";
    if (!msgs.empty()) {
        acc += msgs.back().id + "|" + msgs.back().text;
    }
    return acc;
}

static gboolean applyMessagesOnMainThread(gpointer rawData) {
    std::unique_ptr<UiMessageBatch> batch(static_cast<UiMessageBatch*>(rawData));
    AppState* app = batch->app;
    if (!app || !app->alive.load() || !app->isLoggedIn.load()) return G_SOURCE_REMOVE;

    {
        std::lock_guard<std::mutex> lock(app->stateMutex);
        if (batch->roomId != app->activeRoomId) return G_SOURCE_REMOVE;

        std::string newHash = computeBatchHash(batch->roomId, batch->messages);
        if (newHash == app->lastRenderedHash) return G_SOURCE_REMOVE;
        app->lastRenderedHash = std::move(newHash);
    }

    GtkWidget* child = gtk_widget_get_first_child(app->messagesBox);
    while (child) {
        GtkWidget* next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(app->messagesBox), child);
        child = next;
    }

    for (const auto& m : batch->messages) {
        GtkWidget* row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
        gtk_widget_set_margin_start(row, 12);
        gtk_widget_set_margin_end(row, 12);
        gtk_widget_set_margin_top(row, 6);
        gtk_widget_set_margin_bottom(row, 6);

        std::string headerStr = m.sender + (m.encrypted ? "  [AES-256-GCM]" : "") + (m.time.empty() ? "" : "  " + m.time);
        GtkWidget* hdr = gtk_label_new(headerStr.c_str());
        gtk_widget_set_halign(hdr, GTK_ALIGN_START);
        gtk_widget_add_css_class(hdr, "dim-label");

        GtkWidget* body = gtk_label_new(m.text.c_str());
        gtk_label_set_wrap(GTK_LABEL(body), TRUE);
        gtk_label_set_selectable(GTK_LABEL(body), TRUE);
        gtk_widget_set_halign(body, GTK_ALIGN_START);

        gtk_box_append(GTK_BOX(row), hdr);
        gtk_box_append(GTK_BOX(row), body);
        gtk_box_append(GTK_BOX(app->messagesBox), row);
    }
    return G_SOURCE_REMOVE;
}

static void fetchAndDispatchMessages(AppState* app) {
    if (!app || !app->alive.load() || !app->isLoggedIn.load()) return;

    brse::UserSession sessCopy;
    std::string roomCopy;
    {
        std::lock_guard<std::mutex> lock(app->stateMutex);
        sessCopy = app->session;
        roomCopy = app->activeRoomId;
    }

    auto msgs = app->client.fetchMessages(sessCopy, roomCopy);
    if (!app->alive.load()) return;

    auto* batch = new UiMessageBatch{app, std::move(roomCopy), std::move(msgs)};
    g_idle_add(applyMessagesOnMainThread, batch);
}

static void startBackgroundPoller(AppState* app) {
    app->pollThread = std::jthread([app](std::stop_token st) {
        while (!st.stop_requested() && app->alive.load()) {
            if (app->isLoggedIn.load()) {
                fetchAndDispatchMessages(app);
            }
            for (int i = 0; i < 30 && !st.stop_requested() && app->alive.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });
}

static void onRoomSelected(GtkListBox*, GtkListBoxRow* row, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    if (!app || !row) return;
    int idx = gtk_list_box_row_get_index(row);
    if (idx >= 0 && static_cast<size_t>(idx) < app->rooms.size()) {
        std::string title;
        {
            std::lock_guard<std::mutex> lock(app->stateMutex);
            app->activeRoomId = app->rooms[idx].id;
            app->lastRenderedHash.clear();
            title = "# " + app->rooms[idx].name + "  •  C++23 + GTK4 E2EE";
        }
        gtk_label_set_text(GTK_LABEL(app->roomHeaderLabel), title.c_str());
        std::thread([app]() { fetchAndDispatchMessages(app); }).detach();
    }
}

static void onSendClicked(GtkWidget*, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    if (!app || !app->isLoggedIn.load()) return;
    const char* txt = gtk_editable_get_text(GTK_EDITABLE(app->msgEntry));
    if (!txt || txt[0] == '\0') return;

    std::string msg(txt);
    gtk_editable_set_text(GTK_EDITABLE(app->msgEntry), "");

    brse::UserSession sessCopy;
    std::string roomCopy;
    {
        std::lock_guard<std::mutex> lock(app->stateMutex);
        sessCopy = app->session;
        roomCopy = app->activeRoomId;
    }

    std::thread([app, sessCopy, roomCopy, msg = std::move(msg)]() {
        if (!app->alive.load()) return;
        app->client.sendMessage(sessCopy, roomCopy, msg);
        fetchAndDispatchMessages(app);
    }).detach();
}

static void onInsertUtil(GtkWidget* btn, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    const char* action = static_cast<const char*>(g_object_get_data(G_OBJECT(btn), "util_type"));
    if (!app || !action) return;

    std::string current = gtk_editable_get_text(GTK_EDITABLE(app->msgEntry));
    std::string type(action);
    if (type == "uuid") current += brse::CryptoE2EE::generateUuidV4();
    else if (type == "sha256") current += "\nSHA256: " + brse::CryptoE2EE::sha256Hex(current);
    else if (type == "advpl") current += "\nLocal oRest := FWRest():New(\"https://brselabs.com.br\")\n";
    else if (type == "rust") current += "\nasync fn handler() -> StatusCode { StatusCode::OK }\n";
    else if (type == "ok") current += "[Build OK] ";

    gtk_editable_set_text(GTK_EDITABLE(app->msgEntry), current.c_str());
}

struct LoginResult {
    AppState* app;
    bool ok;
    brse::UserSession session;
    std::vector<brse::RoomInfo> rooms;
    std::string error;
};

static gboolean finishLoginOnMainThread(gpointer rawData) {
    std::unique_ptr<LoginResult> res(static_cast<LoginResult*>(rawData));
    AppState* app = res->app;
    if (!app || !app->alive.load()) return G_SOURCE_REMOVE;

    gtk_widget_set_sensitive(app->loginBtn, TRUE);

    if (res->ok) {
        {
            std::lock_guard<std::mutex> lock(app->stateMutex);
            app->session = std::move(res->session);
            app->rooms = std::move(res->rooms);
            app->lastRenderedHash.clear();
        }
        app->isLoggedIn.store(true);

        for (const auto& r : app->rooms) {
            std::string label = "# " + r.name;
            GtkWidget* lbl = gtk_label_new(label.c_str());
            gtk_widget_set_halign(lbl, GTK_ALIGN_START);
            gtk_widget_set_margin_start(lbl, 8);
            gtk_widget_set_margin_top(lbl, 6);
            gtk_widget_set_margin_bottom(lbl, 6);
            gtk_list_box_append(GTK_LIST_BOX(app->roomListBox), lbl);
        }

        std::string userInfo = app->session.displayName + " (@" + app->session.alias + ")";
        gtk_label_set_text(GTK_LABEL(app->userFooterLabel), userInfo.c_str());
        gtk_stack_set_visible_child_name(GTK_STACK(app->stack), "chat");

        if (!app->pollThread.joinable()) {
            startBackgroundPoller(app);
        }
    } else {
        gtk_label_set_text(GTK_LABEL(app->statusLabel), res->error.c_str());
    }
    return G_SOURCE_REMOVE;
}

static void onLoginClicked(GtkWidget*, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    const char* email = gtk_editable_get_text(GTK_EDITABLE(app->emailEntry));
    const char* pass = gtk_editable_get_text(GTK_EDITABLE(app->passEntry));

    std::string emailStr = email ? email : "";
    std::string passStr = pass ? pass : "";
    gtk_widget_set_sensitive(app->loginBtn, FALSE);
    gtk_label_set_text(GTK_LABEL(app->statusLabel), "Autenticando...");

    std::thread([app, emailStr = std::move(emailStr), passStr = std::move(passStr)]() {
        auto* res = new LoginResult{app, false, {}, {}, ""};
        if (app->client.signInWithEmail(emailStr, passStr, res->session, res->error)) {
            res->ok = true;
            res->rooms = app->client.fetchRooms(res->session);
        }
        if (app->alive.load()) {
            g_idle_add(finishLoginOnMainThread, res);
        } else {
            delete res;
        }
    }).detach();
}

static void onWindowDestroy(GtkWidget*, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    if (!app) return;
    app->alive.store(false);
    if (app->pollThread.joinable()) {
        app->pollThread.request_stop();
        app->pollThread.join();
    }
}

static void activate(GtkApplication* gtkApp, gpointer userData) {
    auto* app = static_cast<AppState*>(userData);
    app->window = gtk_application_window_new(gtkApp);
    gtk_window_set_title(GTK_WINDOW(app->window), "BRSE Messenger — Linux Native (C++23 + GTK4)");
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1140, 700);
    g_signal_connect(app->window, "destroy", G_CALLBACK(onWindowDestroy), app);

    app->stack = gtk_stack_new();
    gtk_window_set_child(GTK_WINDOW(app->window), app->stack);

    GtkWidget* loginBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_halign(loginBox, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(loginBox, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(loginBox, 380, -1);

    GtkWidget* title = gtk_label_new("BRSE Messenger (Linux C++23)");
    GtkWidget* sub = gtk_label_new("Criptografia E2EE AES-256-GCM • GTK4 Nativo");
    app->emailEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->emailEntry), "seu@email.com");
    app->passEntry = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(app->passEntry), TRUE);

    app->loginBtn = gtk_button_new_with_label("Entrar na Conta");
    g_signal_connect(app->loginBtn, "clicked", G_CALLBACK(onLoginClicked), app);
    app->statusLabel = gtk_label_new("");

    gtk_box_append(GTK_BOX(loginBox), title);
    gtk_box_append(GTK_BOX(loginBox), sub);
    gtk_box_append(GTK_BOX(loginBox), app->emailEntry);
    gtk_box_append(GTK_BOX(loginBox), app->passEntry);
    gtk_box_append(GTK_BOX(loginBox), app->loginBtn);
    gtk_box_append(GTK_BOX(loginBox), app->statusLabel);
    gtk_stack_add_named(GTK_STACK(app->stack), loginBox, "login");

    GtkWidget* mainPaned = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

    GtkWidget* leftCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(leftCol, 240, -1);
    GtkWidget* sideTitle = gtk_label_new("CANAIS & WORKSPACE");
    gtk_widget_set_margin_top(sideTitle, 10);
    app->roomListBox = gtk_list_box_new();
    g_signal_connect(app->roomListBox, "row-selected", G_CALLBACK(onRoomSelected), app);
    app->userFooterLabel = gtk_label_new("Conectado");
    gtk_widget_set_margin_bottom(app->userFooterLabel, 10);

    gtk_box_append(GTK_BOX(leftCol), sideTitle);
    gtk_box_append(GTK_BOX(leftCol), app->roomListBox);
    gtk_widget_set_vexpand(app->roomListBox, TRUE);
    gtk_box_append(GTK_BOX(leftCol), app->userFooterLabel);

    GtkWidget* centerCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_hexpand(centerCol, TRUE);
    app->roomHeaderLabel = gtk_label_new("# comunidade-geral  •  C++23 + GTK4 E2EE");
    gtk_widget_set_margin_top(app->roomHeaderLabel, 10);

    GtkWidget* scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    app->messagesBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), app->messagesBox);

    GtkWidget* inputBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(inputBar, 10);
    gtk_widget_set_margin_end(inputBar, 10);
    gtk_widget_set_margin_bottom(inputBar, 10);
    app->msgEntry = gtk_entry_new();
    gtk_widget_set_hexpand(app->msgEntry, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->msgEntry), "Mensagem cifrada AES-256-GCM...");
    g_signal_connect(app->msgEntry, "activate", G_CALLBACK(onSendClicked), app);

    app->sendBtn = gtk_button_new_with_label("Enviar");
    g_signal_connect(app->sendBtn, "clicked", G_CALLBACK(onSendClicked), app);

    gtk_box_append(GTK_BOX(inputBar), app->msgEntry);
    gtk_box_append(GTK_BOX(inputBar), app->sendBtn);

    gtk_box_append(GTK_BOX(centerCol), app->roomHeaderLabel);
    gtk_box_append(GTK_BOX(centerCol), scroll);
    gtk_box_append(GTK_BOX(centerCol), inputBar);

    GtkWidget* rightCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(rightCol, 220, -1);
    gtk_widget_set_margin_start(rightCol, 8);
    gtk_widget_set_margin_end(rightCol, 8);
    gtk_widget_set_margin_top(rightCol, 10);
    gtk_box_append(GTK_BOX(rightCol), gtk_label_new("FERRAMENTAS DEV C++23"));

    auto addUtilBtn = [&](const char* label, const char* key) {
        GtkWidget* b = gtk_button_new_with_label(label);
        g_object_set_data(G_OBJECT(b), "util_type", const_cast<char*>(key));
        g_signal_connect(b, "clicked", G_CALLBACK(onInsertUtil), app);
        gtk_box_append(GTK_BOX(rightCol), b);
    };

    addUtilBtn("+ UUID v4 (OpenSSL)", "uuid");
    addUtilBtn("# SHA-256 Mensagem", "sha256");
    addUtilBtn("Snippet ADVPL / ERP", "advpl");
    addUtilBtn("Snippet Rust / Tokio", "rust");
    addUtilBtn("[Build OK]", "ok");

    gtk_box_append(GTK_BOX(mainPaned), leftCol);
    gtk_box_append(GTK_BOX(mainPaned), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(mainPaned), centerCol);
    gtk_box_append(GTK_BOX(mainPaned), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(mainPaned), rightCol);

    gtk_stack_add_named(GTK_STACK(app->stack), mainPaned, "chat");
    gtk_window_present(GTK_WINDOW(app->window));
}

int main(int argc, char** argv) {
    AppState state;
    GtkApplication* app = gtk_application_new("br.com.brselabs.messenger.linux", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), &state);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
