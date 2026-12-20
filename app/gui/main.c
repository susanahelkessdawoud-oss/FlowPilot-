/* FlowPilot GTK4 Desktop Application shell: sidebar navigation for all 10 screens,
 * non-blocking IPC connection management, automatic reconnection & optional local
 * Engine daemon launch, and live event dispatch. */
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "flowpilot/ipc.h"
#include "flowpilot/process.h"
#include "flowpilot/util.h"
#include "flowpilot/version.h"
#include "gui.h"

extern void fp_logs_append_live_if_matching(int64_t eid, const char *tk, const char *stream,
                                            int64_t ts_ms, const char *line);

static fp_gui_app g_app;
#define NAV_COUNT 10
static GtkWidget *g_nav_btns[NAV_COUNT];
static const char *const NAV_IDS[NAV_COUNT] = {"dashboard",  "workflows", "designer", "command",
                                               "executions", "monitor",   "logs",     "history",
                                               "settings",   "about"};
static const char *const NAV_LABELS[NAV_COUNT] = {
    "Dashboard",       "Workflows", "Workflow Designer", "Command Runner", "Execution Monitor",
    "Process Monitor", "Logs",      "Execution History", "Settings",       "About"};
static const char *const NAV_ICONS[NAV_COUNT] = {"view-grid-symbolic",
                                                 "view-list-symbolic",
                                                 "applications-engineering-symbolic",
                                                 "utilities-terminal-symbolic",
                                                 "media-playback-start-symbolic",
                                                 "view-reveal-symbolic",
                                                 "text-x-generic-symbolic",
                                                 "document-open-recent-symbolic",
                                                 "preferences-system-symbolic",
                                                 "help-about-symbolic"};
static const char *const NAV_SECTION[NAV_COUNT] = {"WORKSPACE", NULL,   NULL, "RUN",    NULL,
                                                   NULL,        "DATA", NULL, "SYSTEM", NULL};

/* Shell widgets updated from real engine state */
static struct {
    GtkWidget *dot;
    GtkLabel *eng_state, *db_state, *active, *conc, *crumb;
    GtkWidget *theme_btn;
} g_shell;

static void shell_engine_offline(void)
{
    if (!g_shell.dot) {
        return;
    }
    gtk_widget_remove_css_class(g_shell.dot, "fp-dot-ok");
    gtk_widget_add_css_class(g_shell.dot, "fp-dot-err");
    gtk_label_set_text(g_shell.eng_state, "Offline");
    gtk_label_set_text(g_shell.db_state, "—");
    gtk_label_set_text(g_shell.active, "—");
    gtk_label_set_text(g_shell.conc, "—");
}

static void on_engine_status(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        shell_engine_offline();
        return;
    }
    char b[32];
    gtk_widget_remove_css_class(g_shell.dot, "fp-dot-err");
    gtk_widget_add_css_class(g_shell.dot, "fp-dot-ok");
    gtk_label_set_text(g_shell.eng_state, "Connected");
    gtk_label_set_text(g_shell.db_state, fp_json_str(d, "db_path", "")[0] ? "Connected" : "n/a");
    snprintf(b, sizeof b, "%lld", (long long)fp_json_int(d, "active_executions", 0));
    gtk_label_set_text(g_shell.active, b);
    snprintf(b, sizeof b, "%lld", (long long)fp_json_int(d, "max_concurrent_processes", 0));
    gtk_label_set_text(g_shell.conc, b);
}

static void refresh_engine_panel(fp_gui_app *app)
{
    if (app->conn && fp_gui_conn_is_connected(app->conn)) {
        fp_gui_conn_call(app->conn, "GET_ENGINE_STATUS", NULL, on_engine_status, NULL);
    } else {
        shell_engine_offline();
    }
}

static void on_theme_toggled(GtkToggleButton *b, gpointer ud)
{
    bool light = gtk_toggle_button_get_active(b);
    fp_gui_apply_theme(ud, light ? "light" : "dark");
    gtk_widget_set_tooltip_text(GTK_WIDGET(b),
                                light ? "Switch to dark theme" : "Switch to light theme");
}

/* Pages scroll instead of forcing the window wider/taller than the screen allows, so the app
 * stays usable at 1024x768. A viewport still stretches a page to the window when it is larger. */
static void add_page(GtkStack *stack, GtkWidget *page, const char *name)
{
    GtkWidget *sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), page);
    gtk_widget_set_hexpand(sw, TRUE);
    gtk_widget_set_vexpand(sw, TRUE);
    gtk_stack_add_named(stack, sw, name);
}

static void refresh_active_screen(fp_gui_app *app)
{
    if (!app->stack || !fp_gui_conn_is_connected(app->conn)) {
        return;
    }
    const char *cur = gtk_stack_get_visible_child_name(app->stack);
    if (!cur) {
        return;
    }
    if (strcmp(cur, "dashboard") == 0 && app->refresh_dashboard) {
        app->refresh_dashboard(app);
    } else if (strcmp(cur, "workflows") == 0 && app->refresh_workflows) {
        app->refresh_workflows(app);
    } else if (strcmp(cur, "designer") == 0 && app->refresh_designer) {
        app->refresh_designer(app);
    } else if (strcmp(cur, "executions") == 0 && app->refresh_executions) {
        app->refresh_executions(app);
    } else if (strcmp(cur, "monitor") == 0 && app->refresh_monitor) {
        app->refresh_monitor(app);
    } else if (strcmp(cur, "logs") == 0 && app->refresh_logs) {
        app->refresh_logs(app);
    } else if (strcmp(cur, "history") == 0 && app->refresh_history) {
        app->refresh_history(app);
    } else if (strcmp(cur, "settings") == 0 && app->refresh_settings) {
        app->refresh_settings(app);
    } else if (strcmp(cur, "about") == 0 && app->refresh_about) {
        app->refresh_about(app);
    }
}

static gboolean screenshot_tick(gpointer ud);
static gboolean state_shot_tick(gpointer ud);
static gboolean script_tick(gpointer ud);
static gboolean mouse_open_tick(gpointer ud);

