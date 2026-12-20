/* Screen 1 (Dashboard) and Screen 2 (Workflows) — backed entirely by real Engine IPC. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/protocol.h"
#include "flowpilot/util.h"
#include "gui.h"

static void clear_listbox(GtkListBox *lb)
{
    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(GTK_WIDGET(lb))) != NULL) {
        gtk_list_box_remove(lb, ch);
    }
}

/* =============================== Screen 1: Dashboard =============================== */

static void on_wf_run_clicked(GtkButton *b, gpointer ud);
static void on_wf_edit_clicked(GtkButton *b, gpointer ud);

typedef struct {
    fp_gui_app *app;
    GtkLabel *k_workflows;
    GtkLabel *k_executions;
    GtkLabel *k_succeeded;
    GtkLabel *k_failed;
    GtkLabel *k_running;
    GtkLabel *k_engine;
    GtkLabel *k_engine_sub;
    GtkLabel *eng_info;
    GtkListBox *recent_list;
    GtkStack *recent_stack;
    GtkListBox *wf_list;
    GtkStack *wf_stack;
    GtkWidget *donut;
    GtkLabel *donut_total;
    GtkLabel *lg_ok, *lg_fail, *lg_other;
    double n_ok, n_fail, n_other;
} dash_view;

static dash_view g_dash;

static GtkWidget *make_kpi_card(const char *icon, const char *icon_css, const char *label,
                                GtkLabel **val_out, GtkLabel **sub_out)
{
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(card, "fp-card");
    gtk_widget_set_hexpand(card, TRUE);
    GtkWidget *ic = fp_gui_icon(icon, 20);
    gtk_widget_add_css_class(ic, "fp-kpi-icon");
    if (icon_css) {
        gtk_widget_add_css_class(ic, icon_css);
    }
    gtk_widget_set_valign(ic, GTK_ALIGN_CENTER);
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    GtkWidget *l = gtk_label_new(label);
    gtk_widget_add_css_class(l, "fp-kpi-lbl");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    GtkWidget *v = gtk_label_new("0");
    gtk_widget_add_css_class(v, "fp-kpi-val");
    gtk_label_set_xalign(GTK_LABEL(v), 0.0f);
    gtk_box_append(GTK_BOX(col), l);
    gtk_box_append(GTK_BOX(col), v);
    if (sub_out) {
        GtkWidget *s = gtk_label_new("");
        gtk_widget_add_css_class(s, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(s), 0.0f);
        gtk_box_append(GTK_BOX(col), s);
        *sub_out = GTK_LABEL(s);
    }
    gtk_box_append(GTK_BOX(card), ic);
    gtk_box_append(GTK_BOX(card), col);
    *val_out = GTK_LABEL(v);
    return card;
}

static void on_recent_inspect(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t eid = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "exec-id");
    fp_gui_inspect_execution(g_dash.app, eid, "executions");
}

/* Execution status distribution: arcs are drawn from the real succeeded/failed/other counts. */
static void donut_draw(GtkDrawingArea *a, cairo_t *cr, int w, int h, gpointer ud)
{
    (void)a;
    (void)ud;
    double cx = (double)w / 2.0, cy = (double)h / 2.0;
    double lw = 16.0;
    double r = (double)(w < h ? w : h) / 2.0 - lw / 2.0 - 2.0;
    double tot = g_dash.n_ok + g_dash.n_fail + g_dash.n_other;
    cairo_set_line_width(cr, lw);
    cairo_set_source_rgba(cr, 0.55, 0.62, 0.75, 0.20);
    cairo_arc(cr, cx, cy, r, 0.0, 2.0 * G_PI);
    cairo_stroke(cr);
    if (tot <= 0.0) {
        return;
    }
    const double cols[3][3] = {{0.13, 0.77, 0.37}, {0.94, 0.27, 0.27}, {0.31, 0.51, 0.96}};
    const double vals[3] = {g_dash.n_ok, g_dash.n_fail, g_dash.n_other};
    double a0 = -G_PI / 2.0;
    for (int i = 0; i < 3; i++) {
        if (vals[i] <= 0.0) {
            continue;
        }
        double a1 = a0 + 2.0 * G_PI * vals[i] / tot;
        cairo_set_source_rgb(cr, cols[i][0], cols[i][1], cols[i][2]);
        cairo_arc(cr, cx, cy, r, a0, a1);
        cairo_stroke(cr);
        a0 = a1;
    }
}

