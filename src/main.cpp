#include <gtk/gtk.h>
#include "crypto_e2ee.hpp"
#include "supabase_client.hpp"
#include <string>
#include <vector>

struct AppState {
    brse::SupabaseClient client;
    brse::UserSession session;
    std::vector<brse::RoomInfo> rooms;
    std::string activeRoomId = "geral";
    bool isLoggedIn = false;

    GtkWidget* window = nullptr;
    GtkWidget* stack = nullptr;
    GtkWidget* emailEntry = nullptr;
    GtkWidget* passEntry = nullptr;
    GtkWidget* statusLabel = nullptr;

    GtkWidget* roomListBox = nullptr;
    GtkWidget* roomHeaderLabel = nullptr;
    GtkWidget* messagesBox = nullptr;
    GtkWidget* msgEntry = nullptr;
    GtkWidget* userFooterLabel = nullptr;
};

static void reloadMessages(AppState* app) {
    if (!app || !app->isLoggedIn) return;
    auto msgs = app->client.fetchMessages(app->session, app->activeRoomId);

    GtkWidget* child = gtk_widget_get_first_child(app->messagesBox);
    while (child) {
        GtkWidget* next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(app->messagesBox), child);
        child = next;
    }

    for (const auto& m : msgs) {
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
}

static gboolean pollTimerCallback(gpointer data) {
    auto* app = static_cast<AppState*>(data);
    if (app && app->isLoggedIn) {
        reloadMessages(app);
    }
    return G_SOURCE_CONTINUE;
}

static void onRoomSelected(GtkListBox*, GtkListBoxRow* row, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    if (!app || !row) return;
    int idx = gtk_list_box_row_get_index(row);
    if (idx >= 0 && static_cast<size_t>(idx) < app->rooms.size()) {
        app->activeRoomId = app->rooms[idx].id;
        std::string title = "# " + app->rooms[idx].name + "  •  C++23 + GTK4 E2EE";
        gtk_label_set_text(GTK_LABEL(app->roomHeaderLabel), title.c_str());
        reloadMessages(app);
    }
}

static void onSendClicked(GtkWidget*, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    if (!app || !app->isLoggedIn) return;
    const char* txt = gtk_editable_get_text(GTK_EDITABLE(app->msgEntry));
    if (!txt || txt[0] == '\0') return;
    std::string msg(txt);
    gtk_editable_set_text(GTK_EDITABLE(app->msgEntry), "");
    app->client.sendMessage(app->session, app->activeRoomId, msg);
    reloadMessages(app);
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

static void onLoginClicked(GtkWidget*, gpointer data) {
    auto* app = static_cast<AppState*>(data);
    const char* email = gtk_editable_get_text(GTK_EDITABLE(app->emailEntry));
    const char* pass = gtk_editable_get_text(GTK_EDITABLE(app->passEntry));
    std::string err;

    if (app->client.signInWithEmail(email ? email : "", pass ? pass : "", app->session, err)) {
        app->isLoggedIn = true;
        app->rooms = app->client.fetchRooms(app->session);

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
        reloadMessages(app);
        g_timeout_add_seconds(3, pollTimerCallback, app);
    } else {
        gtk_label_set_text(GTK_LABEL(app->statusLabel), err.c_str());
    }
}

static void activate(GtkApplication* gtkApp, gpointer userData) {
    auto* app = static_cast<AppState*>(userData);
    app->window = gtk_application_window_new(gtkApp);
    gtk_window_set_title(GTK_WINDOW(app->window), "BRSE Messenger — Linux Native (C++23 + GTK4)");
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1140, 700);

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

    GtkWidget* loginBtn = gtk_button_new_with_label("Entrar na Conta");
    g_signal_connect(loginBtn, "clicked", G_CALLBACK(onLoginClicked), app);
    app->statusLabel = gtk_label_new("");

    gtk_box_append(GTK_BOX(loginBox), title);
    gtk_box_append(GTK_BOX(loginBox), sub);
    gtk_box_append(GTK_BOX(loginBox), app->emailEntry);
    gtk_box_append(GTK_BOX(loginBox), app->passEntry);
    gtk_box_append(GTK_BOX(loginBox), loginBtn);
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

    GtkWidget* sendBtn = gtk_button_new_with_label("Enviar");
    g_signal_connect(sendBtn, "clicked", G_CALLBACK(onSendClicked), app);

    gtk_box_append(GTK_BOX(inputBar), app->msgEntry);
    gtk_box_append(GTK_BOX(inputBar), sendBtn);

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