static void switch_screen(fp_gui_app *app, const char *name)
{
    gtk_stack_set_visible_child_name(app->stack, name);
    for (int i = 0; i < NAV_COUNT; i++) {
        if (strcmp(NAV_IDS[i], name) == 0) {
            gtk_widget_add_css_class(g_nav_btns[i], "fp-nav-active");
            if (g_shell.crumb) {
                gtk_label_set_text(g_shell.crumb, NAV_LABELS[i]);
            }
        } else {
            gtk_widget_remove_css_class(g_nav_btns[i], "fp-nav-active");
        }
    }
    refresh_active_screen(app);
}

static void on_nav_clicked(GtkButton *b, gpointer ud)
{
    const char *id = g_object_get_data(G_OBJECT(b), "nav-id");
    switch_screen(ud, id);
}

static void on_load_wf_for_designer(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok || !json_object_has_member(d, "workflow")) {
        fp_gui_toast(app, fp_json_str(d, "message", "Could not load workflow"), true);
        return;
    }
    fp_workflow *w = NULL;
    char err[200] = "";
    if (fp_workflow_from_json(json_object_get_member(d, "workflow"), &w, err, sizeof err) != 0) {
        fp_gui_toast(app, err, true);
        return;
    }
    fp_workflow_free(app->designer_wf);
    app->designer_wf = w;
    app->designer_wf_id = fp_json_int(d, "id", 0);
    app->designer_wf->id = app->designer_wf_id;
    app->selected_task_idx = w->n_tasks > 0 ? 0 : -1;
    app->connect_from_idx = -1;
    switch_screen(app, "designer");
}

void fp_gui_open_workflow_in_designer(fp_gui_app *app, int64_t wf_id)
{
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "id", wf_id);
    fp_gui_conn_call(app->conn, "GET_WORKFLOW", fp_json_object_node(p), on_load_wf_for_designer,
                     app);
}

void fp_gui_new_workflow_in_designer(fp_gui_app *app)
{
    fp_workflow_free(app->designer_wf);
    app->designer_wf = fp_workflow_new();
    app->designer_wf->name = fp_strdup("New Workflow");
    app->designer_wf_id = 0;
    app->selected_task_idx = -1;
    app->connect_from_idx = -1;
    switch_screen(app, "designer");
}

void fp_gui_show_screen(fp_gui_app *app, const char *screen_name)
{
    switch_screen(app, screen_name);
}

void fp_gui_inspect_execution(fp_gui_app *app, int64_t exec_id, const char *screen_name)
{
    app->active_exec_id = exec_id;
    switch_screen(app, screen_name);
}

/* --------------------- Engine event & state callbacks --------------------- */

static void on_ipc_event(void *ud, const char *ev, JsonObject *pl)
{
    fp_gui_app *app = ud;
    fp_command_handle_event(ev, pl);
    fp_designer_handle_event(ev, pl);
    if (strcmp(ev, "execution_started") == 0 || strcmp(ev, "execution_finished") == 0) {
        refresh_engine_panel(app);
    }
    if (strcmp(ev, "task_log") == 0) {
        fp_logs_append_live_if_matching(fp_json_int(pl, "execution_id", 0),
                                        fp_json_str(pl, "task_key", ""),
                                        fp_json_str(pl, "stream", "stdout"),
                                        fp_json_int(pl, "ts_ms", 0), fp_json_str(pl, "line", ""));
        return;
    }
    const char *cur = app->stack ? gtk_stack_get_visible_child_name(app->stack) : NULL;
    if (!cur) {
        return;
    }
    if (strcmp(ev, "workflows_changed") == 0 && strcmp(cur, "workflows") == 0 &&
        app->refresh_workflows) {
        app->refresh_workflows(app);
    } else if ((strcmp(ev, "task_state") == 0 || strcmp(ev, "execution_finished") == 0 ||
                strcmp(ev, "execution_started") == 0)) {
        if (strcmp(cur, "executions") == 0 && app->refresh_executions) {
            app->refresh_executions(app);
        } else if (strcmp(cur, "dashboard") == 0 && app->refresh_dashboard) {
            app->refresh_dashboard(app);
        } else if (strcmp(cur, "history") == 0 && strcmp(ev, "execution_finished") == 0 &&
                   app->refresh_history) {
            app->refresh_history(app);
        }
    }
}

static void on_ipc_state(void *ud, bool connected, const char *detail)
{
    fp_gui_app *app = ud;
    if (app->conn_badge) {
        fp_gui_update_state_badge(GTK_WIDGET(app->conn_badge),
                                  connected ? "CONNECTED" : "DISCONNECTED");
    }
    if (app->reconnect_banner) {
        gtk_widget_set_visible(app->reconnect_banner, !connected);
    }
    if (connected) {
        refresh_engine_panel(app);
    } else {
        shell_engine_offline();
    }
    if (connected) {
        fp_gui_toast(app, "Connected to FlowPilot Engine", false);
        refresh_active_screen(app);
    } else {
        fp_gui_toast(app, detail ? detail : "Engine disconnected", true);
    }
}

static void spawn_local_engine_daemon(fp_gui_app *app)
{
    /* GUI never runs user tasks — only spawns flowpilot-engine detached via GLib if offline */
    if (!app->engine_bin[0]) {
        return;
    }
    char flag[] = "--socket";
    char spath[256];
    snprintf(spath, sizeof spath, "%s", fp_gui_conn_path(app->conn));
    char *argv[] = {app->engine_bin, flag, spath, NULL};
    GError *gerr = NULL;
    if (g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &gerr)) {
        usleep(120000);
        char err[128];
        fp_gui_conn_try_connect(app->conn, err, sizeof err);
    } else if (gerr) {
        fp_gui_toast(app, gerr->message, true);
        g_clear_error(&gerr);
    }
}

static void on_start_engine_btn(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    char err[128] = "";
    if (!fp_gui_conn_try_connect(app->conn, err, sizeof err)) {
        spawn_local_engine_daemon(app);
    }
}

static gboolean periodic_timer(gpointer ud)
{
    fp_gui_app *app = ud;
    if (!app->stack) {
        return G_SOURCE_REMOVE; /* window already destroyed */
    }
    if (!fp_gui_conn_is_connected(app->conn)) {
        char err[128];
        fp_gui_conn_try_connect(app->conn, err, sizeof err);
        return G_SOURCE_CONTINUE;
    }
    static int tick;
    if ((++tick % 2) == 0) {
        refresh_engine_panel(app);
    }
    const char *cur = app->stack ? gtk_stack_get_visible_child_name(app->stack) : NULL;
    if (cur && strcmp(cur, "monitor") == 0 && app->refresh_monitor) {
        app->refresh_monitor(app);
    }
    return G_SOURCE_CONTINUE;
}