static void set_legend(GtkLabel *l, double n, double tot)
{
    char b[48];
    snprintf(b, sizeof b, "%.0f  (%.0f%%)", n, tot > 0.0 ? n * 100.0 / tot : 0.0);
    gtk_label_set_text(l, b);
}

static void on_dash_resp(void *ud, bool ok, JsonObject *d)
{
    dash_view *v = ud;
    if (!ok) {
        return;
    }
    char buf[64];
    snprintf(buf, sizeof buf, "%lld", (long long)fp_json_int(d, "workflows", 0));
    gtk_label_set_text(v->k_workflows, buf);
    snprintf(buf, sizeof buf, "%lld", (long long)fp_json_int(d, "executions", 0));
    gtk_label_set_text(v->k_executions, buf);
    snprintf(buf, sizeof buf, "%lld", (long long)fp_json_int(d, "succeeded", 0));
    gtk_label_set_text(v->k_succeeded, buf);
    snprintf(buf, sizeof buf, "%lld", (long long)fp_json_int(d, "failed", 0));
    gtk_label_set_text(v->k_failed, buf);
    snprintf(buf, sizeof buf, "%lld", (long long)fp_json_int(d, "running_tasks", 0));
    gtk_label_set_text(v->k_running, buf);

    int64_t total = fp_json_int(d, "executions", 0);
    int64_t okn = fp_json_int(d, "succeeded", 0);
    int64_t failn = fp_json_int(d, "failed", 0);
    int64_t other = total - okn - failn;
    v->n_ok = (double)okn;
    v->n_fail = (double)failn;
    v->n_other = other > 0 ? (double)other : 0.0;
    double tot = v->n_ok + v->n_fail + v->n_other;
    snprintf(buf, sizeof buf, "%lld", (long long)total);
    gtk_label_set_text(v->donut_total, buf);
    set_legend(v->lg_ok, v->n_ok, tot);
    set_legend(v->lg_fail, v->n_fail, tot);
    set_legend(v->lg_other, v->n_other, tot);
    gtk_widget_queue_draw(v->donut);

    clear_listbox(v->recent_list);
    JsonArray *rec =
        json_object_has_member(d, "recent") ? json_object_get_array_member(d, "recent") : NULL;
    if (!rec || json_array_get_length(rec) == 0) {
        gtk_stack_set_visible_child_name(v->recent_stack, "empty");
        return;
    }
    gtk_stack_set_visible_child_name(v->recent_stack, "list");
    for (guint i = 0; i < json_array_get_length(rec); i++) {
        JsonObject *e = json_array_get_object_element(rec, i);
        int64_t eid = fp_json_int(e, "id", 0);
        const char *wname = fp_json_str(e, "workflow_name", "Workflow");
        const char *st = fp_json_str(e, "status", "UNKNOWN");
        int64_t dur = fp_json_int(e, "duration_ms", 0);
        char ts[32], meta[160];
        fp_gui_format_ts(fp_json_int(e, "started_at_ms", 0), ts, sizeof ts);
        snprintf(meta, sizeof meta, "#%lld  •  %s  •  %lld ms", (long long)eid, ts, (long long)dur);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(left, TRUE);
        GtkWidget *nl = gtk_label_new(wname);
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(nl), PANGO_ELLIPSIZE_END);
        GtkWidget *ml = gtk_label_new(meta);
        gtk_widget_add_css_class(ml, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(ml), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(ml), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(left), nl);
        gtk_box_append(GTK_BOX(left), ml);

        GtkWidget *badge = fp_gui_make_badge(st, NULL);
        fp_gui_update_state_badge(badge, st);

        GtkWidget *btn = fp_gui_button("find-location-symbolic", NULL, "fp-btn-ghost");
        gtk_widget_set_tooltip_text(btn, "Inspect this execution in the Execution Monitor");
        fp_gui_a11y_name(btn, "Inspect execution");
        g_object_set_data(G_OBJECT(btn), "exec-id", (gpointer)(intptr_t)eid);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_recent_inspect), NULL);

        gtk_box_append(GTK_BOX(row), left);
        gtk_box_append(GTK_BOX(row), badge);
        gtk_box_append(GTK_BOX(row), btn);
        gtk_list_box_append(v->recent_list, row);
    }
}

