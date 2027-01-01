#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

#include <sys/stat.h>
#include <thread>

#include "host.h"

namespace {

GtkWidget *window;
WebKitWebView *view;
std::string site;
int overdue = host::Patience;

void settle()
{
    gtk_widget_hide(window);
    webkit_web_view_load_uri(view, (site + "/robots.txt").c_str());
    overdue = host::Patience;
}

void hear(WebKitUserContentManager *, WebKitJavascriptResult *result, gpointer)
{
    const char *page = webkit_web_view_get_uri(view);
    if (!page || !host::within(site, page))
        return;
    char *text = jsc_value_to_string(webkit_javascript_result_get_js_value(result));
    if (std::string_view(text) == "i") {
        settle();
    } else {
        overdue = 0;
        if (!host::say(text))
            gtk_main_quit();
    }
    g_free(text);
}

void forgotten(GObject *manager, GAsyncResult *result, gpointer)
{
    webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(manager), result, nullptr);
    settle();
}

gboolean work(gpointer data)
{
    auto *job = static_cast<std::string *>(data);
    if (*job == "show") {
        overdue = 0;
        webkit_web_view_load_uri(view, (site + "/login").c_str());
        gtk_widget_show_all(window);
        gtk_window_present(GTK_WINDOW(window));
    } else if (*job == "forget") {
        auto *manager = webkit_web_view_get_website_data_manager(view);
        webkit_website_data_manager_clear(manager, WEBKIT_WEBSITE_DATA_ALL, 0, nullptr, forgotten, nullptr);
    } else {
        const auto code = "window.pullcord?.(" + *job + ")";
        webkit_web_view_evaluate_javascript(view, code.data(), gssize(code.size()), nullptr, nullptr, nullptr, nullptr, nullptr);
    }
    delete job;
    return G_SOURCE_REMOVE;
}

gboolean finish(gpointer)
{
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

gboolean tick(gpointer)
{
    if (overdue && --overdue == 0) {
        host::say("x");
        settle();
    }
    return G_SOURCE_CONTINUE;
}

gboolean closed(GtkWidget *, GdkEvent *, gpointer)
{
    settle();
    return TRUE;
}

gboolean refused(WebKitWebView *, WebKitPolicyDecision *decision, WebKitPolicyDecisionType type, gpointer)
{
    if (type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
        return FALSE;
    webkit_policy_decision_ignore(decision);
    return TRUE;
}

}

int main(int count, char **words)
{
    gtk_init(&count, &words);
    site = host::site();
    const std::string folder = count > 1 ? words[1] : "";
    auto *data = folder.empty() ? webkit_website_data_manager_new_ephemeral()
                                : webkit_website_data_manager_new("base-data-directory", folder.c_str(), "base-cache-directory", folder.c_str(), nullptr);
    auto *context = webkit_web_context_new_with_website_data_manager(data);
    if (!folder.empty()) {
        umask(077);
        const auto jar = folder + "/cookies";
        webkit_cookie_manager_set_persistent_storage(webkit_web_context_get_cookie_manager(context), jar.c_str(), WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    }
    auto *content = webkit_user_content_manager_new();
    auto *script = webkit_user_script_new(host::script(site).c_str(), WEBKIT_USER_CONTENT_INJECT_TOP_FRAME, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr);
    webkit_user_content_manager_add_script(content, script);
    g_signal_connect(content, "script-message-received::pullcord", G_CALLBACK(hear), nullptr);
    webkit_user_content_manager_register_script_message_handler(content, "pullcord");

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Sign in to Discord - discord.com");
    gtk_window_set_default_size(GTK_WINDOW(window), 900, 680);
    view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "web-context", context, "user-content-manager", content, nullptr));
    gtk_container_add(GTK_CONTAINER(window), GTK_WIDGET(view));
    gtk_widget_show(GTK_WIDGET(view));
    g_signal_connect(window, "delete-event", G_CALLBACK(closed), nullptr);
    g_signal_connect(view, "decide-policy", G_CALLBACK(refused), nullptr);
    settle();
    g_timeout_add_seconds(1, tick, nullptr);
    std::thread([] {
        host::listen([](std::string line) { g_idle_add_full(G_PRIORITY_DEFAULT, work, new std::string(std::move(line)), nullptr); });
        g_idle_add(finish, nullptr);
    }).detach();
    gtk_main();
    std::_Exit(0);
}