static void detect_engine_binary(fp_gui_app *app)
{
    char self[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) {
        self[n] = '\0';
        char *dir = dirname(self);
        snprintf(app->engine_bin, sizeof app->engine_bin, "%s/flowpilot-engine", dir);
        if (access(app->engine_bin, X_OK) == 0) {
            return;
        }
    }
    snprintf(app->engine_bin, sizeof app->engine_bin, "flowpilot-engine");
}

static gboolean smoke_quit_cb(gpointer data)
{
    g_application_quit(G_APPLICATION(data));
    return G_SOURCE_REMOVE;
}

/* Application icon. GTK4 has no "set icon from file": the window/taskbar icon is looked up by
 * name in the icon theme, so the shipped hicolor tree (assets/icons, installed to
 * share/icons) is added to the theme search path. Search order: $FLOWPILOT_ICON_DIR, the
 * install location relative to the executable, the source tree used for this build. The same
 * name ("org.flowpilot.Desktop") is the application id and the Icon= of the .desktop file, which
 * is what a desktop shell uses for the taskbar entry. */
#define FP_ICON_NAME "org.flowpilot.Desktop"

static void setup_app_icon(void)
{
    GtkIconTheme *theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    const char *env = getenv("FLOWPILOT_ICON_DIR");
    if (env && *env) {
        gtk_icon_theme_add_search_path(theme, env);
    }
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (exe) {
        char *bindir = g_path_get_dirname(exe);
        char *share = g_build_filename(bindir, "..", "share", "icons", NULL);
        gtk_icon_theme_add_search_path(theme, share);
        g_free(share);
        g_free(bindir);
        g_free(exe);
    }
#ifdef FP_SOURCE_ICON_DIR
    gtk_icon_theme_add_search_path(theme, FP_SOURCE_ICON_DIR);
#endif
    gtk_window_set_default_icon_name(FP_ICON_NAME);
    if (getenv("FLOWPILOT_GUI_SCRIPT")) {
        printf("[script] icon %s has_icon=%d\n", FP_ICON_NAME,
               gtk_icon_theme_has_icon(theme, FP_ICON_NAME) ? 1 : 0);
        fflush(stdout);
    }
}

/* The window owns every page widget. Once it is destroyed, timers and engine events that are
 * still queued must not touch them (g_app.stack would dangle). */
static void on_window_destroyed(GtkWidget *w, gpointer ud)
{
    (void)w;
    (void)ud;
    g_app.stack = NULL;
}