static void on_eng_status_resp(void *ud, bool ok, JsonObject *d)
{
    dash_view *v = ud;
    if (!ok) {
        gtk_label_set_text(v->eng_info,
                           "Engine disconnected — start or reconnect it with the banner above.");
        gtk_label_set_text(v->k_engine, "Offline");
        gtk_label_set_text(v->k_engine_sub, "not connected");
        return;
    }
    char info[512];
    snprintf(info, sizeof info, "Engine PID %lld  •  v%s  •  max concurrency %lld  •  database %s",
             (long long)fp_json_int(d, "pid", 0), fp_json_str(d, "version", "?"),
             (long long)fp_json_int(d, "max_concurrent_processes", 0),
             fp_json_str(d, "db_path", ""));
    gtk_label_set_text(v->eng_info, info);
    gtk_label_set_text(v->k_engine, "Online");
    snprintf(info, sizeof info, "uptime %lld s", (long long)fp_json_int(d, "uptime_s", 0));
    gtk_label_set_text(v->k_engine_sub, info);
}

static void on_dash_wf_list(void *ud, bool ok, JsonObject *d)
{
    dash_view *v = ud;
    if (!ok) {
        return;
    }
    clear_listbox(v->wf_list);
    JsonArray *arr = json_object_has_member(d, "workflows")
                         ? json_object_get_array_member(d, "workflows")
                         : NULL;
    guint n = arr ? json_array_get_length(arr) : 0;
    if (n == 0) {
        gtk_stack_set_visible_child_name(v->wf_stack, "empty");
        return;
    }
    gtk_stack_set_visible_child_name(v->wf_stack, "list");
    guint m = n < 64 ? n : 64;
    bool used[64] = {false};
    for (int pass = 0; pass < 5; pass++) {
        int best = -1;
        int64_t best_ts = 0;
        for (guint i = 0; i < m; i++) {
            int64_t ts = fp_json_int(json_array_get_object_element(arr, i), "updated_at_ms", 0);
            if (!used[i] && (best < 0 || ts > best_ts)) {
                best = (int)i;
                best_ts = ts;
            }
        }
        if (best < 0) {
            break;
        }
        used[best] = true;
        JsonObject *w = json_array_get_object_element(arr, (guint)best);
        int64_t id = fp_json_int(w, "id", 0);
        char ts[32], meta[96];
        fp_gui_format_ts(fp_json_int(w, "updated_at_ms", 0), ts, sizeof ts);
        snprintf(meta, sizeof meta, "%lld task(s)  •  %s",
                 (long long)fp_json_int(w, "task_count", 0), ts);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        gtk_widget_set_hexpand(left, TRUE);
        GtkWidget *nl = gtk_label_new(fp_json_str(w, "name", "Workflow"));
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(nl), PANGO_ELLIPSIZE_END);
        GtkWidget *ml = gtk_label_new(meta);
        gtk_widget_add_css_class(ml, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(ml), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(ml), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(left), nl);
        gtk_box_append(GTK_BOX(left), ml);
        GtkWidget *b_open = fp_gui_button("document-edit-symbolic", NULL, "fp-btn-ghost");
        GtkWidget *b_run = fp_gui_button("media-playback-start-symbolic", NULL, "fp-btn-primary");
        gtk_widget_set_tooltip_text(b_open, "Open in Workflow Designer");
        gtk_widget_set_tooltip_text(b_run, "Run this workflow");
        g_object_set_data(G_OBJECT(b_open), "wf-id", (gpointer)(intptr_t)id);
        g_object_set_data(G_OBJECT(b_run), "wf-id", (gpointer)(intptr_t)id);
        g_signal_connect(b_open, "clicked", G_CALLBACK(on_wf_edit_clicked), NULL);
        g_signal_connect(b_run, "clicked", G_CALLBACK(on_wf_run_clicked), NULL);
        gtk_box_append(GTK_BOX(row), left);
        gtk_box_append(GTK_BOX(row), b_open);
        gtk_box_append(GTK_BOX(row), b_run);
        gtk_list_box_append(v->wf_list, row);
    }
}

