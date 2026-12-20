/* About screen: product identity plus real engine facts (GET_ENGINE_STATUS). */
#include <stdio.h>
#include <string.h>

#include "flowpilot/util.h"
#include "flowpilot/version.h"
#include "gui.h"

static struct {
    GtkLabel *engine_ver, *pid, *uptime, *db, *sock;
} g_about;

static void on_status(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        gtk_label_set_text(g_about.engine_ver, "Engine offline");
        gtk_label_set_text(g_about.pid, "—");
        gtk_label_set_text(g_about.uptime, "—");
        gtk_label_set_text(g_about.db, "—");
        gtk_label_set_text(g_about.sock, "—");
        return;
    }
    char b[96];
    gtk_label_set_text(g_about.engine_ver, fp_json_str(d, "version", "?"));
    snprintf(b, sizeof b, "%lld", (long long)fp_json_int(d, "pid", 0));
    gtk_label_set_text(g_about.pid, b);
    snprintf(b, sizeof b, "%lld s", (long long)fp_json_int(d, "uptime_s", 0));
    gtk_label_set_text(g_about.uptime, b);
    gtk_label_set_text(g_about.db, fp_json_str(d, "db_path", "—"));
    gtk_label_set_text(g_about.sock, fp_json_str(d, "socket_path", "—"));
}

static void refresh_about(fp_gui_app *app)
{
    fp_gui_conn_call(app->conn, "GET_ENGINE_STATUS", NULL, on_status, NULL);
}

static GtkWidget *info_row(const char *key, GtkLabel **val)
{
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *k = gtk_label_new(key);
    gtk_widget_add_css_class(k, "fp-field-label");
    gtk_label_set_xalign(GTK_LABEL(k), 0.0f);
    gtk_widget_set_size_request(k, 120, -1);
    GtkWidget *v = gtk_label_new("—");
    gtk_widget_add_css_class(v, "fp-mono");
    gtk_label_set_xalign(GTK_LABEL(v), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(v), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(v), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(v, TRUE);
    *val = GTK_LABEL(v);
    gtk_box_append(GTK_BOX(r), k);
    gtk_box_append(GTK_BOX(r), v);
    return r;
}

GtkWidget *fp_screen_about_new(fp_gui_app *app)
{
    app->refresh_about = refresh_about;

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_top(root, 22);
    gtk_widget_set_margin_bottom(root, 18);
    gtk_widget_set_margin_start(root, 24);
    gtk_widget_set_margin_end(root, 24);

    GtkWidget *title = gtk_label_new("About");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_box_append(GTK_BOX(root), title);

    GtkWidget *hero = fp_gui_card_new();
    GtkWidget *hrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    GtkWidget *logo = fp_gui_logo_picture(true, 260, 177);
    if (!logo) {
        logo = fp_gui_icon("mail-send-symbolic", 36);
        gtk_widget_add_css_class(logo, "fp-logo");
    }
    gtk_widget_set_valign(logo, GTK_ALIGN_CENTER);
    GtkWidget *ht = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    char v[96];
    snprintf(v, sizeof v, "Dependency-aware process workflow manager  ·  version %s", fp_version());
    GtkWidget *sub = gtk_label_new(v);
    gtk_widget_add_css_class(sub, "fp-muted");
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    gtk_box_append(GTK_BOX(ht), sub);
    gtk_widget_set_valign(ht, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(hrow), logo);
    gtk_box_append(GTK_BOX(hrow), ht);
    gtk_box_append(GTK_BOX(hero), hrow);
    GtkWidget *desc = gtk_label_new(
        "FlowPilot runs workflows of ordinary POSIX processes in dependency order. A separate "
        "single-threaded engine daemon (fork / exec / wait, poll(), process groups) does the "
        "work; this desktop application talks to it over a Unix domain socket and never runs "
        "tasks itself.");
    gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
    gtk_label_set_xalign(GTK_LABEL(desc), 0.0f);
    gtk_widget_add_css_class(desc, "fp-muted");
    gtk_box_append(GTK_BOX(hero), desc);
    gtk_box_append(GTK_BOX(root), hero);

    GtkWidget *grid = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);

    GtkWidget *eng = fp_gui_card_new();
    gtk_widget_set_hexpand(eng, TRUE);
    GtkWidget *et = gtk_label_new("Running engine");
    gtk_widget_add_css_class(et, "fp-section-title");
    gtk_label_set_xalign(GTK_LABEL(et), 0.0f);
    gtk_box_append(GTK_BOX(eng), et);
    gtk_box_append(GTK_BOX(eng), info_row("Engine version", &g_about.engine_ver));
    gtk_box_append(GTK_BOX(eng), info_row("Process ID", &g_about.pid));
    gtk_box_append(GTK_BOX(eng), info_row("Uptime", &g_about.uptime));
    gtk_box_append(GTK_BOX(eng), info_row("Database", &g_about.db));
    gtk_box_append(GTK_BOX(eng), info_row("Socket", &g_about.sock));
    gtk_box_append(GTK_BOX(grid), eng);

    GtkWidget *tech = fp_gui_card_new();
    gtk_widget_set_hexpand(tech, TRUE);
    GtkWidget *tt = gtk_label_new("Built with");
    gtk_widget_add_css_class(tt, "fp-section-title");
    gtk_label_set_xalign(GTK_LABEL(tt), 0.0f);
    gtk_box_append(GTK_BOX(tech), tt);
    static const char *const stack_lines[] = {"C17 on Linux / POSIX", "GTK4 desktop interface",
                                              "SQLite3 persistence (history, logs, samples)",
                                              "JSON-GLib wire protocol over a Unix domain socket",
                                              "CMake + Ninja, Check unit tests"};
    for (size_t i = 0; i < sizeof stack_lines / sizeof *stack_lines; i++) {
        GtkWidget *l = gtk_label_new(stack_lines[i]);
        gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
        gtk_widget_add_css_class(l, "fp-mono");
        gtk_box_append(GTK_BOX(tech), l);
    }
    gtk_box_append(GTK_BOX(grid), tech);
    gtk_box_append(GTK_BOX(root), grid);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(root), spacer);
    return root;
}