static void on_activate(GtkApplication *gtk_app, gpointer ud)
{
    (void)ud;
    g_app.gtk_app = gtk_app;
    setup_app_icon();
    detect_engine_binary(&g_app);
    /* FLOWPILOT_GUI_THEME=light|dark is a verification aid that picks the start-up theme. */
    const char *theme_env = getenv("FLOWPILOT_GUI_THEME");
    fp_gui_apply_theme(&g_app, theme_env && strcmp(theme_env, "light") == 0 ? "light" : "dark");

    GtkWidget *win = gtk_application_window_new(gtk_app);
    gtk_window_set_title(GTK_WINDOW(win), "FlowPilot");
    int win_w = 1520, win_h = 920; /* FLOWPILOT_GUI_SIZE=WxH is a verification aid */
    if (getenv("FLOWPILOT_GUI_SIZE")) {
        (void)sscanf(getenv("FLOWPILOT_GUI_SIZE"), "%dx%d", &win_w, &win_h);
    }
    gtk_window_set_default_size(GTK_WINDOW(win), win_w, win_h);
    gtk_widget_set_size_request(win, 960, 600);
    gtk_widget_add_css_class(win, "fp-root");
    g_app.win = GTK_WINDOW(win);
    g_signal_connect(win, "destroy", G_CALLBACK(on_window_destroyed), NULL);

    g_app.conn = fp_gui_conn_new(NULL, on_ipc_event, on_ipc_state, &g_app);

    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand(body, TRUE);

    /* ---------------- Sidebar: brand, grouped icon navigation, live engine panel -------------- */
    GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(side, "fp-sidebar");
    gtk_widget_set_size_request(side, 232, -1);
    gtk_widget_set_hexpand(side, FALSE); /* never steal width from the page */

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_bottom(brow, 6);
    gtk_widget_set_margin_start(brow, 4);
    GtkWidget *logo = fp_gui_logo_picture(false, 60, 39);
    if (!logo) {
        logo = fp_gui_icon("mail-send-symbolic", 20);
        gtk_widget_add_css_class(logo, "fp-logo");
    }
    gtk_widget_set_valign(logo, GTK_ALIGN_CENTER);
    GtkWidget *btxt = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *bname = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *b1 = gtk_label_new("Flow");
    GtkWidget *b2 = gtk_label_new("Pilot");
    gtk_widget_add_css_class(b1, "fp-brand");
    gtk_widget_add_css_class(b2, "fp-brand");
    gtk_widget_add_css_class(b2, "fp-brand-accent");
    gtk_box_append(GTK_BOX(bname), b1);
    gtk_box_append(GTK_BOX(bname), b2);
    char vsub[64];
    snprintf(vsub, sizeof vsub, "Design · Execute · Monitor");
    GtkWidget *bsub = gtk_label_new(vsub);
    gtk_widget_add_css_class(bsub, "fp-brand-sub");
    gtk_label_set_xalign(GTK_LABEL(bsub), 0.0f);
    gtk_box_append(GTK_BOX(btxt), bname);
    gtk_box_append(GTK_BOX(btxt), bsub);
    gtk_box_append(GTK_BOX(brow), logo);
    gtk_box_append(GTK_BOX(brow), btxt);
    gtk_box_append(GTK_BOX(side), brow);

    GtkWidget *navbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    for (int i = 0; i < NAV_COUNT; i++) {
        if (NAV_SECTION[i]) {
            GtkWidget *sec = gtk_label_new(NAV_SECTION[i]);
            gtk_widget_add_css_class(sec, "fp-nav-section");
            gtk_label_set_xalign(GTK_LABEL(sec), 0.0f);
            gtk_box_append(GTK_BOX(navbox), sec);
        }
        GtkWidget *nb = gtk_button_new();
        GtkWidget *nrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 11);
        gtk_box_append(GTK_BOX(nrow), fp_gui_icon(NAV_ICONS[i], 17));
        GtkWidget *nl = gtk_label_new(NAV_LABELS[i]);
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        gtk_box_append(GTK_BOX(nrow), nl);
        gtk_button_set_child(GTK_BUTTON(nb), nrow);
        gtk_widget_set_tooltip_text(nb, NAV_LABELS[i]);
        gtk_widget_add_css_class(nb, "fp-nav-btn");
        g_object_set_data(G_OBJECT(nb), "nav-id", (gpointer)NAV_IDS[i]);
        g_signal_connect(nb, "clicked", G_CALLBACK(on_nav_clicked), &g_app);
        g_nav_btns[i] = nb;
        gtk_box_append(GTK_BOX(navbox), nb);
    }
    GtkWidget *navscroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(navscroll), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(navscroll), navbox);
    gtk_widget_set_vexpand(navscroll, TRUE);
    gtk_box_append(GTK_BOX(side), navscroll);

    /* Engine status panel: every value comes from GET_ENGINE_STATUS / the live IPC state */
    GtkWidget *ep = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(ep, "fp-engine-panel");
    GtkWidget *et = gtk_label_new("ENGINE STATUS");
    gtk_widget_add_css_class(et, "fp-eng-title");
    gtk_label_set_xalign(GTK_LABEL(et), 0.0f);
    gtk_box_append(GTK_BOX(ep), et);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    static const char *const keys[4] = {"Engine", "Database", "Active executions",
                                        "Max concurrency"};
    GtkLabel **vals[4] = {&g_shell.eng_state, &g_shell.db_state, &g_shell.active, &g_shell.conc};
    for (int r = 0; r < 4; r++) {
        GtkWidget *k = gtk_label_new(keys[r]);
        gtk_widget_add_css_class(k, "fp-eng-key");
        gtk_label_set_xalign(GTK_LABEL(k), 0.0f);
        gtk_widget_set_hexpand(k, TRUE);
        GtkWidget *v = gtk_label_new("—");
        gtk_widget_add_css_class(v, "fp-eng-val");
        gtk_label_set_xalign(GTK_LABEL(v), 1.0f);
        *vals[r] = GTK_LABEL(v);
        gtk_grid_attach(GTK_GRID(grid), k, 0, r, 1, 1);
        if (r == 0) {
            GtkWidget *vb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            g_shell.dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
            gtk_widget_add_css_class(g_shell.dot, "fp-dot");
            gtk_widget_add_css_class(g_shell.dot, "fp-dot-err");
            gtk_widget_set_valign(g_shell.dot, GTK_ALIGN_CENTER);
            gtk_box_append(GTK_BOX(vb), g_shell.dot);
            gtk_box_append(GTK_BOX(vb), v);
            gtk_grid_attach(GTK_GRID(grid), vb, 1, r, 1, 1);
        } else {
            gtk_grid_attach(GTK_GRID(grid), v, 1, r, 1, 1);
        }
    }
    gtk_box_append(GTK_BOX(ep), grid);
    char vtxt[64];
    snprintf(vtxt, sizeof vtxt, "FlowPilot v%s", fp_version());
    GtkWidget *vl = gtk_label_new(vtxt);
    gtk_widget_add_css_class(vl, "fp-muted");
    gtk_label_set_xalign(GTK_LABEL(vl), 0.0f);
    gtk_box_append(GTK_BOX(ep), vl);
    gtk_box_append(GTK_BOX(side), ep);
    shell_engine_offline();

    /* ---------------- Right column: header + content stack ---------------- */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(right, TRUE);

    GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(hdr, "fp-header");
    GtkWidget *c0 = gtk_label_new("FlowPilot");
    gtk_widget_add_css_class(c0, "fp-crumb");
    GtkWidget *csep = gtk_label_new("›");
    gtk_widget_add_css_class(csep, "fp-crumb");
    g_shell.crumb = GTK_LABEL(gtk_label_new("Dashboard"));
    gtk_widget_add_css_class(GTK_WIDGET(g_shell.crumb), "fp-crumb-cur");
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    g_app.conn_badge = GTK_LABEL(fp_gui_make_badge("DISCONNECTED", "fp-badge-err"));
    gtk_widget_set_tooltip_text(GTK_WIDGET(g_app.conn_badge), "Engine IPC connection");
    g_shell.theme_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(g_shell.theme_btn), "display-brightness-symbolic");
    gtk_widget_add_css_class(g_shell.theme_btn, "fp-icon-btn");
    gtk_widget_add_css_class(g_shell.theme_btn, "fp-btn-ghost");
    gtk_widget_set_tooltip_text(g_shell.theme_btn, "Switch to light theme");
    g_signal_connect(g_shell.theme_btn, "toggled", G_CALLBACK(on_theme_toggled), &g_app);
    gtk_box_append(GTK_BOX(hdr), c0);
    gtk_box_append(GTK_BOX(hdr), csep);
    gtk_box_append(GTK_BOX(hdr), GTK_WIDGET(g_shell.crumb));
    gtk_box_append(GTK_BOX(hdr), spacer);
    gtk_box_append(GTK_BOX(hdr), GTK_WIDGET(g_app.conn_badge));
    gtk_box_append(GTK_BOX(hdr), g_shell.theme_btn);
    gtk_box_append(GTK_BOX(right), hdr);

    /* Disconnected warning banner */
    GtkWidget *banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(banner, "fp-banner-err");
    g_app.banner_label =
        GTK_LABEL(gtk_label_new("FlowPilot Engine daemon is not connected. Click 'Start / "
                                "Reconnect Engine' or start flowpilot-engine."));
    gtk_widget_set_hexpand(GTK_WIDGET(g_app.banner_label), TRUE);
    gtk_label_set_xalign(g_app.banner_label, 0.0f);
    GtkWidget *b_start = fp_gui_button("view-refresh-symbolic", "Start / Reconnect Engine", NULL);
    g_signal_connect(b_start, "clicked", G_CALLBACK(on_start_engine_btn), &g_app);
    gtk_box_append(GTK_BOX(banner), GTK_WIDGET(g_app.banner_label));
    gtk_box_append(GTK_BOX(banner), b_start);
    g_app.reconnect_banner = banner;
    gtk_box_append(GTK_BOX(right), banner);

    GtkWidget *stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(GTK_STACK(stack), 140);
    gtk_widget_set_hexpand(stack, TRUE);
    gtk_widget_set_vexpand(stack, TRUE);
    g_app.stack = GTK_STACK(stack);
    gtk_box_append(GTK_BOX(right), stack);

    add_page(g_app.stack, fp_screen_dashboard_new(&g_app), "dashboard");
    add_page(g_app.stack, fp_screen_workflows_new(&g_app), "workflows");
    add_page(g_app.stack, fp_screen_designer_new(&g_app), "designer");
    add_page(g_app.stack, fp_screen_command_new(&g_app), "command");
    add_page(g_app.stack, fp_screen_executions_new(&g_app), "executions");
    add_page(g_app.stack, fp_screen_monitor_new(&g_app), "monitor");
    add_page(g_app.stack, fp_screen_logs_new(&g_app), "logs");
    add_page(g_app.stack, fp_screen_history_new(&g_app), "history");
    add_page(g_app.stack, fp_screen_settings_new(&g_app), "settings");
    add_page(g_app.stack, fp_screen_about_new(&g_app), "about");

    gtk_box_append(GTK_BOX(body), side);
    gtk_box_append(GTK_BOX(body), right);
    gtk_box_append(GTK_BOX(outer), body);

    /* Status bar */
    GtkWidget *sb = gtk_label_new("Ready");
    gtk_widget_add_css_class(sb, "fp-statusbar");
    gtk_label_set_xalign(GTK_LABEL(sb), 0.0f);
    g_app.status_bar = GTK_LABEL(sb);
    gtk_box_append(GTK_BOX(outer), sb);

    gtk_window_set_child(GTK_WINDOW(win), outer);
    fp_gui_a11y_label_fields(outer);

    /* Connect (or auto-launch engine if none is running yet) */
    char err[128] = "";
    if (!fp_gui_conn_try_connect(g_app.conn, err, sizeof err)) {
        spawn_local_engine_daemon(&g_app);
    }
    switch_screen(&g_app, "dashboard");
    g_timeout_add(1000, periodic_timer, &g_app);

    gtk_window_present(GTK_WINDOW(win));
    if (getenv("FLOWPILOT_GUI_SCRIPT") && getenv("FLOWPILOT_GUI_SCREENSHOT_DIR")) {
        gtk_window_set_focus_visible(GTK_WINDOW(win), TRUE);
        g_timeout_add(1500, script_tick, gtk_app);
    } else if (getenv("FLOWPILOT_GUI_STATE_SHOT_WF") && getenv("FLOWPILOT_GUI_SCREENSHOT_DIR")) {
        g_timeout_add(1200, state_shot_tick, gtk_app);
    } else if (getenv("FLOWPILOT_GUI_SCREENSHOT_DIR")) {
        g_timeout_add(900, screenshot_tick, gtk_app);
    }
    if (getenv("FLOWPILOT_GUI_MOUSE_TEST")) {
        g_timeout_add(2500, mouse_open_tick, NULL);
    }
    if (getenv("FLOWPILOT_GUI_SMOKE_EXIT")) {
        g_timeout_add(450, smoke_quit_cb, gtk_app);
    }
}