static void refresh_dashboard(fp_gui_app *app)
{
    fp_gui_conn_call(app->conn, "GET_DASHBOARD", NULL, on_dash_resp, &g_dash);
    fp_gui_conn_call(app->conn, "GET_ENGINE_STATUS", NULL, on_eng_status_resp, &g_dash);
    fp_gui_conn_call(app->conn, "LIST_WORKFLOWS", NULL, on_dash_wf_list, &g_dash);
}

static void on_dash_new_wf(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_new_workflow_in_designer(ud);
}

static void on_dash_refresh_btn(GtkButton *b, gpointer ud)
{
    (void)b;
    refresh_dashboard(ud);
}

static void on_dash_open_cmd(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_show_screen(ud, "command");
}

static void on_dash_open_hist(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_show_screen(ud, "history");
}

static GtkWidget *legend_row(const char *name, const char *dot_css, GtkLabel **val)
{
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(dot, "fp-dot");
    gtk_widget_add_css_class(dot, dot_css);
    gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);
    GtkWidget *n = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(n), 0.0f);
    gtk_widget_set_hexpand(n, TRUE);
    GtkWidget *v = gtk_label_new("0  (0%)");
    gtk_widget_add_css_class(v, "fp-mono");
    *val = GTK_LABEL(v);
    gtk_box_append(GTK_BOX(r), dot);
    gtk_box_append(GTK_BOX(r), n);
    gtk_box_append(GTK_BOX(r), v);
    return r;
}

static GtkWidget *titled_card(const char *title, GtkWidget **body_out)
{
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(card, "fp-card");
    GtkWidget *t = gtk_label_new(title);
    gtk_widget_add_css_class(t, "fp-section-title");
    gtk_label_set_xalign(GTK_LABEL(t), 0.0f);
    gtk_box_append(GTK_BOX(card), t);
    *body_out = card;
    return card;
}