/* Verification aid: with FLOWPILOT_GUI_SCREENSHOT_DIR set, the GUI walks through every screen
 * and renders the real window to <dir>/<screen>.png using GTK's own renderer, then exits. */
static int g_shot_step;

/* Verification mode: prints the window-relative centre of the first button whose label equals
 * `label` ("PROBE button <label> x y"). */
static bool probe_button(GtkWidget *w, GtkWidget *win, const char *label)
{
    if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
        const char *l = fp_gui_button_label(w);
        graphene_rect_t b;
        if (l && strstr(l, label) && gtk_widget_compute_bounds(w, win, &b)) {
            printf("PROBE button %s %.0f %.0f\n", label, (double)(b.origin.x + b.size.width / 2.f),
                   (double)(b.origin.y + b.size.height / 2.f));
            return true;
        }
    }
    for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        if (probe_button(c, win, label)) {
            return true;
        }
    }
    return false;
}

static gboolean mouse_probe_tick(gpointer ud)
{
    (void)ud;
    GtkWidget *win = GTK_WIDGET(g_app.win);
    fp_designer_print_probe(win);
    probe_button(win, win, "Connect/Toggle");
    probe_button(win, win, "Save");
    printf("PROBE ready\n");
    fflush(stdout);
    return G_SOURCE_REMOVE;
}

static gboolean mouse_open_tick(gpointer ud)
{
    (void)ud;
    switch_screen(&g_app, "designer");
    fp_gui_open_workflow_in_designer(&g_app, 1);
    g_timeout_add(1500, mouse_probe_tick, NULL);
    return G_SOURCE_REMOVE;
}

/* Finds a button whose label starts with `prefix` anywhere below `w` and emits "clicked". */
static bool click_button_by_label(GtkWidget *w, const char *prefix)
{
    if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
        const char *l = fp_gui_button_label(w);
        if (l && strstr(l, prefix) && gtk_widget_get_sensitive(w) && gtk_widget_get_mapped(w)) {
            g_signal_emit_by_name(w, "clicked");
            return true;
        }
    }
    for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        if (click_button_by_label(c, prefix)) {
            return true;
        }
    }
    return false;
}

static void save_window_png(GtkWindow *win, const char *path)
{
    GtkWidget *w = GTK_WIDGET(win);
    GdkPaintable *p = gtk_widget_paintable_new(w);
    GtkSnapshot *snap = gtk_snapshot_new();
    gdk_paintable_snapshot(p, snap, gtk_widget_get_width(w), gtk_widget_get_height(w));
    GskRenderNode *node = gtk_snapshot_free_to_node(snap);
    GskRenderer *r = gtk_native_get_renderer(GTK_NATIVE(win));
    if (node && r) {
        GdkTexture *t = gsk_renderer_render_texture(r, node, NULL);
        if (t) {
            gdk_texture_save_to_png(t, path);
            g_object_unref(t);
        }
    }
    if (node) {
        gsk_render_node_unref(node);
    }
    g_object_unref(p);
}

/* Extra documentation shots (FLOWPILOT_GUI_SCREENSHOT_EXTRA=1): written to <dir>/extra/. */
static void shot_extra(const char *name)
{
    const char *dir = getenv("FLOWPILOT_GUI_SCREENSHOT_DIR");
    char sub[560], path[640];
    snprintf(sub, sizeof sub, "%s/extra", dir);
    g_mkdir_with_parents(sub, 0755);
    snprintf(path, sizeof path, "%s/%s.png", sub, name);
    save_window_png(GTK_WINDOW(g_app.win), path);
}

/* Run-state capture (FLOWPILOT_GUI_STATE_SHOT_WF=<workflow id>): opens that workflow in the
 * Designer, presses the real "Save & Run", and captures the live Running / Retry states of the
 * real engine run into <dir>/extra/. Used with tests/fixtures/gui_states_demo.json. */
static int g_state_step;

static gboolean state_shot_tick(gpointer ud)
{
    GtkApplication *app = ud;
    const char *tag = getenv("FLOWPILOT_GUI_STATE_TAG");
    char name[96];
    switch (g_state_step++) {
    case 0:
        switch_screen(&g_app, "designer");
        fp_gui_open_workflow_in_designer(&g_app, atoi(getenv("FLOWPILOT_GUI_STATE_SHOT_WF")));
        break;
    case 2:
        click_button_by_label(GTK_WIDGET(g_app.win), "Save & Run");
        break;
    case 4:
        snprintf(name, sizeof name, "states_%s_canvas_logs", tag ? tag : "dark");
        shot_extra(name);
        fp_designer_script_show_tab(1);
        break;
    case 5:
        snprintf(name, sizeof name, "states_%s_task_metrics", tag ? tag : "dark");
        shot_extra(name);
        g_application_quit(G_APPLICATION(app));
        return G_SOURCE_REMOVE;
    default:
        break;
    }
    return G_SOURCE_CONTINUE;
}

/* ---- Scripted verification (FLOWPILOT_GUI_SCRIPT=<file>, needs FLOWPILOT_GUI_SCREENSHOT_DIR) ----
 * One command per line; drives the real widgets (nav, button clicks, focus moves) and writes PNGs
 * of the main window or of the open dialog. Commands: nav <id>, click <label>, wait <ms>,
 * shot <name>, shotdlg <name>, dlgcancel, tab <n>, shifttab <n>, focus, opendes <wf id>,
 * select <task idx>, key <Left|Right|Up|Down|Return|Escape|Delete> [shift], settext <field
 * name prefix>=<text>, scrollend, size, quit. */
static GPtrArray *g_script;
static guint g_script_i;
static guint g_script_wait;

static GtkWindow *script_dialog(void)
{
    GListModel *tl = gtk_window_get_toplevels();
    GtkWindow *found = NULL;
    for (guint i = 0; i < g_list_model_get_n_items(tl); i++) {
        GtkWindow *w = g_list_model_get_item(tl, i);
        if (w != GTK_WINDOW(g_app.win) && gtk_widget_get_visible(GTK_WIDGET(w))) {
            found = w;
        }
        g_object_unref(w);
    }
    return found;
}

static void script_shot(GtkWindow *w, const char *name)
{
    char path[700];
    snprintf(path, sizeof path, "%s/%s.png", getenv("FLOWPILOT_GUI_SCREENSHOT_DIR"), name);
    save_window_png(w, path);
    printf("[script] shot %s %dx%d\n", name, gtk_widget_get_width(GTK_WIDGET(w)),
           gtk_widget_get_height(GTK_WIDGET(w)));
}

static GtkWidget *script_find_field(GtkWidget *w, const char *prefix)
{
    const char *n = g_object_get_data(G_OBJECT(w), "fp-a11y-name");
    if (n && GTK_IS_ENTRY(w) && g_str_has_prefix(n, prefix)) {
        return w;
    }
    for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        GtkWidget *r = script_find_field(c, prefix);
        if (r) {
            return r;
        }
    }
    return NULL;
}

static GtkScrolledWindow *script_find_scroller(GtkWidget *w)
{
    if (GTK_IS_SCROLLED_WINDOW(w) && gtk_widget_get_mapped(w)) {
        GtkAdjustment *a = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(w));
        if (gtk_adjustment_get_upper(a) > gtk_adjustment_get_page_size(a) + 1.0) {
            return GTK_SCROLLED_WINDOW(w);
        }
    }
    for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        GtkScrolledWindow *r = script_find_scroller(c);
        if (r) {
            return r;
        }
    }
    return NULL;
}

static void script_describe_focus(void)
{
    GtkWindow *top = script_dialog() ? script_dialog() : GTK_WINDOW(g_app.win);
    GtkWidget *f = gtk_window_get_focus(top);
    if (!f) {
        printf("[script] focus: none\n");
        return;
    }
    const char *lab = NULL;
    for (GtkWidget *p = f; p && !lab; p = gtk_widget_get_parent(p)) {
        if (GTK_IS_BUTTON(p)) {
            lab = fp_gui_button_label(p);
            if (!lab) {
                lab = gtk_widget_get_tooltip_text(p);
            }
            break;
        }
        const char *n = g_object_get_data(G_OBJECT(p), "fp-a11y-name");
        if (n) {
            lab = n;
        }
    }
    printf("[script] focus: %s visible=%d window_active=%d focus_visible=%d label=%s\n",
           G_OBJECT_TYPE_NAME(f), gtk_widget_has_visible_focus(f), gtk_window_is_active(top),
           gtk_window_get_focus_visible(top), lab ? lab : "-");
}