GtkWidget *fp_screen_dashboard_new(fp_gui_app *app)
{
    g_dash.app = app;
    app->refresh_dashboard = refresh_dashboard;

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_top(root, 20);
    gtk_widget_set_margin_bottom(root, 18);
    gtk_widget_set_margin_start(root, 24);
    gtk_widget_set_margin_end(root, 24);

    /* Title + quick actions */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *tcol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(tcol, TRUE);
    GtkWidget *title = gtk_label_new("Welcome to FlowPilot");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    GtkWidget *elbl = gtk_label_new("Checking engine connection…");
    gtk_widget_add_css_class(elbl, "fp-page-sub");
    gtk_label_set_xalign(GTK_LABEL(elbl), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(elbl), PANGO_ELLIPSIZE_MIDDLE);
    g_dash.eng_info = GTK_LABEL(elbl);
    gtk_box_append(GTK_BOX(tcol), title);
    gtk_box_append(GTK_BOX(tcol), elbl);
    GtkWidget *b_ref = fp_gui_button("view-refresh-symbolic", "Refresh", "fp-btn-ghost");
    GtkWidget *b_cmd = fp_gui_button("utilities-terminal-symbolic", "Run Command", NULL);
    GtkWidget *b_hist = fp_gui_button("document-open-recent-symbolic", "History", NULL);
    GtkWidget *b_new = fp_gui_button("list-add-symbolic", "New Workflow", "fp-btn-primary");
    g_signal_connect(b_new, "clicked", G_CALLBACK(on_dash_new_wf), app);
    g_signal_connect(b_ref, "clicked", G_CALLBACK(on_dash_refresh_btn), app);
    g_signal_connect(b_cmd, "clicked", G_CALLBACK(on_dash_open_cmd), app);
    g_signal_connect(b_hist, "clicked", G_CALLBACK(on_dash_open_hist), app);
    gtk_box_append(GTK_BOX(top), tcol);
    gtk_box_append(GTK_BOX(top), b_ref);
    gtk_box_append(GTK_BOX(top), b_hist);
    gtk_box_append(GTK_BOX(top), b_cmd);
    gtk_box_append(GTK_BOX(top), b_new);
    gtk_box_append(GTK_BOX(root), top);

    /* KPI cards (reflow on narrow windows) */
    GtkWidget *kpis = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(kpis), GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(kpis), TRUE);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(kpis), 6);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(kpis), 2);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(kpis), 12);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(kpis), 12);
    gtk_flow_box_append(GTK_FLOW_BOX(kpis), make_kpi_card("view-list-symbolic", NULL, "WORKFLOWS",
                                                          &g_dash.k_workflows, NULL));
    gtk_flow_box_append(GTK_FLOW_BOX(kpis),
                        make_kpi_card("media-playback-start-symbolic", NULL, "EXECUTIONS",
                                      &g_dash.k_executions, NULL));
    gtk_flow_box_append(GTK_FLOW_BOX(kpis), make_kpi_card("system-run-symbolic", "fp-kpi-icon-warn",
                                                          "RUNNING", &g_dash.k_running, NULL));
    gtk_flow_box_append(GTK_FLOW_BOX(kpis), make_kpi_card("emblem-ok-symbolic", "fp-kpi-icon-ok",
                                                          "SUCCEEDED", &g_dash.k_succeeded, NULL));
    gtk_flow_box_append(GTK_FLOW_BOX(kpis),
                        make_kpi_card("dialog-error-symbolic", "fp-kpi-icon-err", "FAILED",
                                      &g_dash.k_failed, NULL));
    gtk_flow_box_append(GTK_FLOW_BOX(kpis),
                        make_kpi_card("network-server-symbolic", "fp-kpi-icon-ok", "ENGINE",
                                      &g_dash.k_engine, &g_dash.k_engine_sub));
    /* KPI cards are read-only: keep the whole flow box out of the keyboard focus chain
     * (can-focus = FALSE also covers its children). */
    gtk_widget_set_can_focus(kpis, FALSE);
    gtk_box_append(GTK_BOX(root), kpis);

    /* Content: recent executions (left) | distribution + recent workflows (right) */
    GtkWidget *cols = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_set_vexpand(cols, TRUE);

    GtkWidget *left;
    titled_card("Recent Executions", &left);
    gtk_widget_set_hexpand(left, TRUE);
    GtkWidget *rstack = gtk_stack_new();
    gtk_widget_set_vexpand(rstack, TRUE);
    GtkWidget *sc = gtk_scrolled_window_new();
    GtkWidget *lb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_NONE);
    g_dash.recent_list = GTK_LIST_BOX(lb);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), lb);
    gtk_stack_add_named(GTK_STACK(rstack), sc, "list");
    gtk_stack_add_named(GTK_STACK(rstack),
                        fp_gui_empty_state("media-playback-start-symbolic", "No executions yet",
                                           "Run a workflow or a command and its result will "
                                           "appear here."),
                        "empty");
    gtk_stack_set_visible_child_name(GTK_STACK(rstack), "empty");
    g_dash.recent_stack = GTK_STACK(rstack);
    gtk_box_append(GTK_BOX(left), rstack);
    gtk_box_append(GTK_BOX(cols), left);

    GtkWidget *rcol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_size_request(rcol, 340, -1);

    GtkWidget *dc;
    titled_card("Execution Status", &dc);
    GtkWidget *ov = gtk_overlay_new();
    GtkWidget *da = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(da), 150);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(da), 150);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(da), donut_draw, NULL, NULL);
    gtk_widget_set_halign(da, GTK_ALIGN_CENTER);
    g_dash.donut = da;
    gtk_overlay_set_child(GTK_OVERLAY(ov), da);
    GtkWidget *ctr = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_halign(ctr, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(ctr, GTK_ALIGN_CENTER);
    GtkWidget *tl = gtk_label_new("0");
    gtk_widget_add_css_class(tl, "fp-kpi-val");
    g_dash.donut_total = GTK_LABEL(tl);
    GtkWidget *tsub = gtk_label_new("executions");
    gtk_widget_add_css_class(tsub, "fp-muted");
    gtk_box_append(GTK_BOX(ctr), tl);
    gtk_box_append(GTK_BOX(ctr), tsub);
    gtk_overlay_add_overlay(GTK_OVERLAY(ov), ctr);
    gtk_box_append(GTK_BOX(dc), ov);
    gtk_box_append(GTK_BOX(dc), legend_row("Succeeded", "fp-dot-ok", &g_dash.lg_ok));
    gtk_box_append(GTK_BOX(dc), legend_row("Failed", "fp-dot-err", &g_dash.lg_fail));
    gtk_box_append(GTK_BOX(dc), legend_row("Other", "fp-dot-warn", &g_dash.lg_other));
    gtk_box_append(GTK_BOX(rcol), dc);

    GtkWidget *wc;
    titled_card("Recent Workflows", &wc);
    gtk_widget_set_vexpand(wc, TRUE);
    GtkWidget *wstack = gtk_stack_new();
    gtk_widget_set_vexpand(wstack, TRUE);
    GtkWidget *wsc = gtk_scrolled_window_new();
    GtkWidget *wlb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(wlb), GTK_SELECTION_NONE);
    g_dash.wf_list = GTK_LIST_BOX(wlb);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(wsc), wlb);
    gtk_stack_add_named(GTK_STACK(wstack), wsc, "list");
    gtk_stack_add_named(GTK_STACK(wstack),
                        fp_gui_empty_state("view-list-symbolic", "No workflows yet",
                                           "Create one with New Workflow."),
                        "empty");
    gtk_stack_set_visible_child_name(GTK_STACK(wstack), "empty");
    g_dash.wf_stack = GTK_STACK(wstack);
    gtk_box_append(GTK_BOX(wc), wstack);
    gtk_box_append(GTK_BOX(rcol), wc);
    gtk_box_append(GTK_BOX(cols), rcol);
    gtk_box_append(GTK_BOX(root), cols);

    return root;
}