static gboolean script_tick(gpointer ud)
{
    GtkApplication *app = ud;
    if (g_script_wait > 250) {
        g_script_wait -= 250;
        return G_SOURCE_CONTINUE;
    }
    g_script_wait = 0;
    if (!g_script) {
        gchar *txt = NULL;
        g_script = g_ptr_array_new_with_free_func(g_free);
        if (g_file_get_contents(getenv("FLOWPILOT_GUI_SCRIPT"), &txt, NULL, NULL)) {
            gchar **lines = g_strsplit(txt, "\n", -1);
            for (int i = 0; lines[i]; i++) {
                g_strstrip(lines[i]);
                if (lines[i][0] && lines[i][0] != '#') {
                    g_ptr_array_add(g_script, g_strdup(lines[i]));
                }
            }
            g_strfreev(lines);
            g_free(txt);
        }
    }
    if (g_script_i >= g_script->len) {
        g_application_quit(G_APPLICATION(app));
        return G_SOURCE_REMOVE;
    }
    const char *ln = g_script->pdata[g_script_i++];
    char cmd[32] = "";
    const char *arg = "";
    const char *sp = strchr(ln, ' ');
    snprintf(cmd, sizeof cmd, "%.*s", sp ? (int)(sp - ln) : (int)strlen(ln), ln);
    if (sp) {
        arg = sp + 1;
    }
    GtkWindow *dlg = script_dialog();
    if (strcmp(cmd, "nav") == 0) {
        switch_screen(&g_app, arg);
    } else if (strcmp(cmd, "click") == 0) {
        if (!click_button_by_label(dlg ? GTK_WIDGET(dlg) : GTK_WIDGET(g_app.win), arg)) {
            printf("[script] click: no enabled button '%s'\n", arg);
        }
    } else if (strcmp(cmd, "wait") == 0) {
        g_script_wait = (guint)atoi(arg);
    } else if (strcmp(cmd, "shot") == 0) {
        script_shot(GTK_WINDOW(g_app.win), arg);
    } else if (strcmp(cmd, "shotdlg") == 0) {
        if (dlg) {
            script_shot(dlg, arg);
        } else {
            printf("[script] shotdlg: no dialog open\n");
        }
    } else if (strcmp(cmd, "dlgkey") == 0) {
        /* Verification aid (synthetic): Escape goes through the dialog's key controller;
         * Enter activates the widget that has the dialog's keyboard focus. */
        if (!dlg) {
            printf("[script] dlgkey: no dialog open\n");
        } else if (strcmp(arg, "Enter") == 0) {
            GtkWidget *f = gtk_window_get_focus(dlg);
            printf("[script] dlg focus: %s\n",
                   f && GTK_IS_BUTTON(f) ? gtk_button_get_label(GTK_BUTTON(f)) : "(none)");
            if (f) {
                gtk_widget_activate(f);
            }
        } else {
            GListModel *cl = gtk_widget_observe_controllers(GTK_WIDGET(dlg));
            for (guint i = 0; i < g_list_model_get_n_items(cl); i++) {
                GtkEventController *ec = g_list_model_get_item(cl, i);
                if (GTK_IS_EVENT_CONTROLLER_KEY(ec)) {
                    gboolean ret = FALSE;
                    g_signal_emit_by_name(ec, "key-pressed", (guint)GDK_KEY_Escape, 0u,
                                          (GdkModifierType)0, &ret);
                }
                g_object_unref(ec);
            }
            g_object_unref(cl);
        }
    } else if (strcmp(cmd, "dlgcancel") == 0) {
        if (dlg) {
            if (!click_button_by_label(GTK_WIDGET(dlg), "Cancel")) {
                gtk_window_close(dlg);
            }
        }
    } else if (strcmp(cmd, "tab") == 0 || strcmp(cmd, "shifttab") == 0) {
        GtkWidget *top = dlg ? GTK_WIDGET(dlg) : GTK_WIDGET(g_app.win);
        for (int i = 0; i < atoi(arg); i++) {
            /* "move-focus" is the keybinding signal behind Tab / Shift+Tab */
            /* a real key press switches focus indication on; do the same */
            gtk_window_set_focus_visible(GTK_WINDOW(top), TRUE);
            g_signal_emit_by_name(top, "move-focus",
                                  strcmp(cmd, "tab") == 0 ? GTK_DIR_TAB_FORWARD
                                                          : GTK_DIR_TAB_BACKWARD);
            if (g_str_has_prefix(arg, "1 ") || atoi(arg) <= 60) {
                script_describe_focus();
            }
        }
    } else if (strcmp(cmd, "focus") == 0) {
        script_describe_focus();
    } else if (strcmp(cmd, "opendes") == 0) {
        switch_screen(&g_app, "designer");
        fp_gui_open_workflow_in_designer(&g_app, atoi(arg));
    } else if (strcmp(cmd, "select") == 0) {
        fp_designer_script_select(atoi(arg));
    } else if (strcmp(cmd, "key") == 0) {
        static const struct {
            const char *n;
            guint k;
        } keys[] = {{"Left", GDK_KEY_Left},     {"Right", GDK_KEY_Right},
                    {"Up", GDK_KEY_Up},         {"Down", GDK_KEY_Down},
                    {"Return", GDK_KEY_Return}, {"Escape", GDK_KEY_Escape},
                    {"Delete", GDK_KEY_Delete}};
        for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
            if (g_str_has_prefix(arg, keys[i].n)) {
                fp_designer_script_key(keys[i].k, strstr(arg, "shift") != NULL);
            }
        }
    } else if (strcmp(cmd, "settext") == 0) {
        const char *eq = strchr(arg, '=');
        if (eq) {
            char *pre = g_strndup(arg, (gsize)(eq - arg));
            GtkWidget *f = script_find_field(GTK_WIDGET(g_app.win), pre);
            if (f) {
                gtk_editable_set_text(GTK_EDITABLE(f), eq + 1);
            } else {
                printf("[script] settext: no field '%s'\n", pre);
            }
            g_free(pre);
        }
    } else if (strcmp(cmd, "scrollend") == 0) {
        GtkScrolledWindow *sw = script_find_scroller(GTK_WIDGET(g_app.win));
        if (sw) {
            GtkAdjustment *a = gtk_scrolled_window_get_vadjustment(sw);
            gtk_adjustment_set_value(a, gtk_adjustment_get_upper(a));
        } else {
            printf("[script] scrollend: nothing scrolls\n");
        }
    } else if (strcmp(cmd, "size") == 0) {
        printf("[script] window %dx%d\n", gtk_widget_get_width(GTK_WIDGET(g_app.win)),
               gtk_widget_get_height(GTK_WIDGET(g_app.win)));
    } else if (strcmp(cmd, "measure") == 0) {
        /* minimum size each page asks for, and the widget chain that forces the width */
        for (GtkWidget *sw = gtk_widget_get_first_child(GTK_WIDGET(g_app.stack)); sw;
             sw = gtk_widget_get_next_sibling(sw)) {
            GtkWidget *c = GTK_IS_SCROLLED_WINDOW(sw)
                               ? gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(sw))
                               : sw;
            if (GTK_IS_VIEWPORT(c)) {
                c = gtk_viewport_get_child(GTK_VIEWPORT(c));
            }
            int mw = 0, mh = 0;
            gtk_widget_measure(c, GTK_ORIENTATION_HORIZONTAL, -1, &mw, NULL, NULL, NULL);
            gtk_widget_measure(c, GTK_ORIENTATION_VERTICAL, -1, &mh, NULL, NULL, NULL);
            printf("[script] page %s min %dx%d\n",
                   gtk_stack_page_get_name(gtk_stack_get_page(g_app.stack, sw)), mw, mh);
            GtkWidget *w = c;
            for (int depth = 0; mw > 760 && depth < 14 && w; depth++) {
                GtkWidget *best = NULL;
                int bw = -1;
                for (GtkWidget *k = gtk_widget_get_first_child(w); k;
                     k = gtk_widget_get_next_sibling(k)) {
                    int kw = 0;
                    gtk_widget_measure(k, GTK_ORIENTATION_HORIZONTAL, -1, &kw, NULL, NULL, NULL);
                    if (kw > bw) {
                        bw = kw;
                        best = k;
                    }
                }
                if (!best) {
                    break;
                }
                printf("[script]   %*s%s min %d\n", depth * 2, "", G_OBJECT_TYPE_NAME(best), bw);
                w = best;
            }
        }
    } else if (strcmp(cmd, "quit") == 0) {
        g_application_quit(G_APPLICATION(app));
        return G_SOURCE_REMOVE;
    }
    fflush(stdout);
    return G_SOURCE_CONTINUE;
}