/* =============================== Screen 2: Workflows =============================== */

typedef struct {
    fp_gui_app *app;
    GtkListBox *list;
    GtkEntry *search;
    JsonNode *cached;
} wf_view;

static wf_view g_wf;

static void on_run_wf_resp(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok) {
        fp_gui_toast(app, fp_json_str(d, "message", "Run failed"), true);
        return;
    }
    int64_t eid = fp_json_int(d, "execution_id", 0);
    char msg[96];
    snprintf(msg, sizeof msg, "Started workflow execution #%lld", (long long)eid);
    fp_gui_toast(app, msg, false);
    fp_gui_inspect_execution(app, eid, "executions");
}

static void on_wf_run_clicked(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t id = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "wf-id");
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "workflow_id", id);
    fp_gui_conn_call(g_wf.app->conn, "RUN_WORKFLOW", fp_json_object_node(p), on_run_wf_resp,
                     g_wf.app);
}

static void on_wf_edit_clicked(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t id = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "wf-id");
    fp_gui_open_workflow_in_designer(g_wf.app, id);
}

static void on_wf_action_done(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok) {
        fp_gui_toast(app, fp_json_str(d, "message", "Operation failed"), true);
        return;
    }
    fp_gui_toast(app, "Workflow list updated", false);
    if (app->refresh_workflows) {
        app->refresh_workflows(app);
    }
}

static void on_wf_dup_clicked(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t id = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "wf-id");
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "id", id);
    fp_gui_conn_call(g_wf.app->conn, "DUPLICATE_WORKFLOW", fp_json_object_node(p),
                     on_wf_action_done, g_wf.app);
}

typedef struct {
    fp_gui_app *app;
    int64_t id;
} del_ctx;

static void do_delete_wf(void *ud)
{
    del_ctx *dc = ud;
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "id", dc->id);
    fp_gui_conn_call(dc->app->conn, "DELETE_WORKFLOW", fp_json_object_node(p), on_wf_action_done,
                     dc->app);
    free(dc);
}

static void on_wf_del_clicked(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t id = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "wf-id");
    del_ctx *dc = calloc(1, sizeof *dc);
    dc->app = g_wf.app;
    dc->id = id;
    fp_gui_confirm(g_wf.app->win, "Delete Workflow",
                   "Delete this workflow definition? Past execution history will remain preserved.",
                   do_delete_wf, dc);
}