static gboolean screenshot_tick(gpointer ud)
{
    const bool extra = getenv("FLOWPILOT_GUI_SCREENSHOT_EXTRA") != NULL;
    GtkApplication *app = ud;
    const char *dir = getenv("FLOWPILOT_GUI_SCREENSHOT_DIR");
    int screen = g_shot_step / 2;
    if (screen >= NAV_COUNT) {
        /* scripted interaction: build a workflow with the real designer buttons and save it */
        int k = g_shot_step - NAV_COUNT * 2;
        bool ok = true;
        switch (k) {
        case 0:
            fp_gui_new_workflow_in_designer(&g_app);
            break;
        case 1:
        case 2:
            ok = click_button_by_label(GTK_WIDGET(g_app.win), "Add Task");
            break;
        case 3:
            fp_designer_script_connect(0, 1); /* edge task 1 -> task 2 */
            break;
        case 4:
            if (extra) {
                shot_extra("12_designer_connected_selected");
            }
            ok = click_button_by_label(GTK_WIDGET(g_app.win), "Save & Run");
            break;
        case 6:
            if (extra) {
                shot_extra("11_designer_run_succeeded");
            }
            break;
        case 7:
            switch_screen(&g_app, "logs");
            fp_logs_script_show(&g_app, 3, "hello"); /* Command Runner run: search its stdout */
            break;
        case 9:
            ok = click_button_by_label(GTK_WIDGET(g_app.win), "Export Log");
            break;
        case 10:
            switch_screen(&g_app, "settings");
            break;
        case 11:
            fp_settings_script_set_concurrency(3); /* after the screen's own refresh has landed */
            ok = click_button_by_label(GTK_WIDGET(g_app.win), "Save Settings");
            break;
        case 14:
            if (extra) {
                switch_screen(&g_app, "designer");
                fp_gui_open_workflow_in_designer(&g_app, 2); /* failure + retry demo */
                break;
            }
            g_application_quit(G_APPLICATION(app));
            return G_SOURCE_REMOVE;
        case 15:
            if (extra) {
                ok = click_button_by_label(GTK_WIDGET(g_app.win), "Save & Run");
            }
            break;
        case 17:
            if (extra) {
                shot_extra("13_designer_run_failed");
                fp_gui_apply_theme(&g_app, "light");
            }
            break;
        case 19:
            if (extra) {
                shot_extra("14_light_designer");
                switch_screen(&g_app, "dashboard");
            }
            break;
        case 21:
            if (extra) {
                shot_extra("15_light_dashboard");
                switch_screen(&g_app, "history");
            }
            break;
        case 23:
            if (extra) {
                shot_extra("16_light_history");
                g_application_quit(G_APPLICATION(app));
                return G_SOURCE_REMOVE;
            }
            break;
        default:
            break;
        }
        if ((k <= 11 || k == 15) && (k == 1 || k == 2 || k == 4 || k == 9 || k == 11 || !ok)) {
            fprintf(stderr, "scripted step %d: %s\n", k, ok ? "ok" : "NOT FOUND");
        }
        g_shot_step++;
        return G_SOURCE_CONTINUE;
    }
    if (g_shot_step % 2 == 0) {
        switch_screen(&g_app, NAV_IDS[screen]);
        if (strcmp(NAV_IDS[screen], "designer") == 0) {
            fp_gui_open_workflow_in_designer(&g_app,
                                             1); /* populate: real workflow from the engine */
        }
        if (strcmp(NAV_IDS[screen], "command") == 0) {
            fp_command_prefill_and_run("sh -c 'echo hello from FlowPilot; echo oops >&2; exit 3'");
        }
    } else {
        char path[600];
        snprintf(path, sizeof path, "%s/%d_%s.png", dir, screen + 1, NAV_IDS[screen]);
        save_window_png(GTK_WINDOW(g_app.win), path);
    }
    g_shot_step++;
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
    GtkApplication *app = gtk_application_new("org.flowpilot.Desktop", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    int rc = g_application_run(G_APPLICATION(app), argc, argv);
    fp_gui_conn_free(g_app.conn);
    fp_workflow_free(g_app.designer_wf);
    g_object_unref(app);
    return rc;
}