static void render_wf_list(void)
{
    clear_listbox(g_wf.list);
    if (!g_wf.cached) {
        return;
    }
    const char *q = gtk_editable_get_text(GTK_EDITABLE(g_wf.search));
    JsonArray *arr = json_object_get_array_member(json_node_get_object(g_wf.cached), "workflows");
    guint shown = 0;
    for (guint i = 0; arr && i < json_array_get_length(arr); i++) {
        JsonObject *w = json_array_get_object_element(arr, i);
        const char *name = fp_json_str(w, "name", "");
        const char *desc = fp_json_str(w, "description", "");
        if (q && *q && !g_strrstr(name, q) && !g_strrstr(desc, q)) {
            continue;
        }
        shown++;
        int64_t id = fp_json_int(w, "id", 0);
        int64_t tc = fp_json_int(w, "task_count", 0);
        char ts[32], sub[300];
        fp_gui_format_ts(fp_json_int(w, "updated_at_ms", 0), ts, sizeof ts);
        snprintf(sub, sizeof sub, "ID #%lld  •  %lld task(s)  •  Updated %s%s%s", (long long)id,
                 (long long)tc, ts, (desc && *desc) ? "  •  " : "", desc ? desc : "");

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(left, TRUE);
        GtkWidget *nl = gtk_label_new(name);
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        GtkWidget *sl = gtk_label_new(sub);
        gtk_widget_add_css_class(sl, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(sl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(sl), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(left), nl);
        gtk_box_append(GTK_BOX(left), sl);

        GtkWidget *b_run = fp_gui_button("media-playback-start-symbolic", "Run", "fp-btn-primary");
        GtkWidget *b_edit = fp_gui_button("document-edit-symbolic", "Edit in Designer", NULL);
        GtkWidget *b_dup = fp_gui_button("edit-copy-symbolic", "Duplicate", NULL);
        GtkWidget *b_del = fp_gui_button("user-trash-symbolic", "Delete", "fp-btn-danger");

        g_object_set_data(G_OBJECT(b_run), "wf-id", (gpointer)(intptr_t)id);
        g_object_set_data(G_OBJECT(b_edit), "wf-id", (gpointer)(intptr_t)id);
        g_object_set_data(G_OBJECT(b_dup), "wf-id", (gpointer)(intptr_t)id);
        g_object_set_data(G_OBJECT(b_del), "wf-id", (gpointer)(intptr_t)id);

        g_signal_connect(b_run, "clicked", G_CALLBACK(on_wf_run_clicked), NULL);
        g_signal_connect(b_edit, "clicked", G_CALLBACK(on_wf_edit_clicked), NULL);
        g_signal_connect(b_dup, "clicked", G_CALLBACK(on_wf_dup_clicked), NULL);
        g_signal_connect(b_del, "clicked", G_CALLBACK(on_wf_del_clicked), NULL);

        gtk_box_append(GTK_BOX(row), left);
        gtk_box_append(GTK_BOX(row), b_run);
        gtk_box_append(GTK_BOX(row), b_edit);
        gtk_box_append(GTK_BOX(row), b_dup);
        gtk_box_append(GTK_BOX(row), b_del);
        gtk_list_box_append(g_wf.list, row);
    }
    if (shown == 0) {
        GtkWidget *em = fp_gui_empty_state(
            "view-list-symbolic", "No workflows found",
            "Nothing matches the filter, or none exist yet. Create a workflow or load the demo "
            "pipeline.");
        gtk_list_box_append(g_wf.list, em);
    }
}

static void on_wf_list_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        return;
    }
    if (g_wf.cached) {
        json_node_unref(g_wf.cached);
    }
    g_wf.cached = fp_json_object_node(json_object_ref(d));
    render_wf_list();
}

static void refresh_workflows(fp_gui_app *app)
{
    fp_gui_conn_call(app->conn, "LIST_WORKFLOWS", NULL, on_wf_list_resp, NULL);
}

static void on_wf_search_changed(GtkEditable *e, gpointer ud)
{
    (void)e;
    (void)ud;
    render_wf_list();
}

static void on_seed_demo_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    /* Creates a clearly labeled demo workflow executing real POSIX utilities */
    fp_workflow *w = fp_workflow_new();
    w->name = fp_strdup("[Demo] Linux Build & Verify Pipeline");
    free(w->description);
    w->description =
        fp_strdup("Real OS processes demonstrating diamond DAG, concurrency & output capture");
    w->max_concurrency = 3;
    w->failure_policy = FP_POLICY_SKIP_DEPENDENTS;

    struct {
        const char *id, *name, *exe, *a1, *a2, *dep1, *dep2;
        double x, y;
        int prio, est;
    } defs[] = {
        {"env_check", "Check Kernel & Env", "/bin/uname", "-a", NULL, NULL, NULL, 30, 100, 10, 80},
        {"compile_core", "Compile Core Unit", "/bin/sh", "-c",
         "echo 'Compiling core...'; sleep 0.3; echo 'core.o ready'", "env_check", NULL, 240, 40, 8,
         300},
        {"compile_ui", "Compile UI Unit", "/bin/sh", "-c",
         "echo 'Compiling ui...'; sleep 0.4; echo 'ui.o ready'", "env_check", NULL, 240, 170, 5,
         400},
        {"integration_check", "Link & Verify", "/bin/sh", "-c",
         "echo 'Linking binaries...'; ls -la /tmp | head -n 5; echo 'ALL CHECKS PASSED'",
         "compile_core", "compile_ui", 460, 100, 10, 200},
    };
    for (size_t i = 0; i < 4; i++) {
        fp_task t;
        fp_task_init(&t);
        t.id = strdup(defs[i].id);
        t.name = strdup(defs[i].name);
        t.executable = strdup(defs[i].exe);
        if (defs[i].a1) {
            fp_task_add_arg(&t, defs[i].a1);
        }
        if (defs[i].a2) {
            fp_task_add_arg(&t, defs[i].a2);
        }
        if (defs[i].dep1) {
            fp_task_add_dep(&t, defs[i].dep1);
        }
        if (defs[i].dep2) {
            fp_task_add_dep(&t, defs[i].dep2);
        }
        t.x = defs[i].x;
        t.y = defs[i].y;
        t.priority = defs[i].prio;
        t.estimated_ms = defs[i].est;
        fp_workflow_add_task(w, &t);
        fp_task_clear(&t);
    }
    JsonObject *p = json_object_new();
    json_object_set_member(p, "workflow", fp_workflow_to_json(w));
    fp_workflow_free(w);
    fp_gui_conn_call(app->conn, "CREATE_WORKFLOW", fp_json_object_node(p), on_wf_action_done, app);
}

GtkWidget *fp_screen_workflows_new(fp_gui_app *app)
{
    g_wf.app = app;
    app->refresh_workflows = refresh_workflows;

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(root, 20);
    gtk_widget_set_margin_bottom(root, 18);
    gtk_widget_set_margin_start(root, 24);
    gtk_widget_set_margin_end(root, 24);

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *title = gtk_label_new("Workflows");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_widget_set_hexpand(title, TRUE);
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);

    GtkWidget *srch = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(srch), "Filter workflows…");
    fp_gui_a11y_name(srch, "Filter workflows");
    g_wf.search = GTK_ENTRY(srch);
    g_signal_connect(srch, "changed", G_CALLBACK(on_wf_search_changed), NULL);

    GtkWidget *b_demo = fp_gui_button("folder-download-symbolic", "Load Demo Pipeline", NULL);
    GtkWidget *b_new = fp_gui_button("list-add-symbolic", "Create Workflow", "fp-btn-primary");
    g_signal_connect(b_demo, "clicked", G_CALLBACK(on_seed_demo_clicked), app);
    g_signal_connect(b_new, "clicked", G_CALLBACK(on_dash_new_wf), app);

    gtk_box_append(GTK_BOX(top), title);
    gtk_box_append(GTK_BOX(top), srch);
    gtk_box_append(GTK_BOX(top), b_demo);
    gtk_box_append(GTK_BOX(top), b_new);
    gtk_box_append(GTK_BOX(root), top);

    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(sc, TRUE);
    GtkWidget *lb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(lb, "fp-list");
    g_wf.list = GTK_LIST_BOX(lb);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), lb);
    gtk_box_append(GTK_BOX(root), sc);

    return root;
}
