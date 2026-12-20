/* Screen 6 (Logs — separate stdout/stderr filtering, live event append, search & export),
 * Screen 7 (Execution History — persisted runs, task breakdown, resource samples),
 * Screen 8 (Settings — concurrency, timeouts, retries, output limits, theme & socket). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/process.h"
#include "flowpilot/protocol.h"
#include "flowpilot/util.h"
#include "gui.h"

static GtkWidget *labelled(const char *label, GtkWidget *w)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *l = gtk_label_new(label);
    gtk_widget_add_css_class(l, "fp-field-label");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_box_append(GTK_BOX(b), l);
    gtk_box_append(GTK_BOX(b), w);
    return b;
}

static GtkWidget *page_header(const char *title, const char *subtitle, GtkWidget **right_box)
{
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(col, TRUE);
    GtkWidget *t = gtk_label_new(title);
    gtk_widget_add_css_class(t, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(t), 0.0f);
    GtkWidget *s = gtk_label_new(subtitle);
    gtk_widget_add_css_class(s, "fp-page-sub");
    gtk_label_set_wrap(GTK_LABEL(s), TRUE);
    gtk_label_set_xalign(GTK_LABEL(s), 0.0f);
    gtk_box_append(GTK_BOX(col), t);
    gtk_box_append(GTK_BOX(col), s);
    gtk_box_append(GTK_BOX(top), col);
    GtkWidget *rb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_valign(rb, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(top), rb);
    *right_box = rb;
    return top;
}

static GtkWidget *page_root(void)
{
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 18);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_widget_set_margin_start(root, 20);
    gtk_widget_set_margin_end(root, 20);
    return root;
}

static GtkWidget *cell(const char *text, int width, const char *css)
{
    GtkWidget *l = gtk_label_new(text);
    if (width > 0) {
        gtk_widget_set_size_request(l, width, -1);
    } else {
        gtk_widget_set_hexpand(l, TRUE);
    }
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    if (css) {
        gtk_widget_add_css_class(l, css);
    }
    return l;
}

static void clear_list(GtkListBox *lb)
{
    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(GTK_WIDGET(lb))) != NULL) {
        gtk_list_box_remove(lb, ch);
    }
}

/* =============================== Screen 6: Logs =============================== */

typedef struct {
    fp_gui_app *app;
    GtkSpinButton *exec_spin;
    GtkEntry *task_filter;
    GtkDropDown *stream_dd;
    GtkEntry *search_entry;
    GtkTextBuffer *buf;
    GtkTextView *view;
    GtkLabel *meta;
    GtkWidget *empty;
    guint search_timer;
} log_view;

static log_view g_log_view;

static void append_formatted_log(int64_t ts_ms, const char *task_key, const char *stream,
                                 const char *line)
{
    char ts[32], head[160];
    fp_gui_format_ts(ts_ms, ts, sizeof ts);
    const char *s = stream ? stream : "stdout";
    const char *sev = strcmp(s, "stderr") == 0   ? "ERROR"
                      : strcmp(s, "system") == 0 ? "SYSTEM"
                                                 : "INFO ";
    const char *tag = strcmp(s, "stderr") == 0 ? "err" : strcmp(s, "system") == 0 ? "sys" : "out";
    snprintf(head, sizeof head, "%s  %-6s  %-16.16s  ", ts, sev, task_key ? task_key : "-");
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_log_view.buf, &end);
    gtk_text_buffer_insert_with_tags_by_name(g_log_view.buf, &end, head, -1, "dim", NULL);
    gtk_text_buffer_insert_with_tags_by_name(g_log_view.buf, &end, line ? line : "", -1, tag, NULL);
    gtk_text_buffer_insert(g_log_view.buf, &end, "\n", -1);
    gtk_widget_set_visible(g_log_view.empty, FALSE);
}

static void show_log_empty(const char *msg)
{
    gtk_text_buffer_set_text(g_log_view.buf, "", 0);
    gtk_label_set_text(GTK_LABEL(g_log_view.empty), msg);
    gtk_widget_set_visible(g_log_view.empty, TRUE);
}

static void on_logs_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    gtk_text_buffer_set_text(g_log_view.buf, "", 0);
    if (!ok) {
        gtk_label_set_text(g_log_view.meta, "No logs loaded.");
        show_log_empty("Logs could not be loaded for this execution.");
        return;
    }
    JsonArray *arr = json_object_get_array_member(d, "logs");
    guint n = arr ? json_array_get_length(arr) : 0;
    for (guint i = 0; i < n; i++) {
        JsonObject *o = json_array_get_object_element(arr, i);
        append_formatted_log(fp_json_int(o, "ts_ms", 0), fp_json_str(o, "task_key", ""),
                             fp_json_str(o, "stream", ""), fp_json_str(o, "line", ""));
    }
    if (n == 0) {
        show_log_empty("No log lines match the current filters.");
    } else {
        gtk_widget_set_visible(g_log_view.empty, FALSE);
    }
    char m[128];
    snprintf(m, sizeof m, "%u log line(s) displayed%s", n,
             fp_json_bool(d, "truncated", false) ? " (page limit reached)" : "");
    gtk_label_set_text(g_log_view.meta, m);
}

static void refresh_logs(fp_gui_app *app)
{
    if (app->active_exec_id > 0 &&
        gtk_spin_button_get_value_as_int(g_log_view.exec_spin) != (int)app->active_exec_id) {
        gtk_spin_button_set_value(g_log_view.exec_spin, (double)app->active_exec_id);
        return; /* value-changed callback triggers refresh_logs once */
    }
    int64_t eid = gtk_spin_button_get_value_as_int(g_log_view.exec_spin);
    if (eid <= 0) {
        show_log_empty("Select an execution number to inspect its stdout / stderr logs.");
        gtk_label_set_text(g_log_view.meta, "No execution selected.");
        return;
    }
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    const char *tk = gtk_editable_get_text(GTK_EDITABLE(g_log_view.task_filter));
    if (tk && *tk) {
        json_object_set_string_member(p, "task_key", tk);
    }
    guint sidx = gtk_drop_down_get_selected(g_log_view.stream_dd);
    if (sidx == 1) {
        json_object_set_string_member(p, "stream", "stdout");
    } else if (sidx == 2) {
        json_object_set_string_member(p, "stream", "stderr");
    } else if (sidx == 3) {
        json_object_set_string_member(p, "stream", "system");
    }
    const char *sr = gtk_editable_get_text(GTK_EDITABLE(g_log_view.search_entry));
    if (sr && *sr) {
        json_object_set_string_member(p, "search", sr);
    }
    json_object_set_int_member(p, "limit", 3000);
    fp_gui_conn_call(app->conn, "GET_TASK_LOGS", fp_json_object_node(p), on_logs_resp, NULL);
}

/* Called by main window when a live task_log event arrives */
void fp_logs_append_live_if_matching(int64_t eid, const char *tk, const char *stream, int64_t ts_ms,
                                     const char *line);
void fp_logs_append_live_if_matching(int64_t eid, const char *tk, const char *stream, int64_t ts_ms,
                                     const char *line)
{
    if (!g_log_view.buf || gtk_spin_button_get_value_as_int(g_log_view.exec_spin) != (int)eid) {
        return;
    }
    const char *ftk = gtk_editable_get_text(GTK_EDITABLE(g_log_view.task_filter));
    if (ftk && *ftk && (!tk || strcmp(ftk, tk) != 0)) {
        return;
    }
    guint sidx = gtk_drop_down_get_selected(g_log_view.stream_dd);
    if ((sidx == 1 && strcmp(stream, "stdout") != 0) ||
        (sidx == 2 && strcmp(stream, "stderr") != 0) ||
        (sidx == 3 && strcmp(stream, "system") != 0)) {
        return;
    }
    const char *sr = gtk_editable_get_text(GTK_EDITABLE(g_log_view.search_entry));
    if (sr && *sr && (!line || !strstr(line, sr))) {
        return;
    }
    append_formatted_log(ts_ms, tk, stream, line);
}

static void on_log_spin_changed(GtkSpinButton *s, gpointer ud)
{
    fp_gui_app *app = ud;
    app->active_exec_id = gtk_spin_button_get_value_as_int(s);
    refresh_logs(app);
}

static void on_log_filter_btn(GtkWidget *w, gpointer ud)
{
    (void)w;
    refresh_logs(ud);
}

static void on_log_dd_changed(GObject *o, GParamSpec *ps, gpointer ud)
{
    (void)o;
    (void)ps;
    refresh_logs(ud);
}

static gboolean on_search_debounced(gpointer ud)
{
    g_log_view.search_timer = 0;
    refresh_logs(ud);
    return G_SOURCE_REMOVE;
}

/* Search-as-you-type, debounced so the engine is not queried on every keystroke. */
static void on_log_search_changed(GtkEditable *e, gpointer ud)
{
    (void)e;
    if (g_log_view.search_timer) {
        g_source_remove(g_log_view.search_timer);
    }
    g_log_view.search_timer = g_timeout_add(300, on_search_debounced, ud);
}

void fp_logs_script_show(fp_gui_app *app, int exec_id, const char *query)
{
    gtk_editable_set_text(GTK_EDITABLE(g_log_view.search_entry), query ? query : "");
    gtk_spin_button_set_value(g_log_view.exec_spin, exec_id);
    refresh_logs(app);
}

static void on_export_logs_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    int eid = gtk_spin_button_get_value_as_int(g_log_view.exec_spin);
    char path[256];
    snprintf(path, sizeof path, "/tmp/flowpilot-execution-%d.log", eid);
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_log_view.buf, &s, &e);
    gchar *txt = gtk_text_buffer_get_text(g_log_view.buf, &s, &e, FALSE);
    if (!txt || !*txt) {
        g_free(txt);
        fp_gui_toast(app, "Nothing to export: the log view is empty", true);
        return;
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        g_free(txt);
        fp_gui_toast(app, "Failed to write log export file", true);
        return;
    }
    fputs(txt, f);
    fclose(f);
    g_free(txt);
    char msg[320];
    snprintf(msg, sizeof msg, "Exported logs to %s", path);
    fp_gui_toast(app, msg, false);
}

static void on_log_clear_filters(GtkButton *b, gpointer ud)
{
    (void)b;
    gtk_editable_set_text(GTK_EDITABLE(g_log_view.task_filter), "");
    gtk_editable_set_text(GTK_EDITABLE(g_log_view.search_entry), "");
    gtk_drop_down_set_selected(g_log_view.stream_dd, 0);
    refresh_logs(ud);
}

GtkWidget *fp_screen_logs_new(fp_gui_app *app)
{
    memset(&g_log_view, 0, sizeof g_log_view);
    g_log_view.app = app;
    app->refresh_logs = refresh_logs;

    GtkWidget *root = page_root();
    GtkWidget *rb;
    gtk_box_append(
        GTK_BOX(root),
        page_header("Logs", "Captured stdout, stderr and engine messages per execution", &rb));
    GtkWidget *b_ex = fp_gui_button("document-save-symbolic", "Export Log", NULL);
    g_signal_connect(b_ex, "clicked", G_CALLBACK(on_export_logs_clicked), app);
    gtk_box_append(GTK_BOX(rb), b_ex);

    /* filter bar */
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(bar, "fp-card-flat");
    gtk_widget_add_css_class(bar, "fp-tile");
    g_log_view.exec_spin = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 1000000, 1));
    g_log_view.task_filter = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_log_view.task_filter, "All tasks");
    static const char *const streams[] = {"All streams", "INFO · stdout", "ERROR · stderr",
                                          "SYSTEM · engine", NULL};
    g_log_view.stream_dd = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(streams));
    g_log_view.search_entry = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_log_view.search_entry, "Search log text…");
    gtk_entry_set_icon_from_icon_name(g_log_view.search_entry, GTK_ENTRY_ICON_PRIMARY,
                                      "edit-find-symbolic");
    gtk_widget_set_hexpand(GTK_WIDGET(g_log_view.search_entry), TRUE);
    GtkWidget *b_q = fp_gui_button("view-refresh-symbolic", "Filter", NULL);
    GtkWidget *b_cf = fp_gui_button("edit-clear-symbolic", "Reset", "fp-btn-ghost");
    g_signal_connect(g_log_view.exec_spin, "value-changed", G_CALLBACK(on_log_spin_changed), app);
    g_signal_connect(g_log_view.stream_dd, "notify::selected", G_CALLBACK(on_log_dd_changed), app);
    g_signal_connect(g_log_view.search_entry, "changed", G_CALLBACK(on_log_search_changed), app);
    g_signal_connect(g_log_view.task_filter, "activate", G_CALLBACK(on_log_filter_btn), app);
    g_signal_connect(b_q, "clicked", G_CALLBACK(on_log_filter_btn), app);
    g_signal_connect(b_cf, "clicked", G_CALLBACK(on_log_clear_filters), app);
    gtk_box_append(GTK_BOX(bar), labelled("Execution #", GTK_WIDGET(g_log_view.exec_spin)));
    gtk_box_append(GTK_BOX(bar), labelled("Task", GTK_WIDGET(g_log_view.task_filter)));
    gtk_box_append(GTK_BOX(bar), labelled("Stream", GTK_WIDGET(g_log_view.stream_dd)));
    gtk_box_append(GTK_BOX(bar), labelled("Search", GTK_WIDGET(g_log_view.search_entry)));
    GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_valign(bb, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(bb), b_q);
    gtk_box_append(GTK_BOX(bb), b_cf);
    gtk_box_append(GTK_BOX(bar), bb);
    gtk_box_append(GTK_BOX(root), bar);

    /* log panel */
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(panel, "fp-card");
    gtk_widget_set_vexpand(panel, TRUE);
    g_log_view.meta = GTK_LABEL(gtk_label_new("No execution selected."));
    gtk_widget_add_css_class(GTK_WIDGET(g_log_view.meta), "fp-muted");
    gtk_label_set_xalign(g_log_view.meta, 0.0f);
    gtk_box_append(GTK_BOX(panel), GTK_WIDGET(g_log_view.meta));

    GtkWidget *tv = gtk_text_view_new();
    fp_gui_a11y_name(tv, "Log lines");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_widget_add_css_class(tv, "fp-log-view");
    g_log_view.view = GTK_TEXT_VIEW(tv);
    g_log_view.buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_create_tag(g_log_view.buf, "dim", "foreground", "#7F8FAE", NULL);
    gtk_text_buffer_create_tag(g_log_view.buf, "out", "foreground", "#DCE5F5", NULL);
    gtk_text_buffer_create_tag(g_log_view.buf, "err", "foreground", "#FBBF24", NULL);
    gtk_text_buffer_create_tag(g_log_view.buf, "sys", "foreground", "#7DB2FF", NULL);
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), tv);
    gtk_widget_set_vexpand(sc, TRUE);
    GtkWidget *ov = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(ov), sc);
    g_log_view.empty = gtk_label_new("Select an execution number to inspect its logs.");
    gtk_widget_add_css_class(g_log_view.empty, "fp-muted");
    gtk_widget_set_halign(g_log_view.empty, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(g_log_view.empty, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(g_log_view.empty, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(ov), g_log_view.empty);
    gtk_widget_set_vexpand(ov, TRUE);
    gtk_box_append(GTK_BOX(panel), ov);
    gtk_box_append(GTK_BOX(root), panel);
    return root;
}

/* =============================== Screen 7: History =============================== */

#define HIST_PAGE 12u

typedef struct {
    int64_t id;
    char *wf;
    char *status;
    int64_t started_ms;
    int64_t dur_ms;
} hrow;

typedef struct {
    fp_gui_app *app;
    GPtrArray *rows; /* hrow*, all loaded executions (most recent 500) */
    GPtrArray *view; /* hrow*, filtered + sorted subset (borrowed) */
    guint page;
    GtkEntry *search;
    GtkDropDown *status_dd;
    GtkDropDown *sort_dd;
    GtkListBox *list;
    GtkStack *stack;
    GtkLabel *count;
    GtkLabel *page_lbl;
    GtkWidget *prev_btn, *next_btn;
    GtkTextBuffer *detail_buf;
    GtkLabel *detail_title;
    GtkWidget *detail_badge;
} hist_view;

static hist_view g_hist;
static guint g_hist_sort;

static void hrow_free(gpointer p)
{
    hrow *r = p;
    g_free(r->wf);
    g_free(r->status);
    g_free(r);
}

static int hrow_cmp(gconstpointer a, gconstpointer b)
{
    const hrow *x = *(hrow *const *)a, *y = *(hrow *const *)b;
    switch (g_hist_sort) {
    case 1:
        return (x->started_ms > y->started_ms) - (x->started_ms < y->started_ms);
    case 2:
        return (y->dur_ms > x->dur_ms) - (y->dur_ms < x->dur_ms);
    case 3:
        return (x->dur_ms > y->dur_ms) - (x->dur_ms < y->dur_ms);
    case 4:
        return g_ascii_strcasecmp(x->wf, y->wf);
    default:
        return (y->started_ms > x->started_ms) - (y->started_ms < x->started_ms);
    }
}

static void on_hist_samples_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        return;
    }
    JsonArray *sm = json_object_get_array_member(d, "samples");
    guint n = sm ? json_array_get_length(sm) : 0;
    double max_cpu = 0.0;
    int64_t peak_rss = 0;
    for (guint i = 0; i < n; i++) {
        JsonObject *s = json_array_get_object_element(sm, i);
        double c = json_object_has_member(s, "cpu_percent")
                       ? json_object_get_double_member(s, "cpu_percent")
                       : 0.0;
        int64_t r = fp_json_int(s, "rss_kb", 0);
        if (c > max_cpu) {
            max_cpu = c;
        }
        if (r > peak_rss) {
            peak_rss = r;
        }
    }
    char line[200];
    if (n == 0) {
        snprintf(line, sizeof line, "\nResource telemetry\n  no /proc samples were recorded\n");
    } else {
        snprintf(line, sizeof line,
                 "\nResource telemetry\n  %u /proc sample(s)  ·  peak CPU %.1f %%  ·  peak RSS "
                 "%.1f MiB\n",
                 n, max_cpu, (double)peak_rss / 1024.0);
    }
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_hist.detail_buf, &end);
    gtk_text_buffer_insert(g_hist.detail_buf, &end, line, -1);
}

static void on_hist_detail_resp(void *ud, bool ok, JsonObject *d)
{
    int64_t eid = (int64_t)(intptr_t)ud;
    if (!ok) {
        return;
    }
    fp_buf b;
    fp_buf_init(&b);
    JsonObject *eo = json_object_get_object_member(d, "execution");
    char st_ts[32], en_ts[32], hdr[512], title[96];
    fp_gui_format_ts(fp_json_int(eo, "started_at_ms", 0), st_ts, sizeof st_ts);
    fp_gui_format_ts(fp_json_int(eo, "ended_at_ms", 0), en_ts, sizeof en_ts);
    snprintf(title, sizeof title, "Execution #%lld", (long long)eid);
    gtk_label_set_text(g_hist.detail_title, title);
    fp_gui_update_state_badge(g_hist.detail_badge, fp_json_str(eo, "status", "UNKNOWN"));
    snprintf(hdr, sizeof hdr,
             "Workflow      %s\nDuration      %lld ms\nStarted       %s\nEnded         %s\n"
             "Policy        %s\nConcurrency   %lld\n\nTasks\n",
             fp_json_str(eo, "workflow_name", ""), (long long)fp_json_int(eo, "duration_ms", 0),
             st_ts, en_ts, fp_json_str(eo, "failure_policy", ""),
             (long long)fp_json_int(eo, "max_concurrency", 1));
    fp_buf_append(&b, hdr, strlen(hdr));

    JsonArray *tasks = json_object_get_array_member(d, "tasks");
    for (guint i = 0; tasks && i < json_array_get_length(tasks); i++) {
        JsonObject *t = json_array_get_object_element(tasks, i);
        char row[320], ex[32] = "", sg[32] = "";
        if (fp_json_has_int(t, "exit_code")) {
            snprintf(ex, sizeof ex, " exit=%lld", (long long)fp_json_int(t, "exit_code", 0));
        }
        if (fp_json_has_int(t, "term_signal")) {
            snprintf(sg, sizeof sg, " sig=%lld", (long long)fp_json_int(t, "term_signal", 0));
        }
        snprintf(row, sizeof row, "  • %-16s %-10s attempts=%lld%s%s %s\n",
                 fp_json_str(t, "task_key", ""), fp_json_str(t, "state", ""),
                 (long long)fp_json_int(t, "attempts", 0), ex, sg, fp_json_str(t, "error", ""));
        fp_buf_append(&b, row, strlen(row));
    }
    fp_buf_append(&b, "", 1);
    gtk_text_buffer_set_text(g_hist.detail_buf, b.data ? b.data : "", -1);
    fp_buf_free(&b);

    JsonObject *sp = json_object_new();
    json_object_set_int_member(sp, "execution_id", eid);
    fp_gui_conn_call(g_hist.app->conn, "GET_EXECUTION_SAMPLES", fp_json_object_node(sp),
                     on_hist_samples_resp, NULL);
}

static void on_hist_select_btn(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t eid = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "exec-id");
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    fp_gui_conn_call(g_hist.app->conn, "GET_EXECUTION_STATUS", fp_json_object_node(p),
                     on_hist_detail_resp, (void *)(intptr_t)eid);
}

static void on_hist_logs_btn(GtkButton *b, gpointer ud)
{
    (void)ud;
    int64_t eid = (int64_t)(intptr_t)g_object_get_data(G_OBJECT(b), "exec-id");
    fp_gui_inspect_execution(g_hist.app, eid, "logs");
}

static void hist_render(void)
{
    static const char *const status_vals[] = {NULL, "SUCCEEDED", "FAILED", "CANCELLED", "RUNNING"};
    guint si = gtk_drop_down_get_selected(g_hist.status_dd);
    const char *want = si < 5 ? status_vals[si] : NULL;
    char *q = g_utf8_strdown(gtk_editable_get_text(GTK_EDITABLE(g_hist.search)), -1);
    g_strstrip(q);

    g_ptr_array_set_size(g_hist.view, 0);
    for (guint i = 0; i < g_hist.rows->len; i++) {
        hrow *r = g_ptr_array_index(g_hist.rows, i);
        if (want && strcmp(r->status, want) != 0) {
            continue;
        }
        if (*q) {
            char *w = g_utf8_strdown(r->wf, -1);
            char idb[32];
            snprintf(idb, sizeof idb, "#%lld", (long long)r->id);
            bool hit = strstr(w, q) != NULL || strstr(idb, q) != NULL;
            g_free(w);
            if (!hit) {
                continue;
            }
        }
        g_ptr_array_add(g_hist.view, r);
    }
    g_free(q);
    g_hist_sort = gtk_drop_down_get_selected(g_hist.sort_dd);
    g_ptr_array_sort(g_hist.view, hrow_cmp);

    guint total = g_hist.view->len;
    guint pages = total ? (total + HIST_PAGE - 1) / HIST_PAGE : 1;
    if (g_hist.page >= pages) {
        g_hist.page = pages - 1;
    }
    clear_list(g_hist.list);
    guint from = g_hist.page * HIST_PAGE;
    for (guint i = from; i < total && i < from + HIST_PAGE; i++) {
        hrow *r = g_ptr_array_index(g_hist.view, i);
        char ts[32], b[48], idb[24];
        fp_gui_format_ts(r->started_ms, ts, sizeof ts);
        snprintf(idb, sizeof idb, "#%lld", (long long)r->id);
        snprintf(b, sizeof b, "%lld ms", (long long)r->dur_ms);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_append(GTK_BOX(row), cell(idb, 56, "fp-mono"));
        gtk_box_append(GTK_BOX(row), cell(r->wf, 0, NULL));
        gtk_box_append(GTK_BOX(row), cell(ts, 140, "fp-mono"));
        gtk_box_append(GTK_BOX(row), cell(b, 80, "fp-mono"));
        GtkWidget *bdg = fp_gui_make_badge(r->status, NULL);
        fp_gui_update_state_badge(bdg, r->status);
        GtkWidget *bw = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(bw, 104, -1);
        gtk_widget_set_valign(bw, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(bw), bdg);
        gtk_box_append(GTK_BOX(row), bw);
        GtkWidget *b_det = fp_gui_button("view-reveal-symbolic", "Details", "fp-btn-ghost");
        GtkWidget *b_lg = fp_gui_button("text-x-generic-symbolic", "Logs", "fp-btn-ghost");
        g_object_set_data(G_OBJECT(b_det), "exec-id", (gpointer)(intptr_t)r->id);
        g_object_set_data(G_OBJECT(b_lg), "exec-id", (gpointer)(intptr_t)r->id);
        g_signal_connect(b_det, "clicked", G_CALLBACK(on_hist_select_btn), NULL);
        g_signal_connect(b_lg, "clicked", G_CALLBACK(on_hist_logs_btn), NULL);
        GtkWidget *acts = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_size_request(acts, 170, -1);
        gtk_box_append(GTK_BOX(acts), b_det);
        gtk_box_append(GTK_BOX(acts), b_lg);
        gtk_box_append(GTK_BOX(row), acts);
        gtk_list_box_append(g_hist.list, row);
    }

    char cb[96], pb[48];
    snprintf(cb, sizeof cb, "%u of %u loaded execution(s) match", total, g_hist.rows->len);
    gtk_label_set_text(g_hist.count, cb);
    snprintf(pb, sizeof pb, "Page %u of %u", g_hist.page + 1, pages);
    gtk_label_set_text(g_hist.page_lbl, pb);
    gtk_widget_set_sensitive(g_hist.prev_btn, g_hist.page > 0);
    gtk_widget_set_sensitive(g_hist.next_btn, g_hist.page + 1 < pages);
    gtk_stack_set_visible_child_name(g_hist.stack, total ? "list" : "empty");
}

static void on_hist_filter_changed(GObject *o, GParamSpec *ps, gpointer ud)
{
    (void)o;
    (void)ps;
    (void)ud;
    g_hist.page = 0;
    hist_render();
}

static void on_hist_search_changed(GtkEditable *e, gpointer ud)
{
    (void)e;
    (void)ud;
    g_hist.page = 0;
    hist_render();
}

static void on_hist_prev(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    if (g_hist.page > 0) {
        g_hist.page--;
        hist_render();
    }
}

static void on_hist_next(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    g_hist.page++;
    hist_render();
}

static void on_history_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        return;
    }
    g_ptr_array_set_size(g_hist.rows, 0);
    JsonArray *arr = json_object_get_array_member(d, "executions");
    for (guint i = 0; arr && i < json_array_get_length(arr); i++) {
        JsonObject *e = json_array_get_object_element(arr, i);
        hrow *r = g_new0(hrow, 1);
        r->id = fp_json_int(e, "id", 0);
        r->wf = g_strdup(fp_json_str(e, "workflow_name", ""));
        r->status = g_strdup(fp_json_str(e, "status", ""));
        r->started_ms = fp_json_int(e, "started_at_ms", 0);
        r->dur_ms = fp_json_int(e, "duration_ms", 0);
        g_ptr_array_add(g_hist.rows, r);
    }
    hist_render();
}

static void refresh_history(fp_gui_app *app)
{
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "limit", 500);
    fp_gui_conn_call(app->conn, "GET_EXECUTION_HISTORY", fp_json_object_node(p), on_history_resp,
                     NULL);
}

/* Narrow windows (about 1024 px): stack the details panel below the table instead of beside it,
 * so nothing is pushed off the right edge. Switches back when the window is wide again. */
static gboolean hist_layout_tick(GtkWidget *w, GdkFrameClock *clock, gpointer ud)
{
    (void)clock;
    (void)ud;
    int ww = gtk_widget_get_width(w);
    int hh = gtk_widget_get_height(w);
    GtkOrientation o = gtk_orientable_get_orientation(GTK_ORIENTABLE(w));
    if (ww <= 0 || hh <= 0) {
        return G_SOURCE_CONTINUE;
    }
    if (o == GTK_ORIENTATION_HORIZONTAL && ww < 1150) {
        gtk_orientable_set_orientation(GTK_ORIENTABLE(w), GTK_ORIENTATION_VERTICAL);
        gtk_paned_set_position(GTK_PANED(w), hh * 55 / 100);
        gtk_paned_set_shrink_end_child(GTK_PANED(w), TRUE);
    } else if (o == GTK_ORIENTATION_VERTICAL && ww > 1190) {
        gtk_orientable_set_orientation(GTK_ORIENTABLE(w), GTK_ORIENTATION_HORIZONTAL);
        gtk_paned_set_position(GTK_PANED(w), 900);
        gtk_paned_set_shrink_end_child(GTK_PANED(w), FALSE);
    }
    return G_SOURCE_CONTINUE;
}

GtkWidget *fp_screen_history_new(fp_gui_app *app)
{
    memset(&g_hist, 0, sizeof g_hist);
    g_hist.app = app;
    g_hist.rows = g_ptr_array_new_with_free_func(hrow_free);
    g_hist.view = g_ptr_array_new();
    app->refresh_history = refresh_history;

    GtkWidget *root = page_root();
    GtkWidget *rb;
    gtk_box_append(
        GTK_BOX(root),
        page_header("Execution History", "Every persisted workflow and command execution", &rb));
    GtkWidget *b_ref = fp_gui_button("view-refresh-symbolic", "Refresh History", NULL);
    g_signal_connect_swapped(b_ref, "clicked", G_CALLBACK(refresh_history), app);
    gtk_box_append(GTK_BOX(rb), b_ref);

    /* toolbar: search / status filter / sort */
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(bar, "fp-card-flat");
    gtk_widget_add_css_class(bar, "fp-tile");
    g_hist.search = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_hist.search, "Workflow name or #id…");
    gtk_entry_set_icon_from_icon_name(g_hist.search, GTK_ENTRY_ICON_PRIMARY, "edit-find-symbolic");
    gtk_widget_set_hexpand(GTK_WIDGET(g_hist.search), TRUE);
    static const char *const sts[] = {"All statuses", "Succeeded", "Failed",
                                      "Cancelled",    "Running",   NULL};
    static const char *const sorts[] = {"Newest first",      "Oldest first",
                                        "Longest duration",  "Shortest duration",
                                        "Workflow name A–Z", NULL};
    g_hist.status_dd = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(sts));
    g_hist.sort_dd = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(sorts));
    g_signal_connect(g_hist.search, "changed", G_CALLBACK(on_hist_search_changed), NULL);
    g_signal_connect(g_hist.status_dd, "notify::selected", G_CALLBACK(on_hist_filter_changed),
                     NULL);
    g_signal_connect(g_hist.sort_dd, "notify::selected", G_CALLBACK(on_hist_filter_changed), NULL);
    gtk_box_append(GTK_BOX(bar), labelled("Search", GTK_WIDGET(g_hist.search)));
    gtk_box_append(GTK_BOX(bar), labelled("Status", GTK_WIDGET(g_hist.status_dd)));
    gtk_box_append(GTK_BOX(bar), labelled("Sort by", GTK_WIDGET(g_hist.sort_dd)));
    gtk_box_append(GTK_BOX(root), bar);

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(paned, TRUE);

    /* left: table + pager */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(left, "fp-card");
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(head, "fp-table-head");
    gtk_box_append(GTK_BOX(head), cell("ID", 56, "fp-field-label"));
    gtk_box_append(GTK_BOX(head), cell("WORKFLOW", 0, "fp-field-label"));
    gtk_box_append(GTK_BOX(head), cell("STARTED", 140, "fp-field-label"));
    gtk_box_append(GTK_BOX(head), cell("DURATION", 80, "fp-field-label"));
    gtk_box_append(GTK_BOX(head), cell("STATUS", 104, "fp-field-label"));
    gtk_box_append(GTK_BOX(head), cell("ACTIONS", 170, "fp-field-label"));
    gtk_box_append(GTK_BOX(left), head);

    GtkWidget *lb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(lb, "fp-list");
    g_hist.list = GTK_LIST_BOX(lb);
    GtkWidget *sc1 = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc1), lb);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc1), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    GtkWidget *stk = gtk_stack_new();
    gtk_widget_set_vexpand(stk, TRUE);
    gtk_stack_add_named(GTK_STACK(stk), sc1, "list");
    gtk_stack_add_named(GTK_STACK(stk),
                        fp_gui_empty_state("document-open-recent-symbolic", "No executions found",
                                           "Nothing matches the filters, or no workflow or "
                                           "command has been run yet."),
                        "empty");
    gtk_stack_set_visible_child_name(GTK_STACK(stk), "empty");
    g_hist.stack = GTK_STACK(stk);
    gtk_box_append(GTK_BOX(left), stk);

    GtkWidget *pager = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(pager, 8);
    g_hist.count = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(g_hist.count), "fp-muted");
    gtk_widget_set_hexpand(GTK_WIDGET(g_hist.count), TRUE);
    gtk_label_set_xalign(g_hist.count, 0.0f);
    g_hist.page_lbl = GTK_LABEL(gtk_label_new("Page 1 of 1"));
    g_hist.prev_btn = fp_gui_button("go-previous-symbolic", "Prev", "fp-btn-ghost");
    g_hist.next_btn = fp_gui_button("go-next-symbolic", "Next", "fp-btn-ghost");
    gtk_widget_set_sensitive(g_hist.prev_btn, FALSE);
    gtk_widget_set_sensitive(g_hist.next_btn, FALSE);
    g_signal_connect(g_hist.prev_btn, "clicked", G_CALLBACK(on_hist_prev), NULL);
    g_signal_connect(g_hist.next_btn, "clicked", G_CALLBACK(on_hist_next), NULL);
    gtk_box_append(GTK_BOX(pager), GTK_WIDGET(g_hist.count));
    gtk_box_append(GTK_BOX(pager), g_hist.prev_btn);
    gtk_box_append(GTK_BOX(pager), GTK_WIDGET(g_hist.page_lbl));
    gtk_box_append(GTK_BOX(pager), g_hist.next_btn);
    gtk_box_append(GTK_BOX(left), pager);

    gtk_paned_set_start_child(GTK_PANED(paned), left);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_resize_start_child(GTK_PANED(paned), TRUE);

    /* right: details */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(right, "fp-card");
    gtk_widget_set_size_request(right, 290, -1);
    GtkWidget *dh = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_hist.detail_title = GTK_LABEL(gtk_label_new("Execution details"));
    gtk_widget_add_css_class(GTK_WIDGET(g_hist.detail_title), "fp-section-title");
    gtk_widget_set_hexpand(GTK_WIDGET(g_hist.detail_title), TRUE);
    gtk_label_set_xalign(g_hist.detail_title, 0.0f);
    g_hist.detail_badge = fp_gui_make_badge("IDLE", "fp-badge-idle");
    gtk_box_append(GTK_BOX(dh), GTK_WIDGET(g_hist.detail_title));
    gtk_box_append(GTK_BOX(dh), g_hist.detail_badge);
    gtk_box_append(GTK_BOX(right), dh);
    GtkWidget *tv = gtk_text_view_new();
    fp_gui_a11y_name(tv, "Execution details");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_widget_add_css_class(tv, "fp-log-view");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    g_hist.detail_buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(g_hist.detail_buf,
                             "Press ‘Details’ on an execution to see its tasks, results and "
                             "resource telemetry.\n",
                             -1);
    GtkWidget *sc2 = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(sc2, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc2), tv);
    gtk_box_append(GTK_BOX(right), sc2);
    gtk_paned_set_end_child(GTK_PANED(paned), right);
    gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_resize_end_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 900);
    gtk_widget_add_tick_callback(paned, hist_layout_tick, NULL, NULL);

    gtk_box_append(GTK_BOX(root), paned);
    return root;
}

/* =============================== Screen 8: Settings =============================== */

typedef struct {
    fp_gui_app *app;
    GtkSpinButton *max_conc;
    GtkSpinButton *dflt_timeout;
    GtkSpinButton *dflt_retries;
    GtkSpinButton *out_limit;
    GtkSpinButton *kill_grace;
    GtkSpinButton *retention;
    GtkDropDown *theme_dd;
    GtkEntry *sock_entry;
    GtkLabel *state;
    GtkWidget *save_btn;
    bool loading;
} set_view;

static set_view g_set;

static void set_state(const char *msg, const char *css)
{
    gtk_label_set_text(g_set.state, msg);
    gtk_widget_remove_css_class(GTK_WIDGET(g_set.state), "fp-status-err");
    gtk_widget_remove_css_class(GTK_WIDGET(g_set.state), "fp-muted");
    gtk_widget_add_css_class(GTK_WIDGET(g_set.state), css);
}

static void on_settings_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok || !json_object_has_member(d, "settings")) {
        set_state("Could not load settings from the engine.", "fp-status-err");
        return;
    }
    g_set.loading = true;
    JsonObject *s = json_object_get_object_member(d, "settings");
    gtk_spin_button_set_value(g_set.max_conc,
                              atof(fp_json_str(s, "max_concurrent_processes", "4")));
    gtk_spin_button_set_value(g_set.dflt_timeout, atof(fp_json_str(s, "default_timeout_ms", "0")));
    gtk_spin_button_set_value(g_set.dflt_retries, atof(fp_json_str(s, "default_retries", "0")));
    gtk_spin_button_set_value(g_set.out_limit,
                              atof(fp_json_str(s, "output_limit_bytes", "1048576")));
    gtk_spin_button_set_value(g_set.kill_grace, atof(fp_json_str(s, "kill_grace_ms", "3000")));
    gtk_spin_button_set_value(g_set.retention, atof(fp_json_str(s, "retention_days", "0")));
    const char *th = fp_json_str(s, "theme", "dark");
    gtk_drop_down_set_selected(g_set.theme_dd, strcmp(th, "light") == 0 ? 1 : 0);
    g_set.loading = false;
    fp_gui_apply_theme(g_set.app, th);
    set_state("Loaded from the engine — no unsaved changes.", "fp-muted");
}

static void refresh_settings(fp_gui_app *app)
{
    gtk_editable_set_text(GTK_EDITABLE(g_set.sock_entry), fp_gui_conn_path(app->conn));
    fp_gui_conn_call(app->conn, "GET_SETTINGS", NULL, on_settings_resp, NULL);
}

static void on_save_settings_resp(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    gtk_widget_set_sensitive(g_set.save_btn, TRUE);
    if (!ok) {
        set_state(fp_json_str(d, "message", "The engine rejected the settings."), "fp-status-err");
        fp_gui_toast(app, fp_json_str(d, "message", "Failed to save settings"), true);
        return;
    }
    /* "saved" is only announced now that the engine has confirmed and persisted the values */
    on_settings_resp(NULL, true, d);
    set_state("Saved — confirmed and persisted by the engine.", "fp-muted");
    fp_gui_toast(app, "Settings persisted to Engine SQLite database", false);
}

void fp_settings_script_set_concurrency(int n)
{
    gtk_spin_button_set_value(g_set.max_conc, n);
}

static void on_setting_edited(GObject *o, GParamSpec *ps, gpointer ud)
{
    (void)o;
    (void)ps;
    (void)ud;
    if (!g_set.loading) {
        set_state("Unsaved changes — press Save Settings to apply them.", "fp-muted");
    }
}

static void on_save_settings_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    if (!fp_gui_conn_is_connected(app->conn)) {
        set_state("Engine is not connected — nothing was saved.", "fp-status-err");
        fp_gui_toast(app, "Engine is not connected", true);
        return;
    }
    JsonObject *kv = json_object_new();
    json_object_set_int_member(kv, "max_concurrent_processes",
                               gtk_spin_button_get_value_as_int(g_set.max_conc));
    json_object_set_int_member(kv, "default_timeout_ms",
                               gtk_spin_button_get_value_as_int(g_set.dflt_timeout));
    json_object_set_int_member(kv, "default_retries",
                               gtk_spin_button_get_value_as_int(g_set.dflt_retries));
    json_object_set_int_member(kv, "output_limit_bytes",
                               gtk_spin_button_get_value_as_int(g_set.out_limit));
    json_object_set_int_member(kv, "kill_grace_ms",
                               gtk_spin_button_get_value_as_int(g_set.kill_grace));
    json_object_set_int_member(kv, "retention_days",
                               gtk_spin_button_get_value_as_int(g_set.retention));
    json_object_set_string_member(
        kv, "theme", gtk_drop_down_get_selected(g_set.theme_dd) == 1 ? "light" : "dark");

    JsonObject *p = json_object_new();
    json_object_set_object_member(p, "settings", kv);
    gtk_widget_set_sensitive(g_set.save_btn, FALSE);
    set_state("Saving…", "fp-muted");
    fp_gui_conn_call(app->conn, "SET_SETTINGS", fp_json_object_node(p), on_save_settings_resp, app);
}

static void on_discard_settings_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    refresh_settings(ud);
}

static void on_reconnect_socket_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    const char *np = gtk_editable_get_text(GTK_EDITABLE(g_set.sock_entry));
    fp_gui_conn_disconnect(app->conn);
    fp_gui_conn_set_path(app->conn, np);
    char err[128] = "";
    if (fp_gui_conn_try_connect(app->conn, err, sizeof err)) {
        fp_gui_toast(app, "Connected to Engine socket", false);
        refresh_settings(app);
    } else {
        fp_gui_toast(app, err, true);
    }
}

/* One labelled setting: title + explanation on the left, control on the right. */
static GtkWidget *setting_row(const char *label, const char *help, GtkWidget *w)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(col, TRUE);
    GtkWidget *l = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    GtkWidget *h = gtk_label_new(help);
    gtk_widget_add_css_class(h, "fp-muted");
    gtk_label_set_xalign(GTK_LABEL(h), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(h), TRUE);
    gtk_box_append(GTK_BOX(col), l);
    gtk_box_append(GTK_BOX(col), h);
    gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(w, 190, -1);
    gtk_box_append(GTK_BOX(row), col);
    gtk_box_append(GTK_BOX(row), w);
    return row;
}

static GtkWidget *settings_group(const char *title, const char *icon)
{
    GtkWidget *g = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(g, "fp-card");
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(h), fp_gui_icon(icon, 18));
    GtkWidget *t = gtk_label_new(title);
    gtk_widget_add_css_class(t, "fp-section-title");
    gtk_box_append(GTK_BOX(h), t);
    gtk_box_append(GTK_BOX(g), h);
    return g;
}

static void watch_spin(GtkSpinButton *s)
{
    g_signal_connect(s, "notify::value", G_CALLBACK(on_setting_edited), NULL);
}

GtkWidget *fp_screen_settings_new(fp_gui_app *app)
{
    memset(&g_set, 0, sizeof g_set);
    g_set.app = app;
    app->refresh_settings = refresh_settings;

    GtkWidget *root = page_root();
    GtkWidget *rb;
    gtk_box_append(GTK_BOX(root), page_header("Settings",
                                              "Engine behaviour, defaults and appearance. "
                                              "Values are stored by the engine in its database.",
                                              &rb));
    GtkWidget *b_dis = fp_gui_button("edit-undo-symbolic", "Discard Changes", NULL);
    g_set.save_btn = fp_gui_button("document-save-symbolic", "Save Settings", "fp-btn-primary");
    g_signal_connect(b_dis, "clicked", G_CALLBACK(on_discard_settings_clicked), app);
    g_signal_connect(g_set.save_btn, "clicked", G_CALLBACK(on_save_settings_clicked), app);
    gtk_box_append(GTK_BOX(rb), b_dis);
    gtk_box_append(GTK_BOX(rb), g_set.save_btn);

    g_set.state = GTK_LABEL(gtk_label_new("Loading settings from the engine…"));
    gtk_widget_add_css_class(GTK_WIDGET(g_set.state), "fp-muted");
    gtk_label_set_xalign(g_set.state, 0.0f);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(g_set.state));

    g_set.max_conc = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(1, 64, 1));
    g_set.dflt_timeout = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 3600000, 500));
    g_set.dflt_retries = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 10, 1));
    g_set.out_limit = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(4096, 67108864, 65536));
    g_set.kill_grace = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(50, 60000, 250));
    g_set.retention = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 3650, 1));
    static const char *const themes[] = {"Dark", "Light", NULL};
    g_set.theme_dd = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(themes));
    watch_spin(g_set.max_conc);
    watch_spin(g_set.dflt_timeout);
    watch_spin(g_set.dflt_retries);
    watch_spin(g_set.out_limit);
    watch_spin(g_set.kill_grace);
    watch_spin(g_set.retention);
    g_signal_connect(g_set.theme_dd, "notify::selected", G_CALLBACK(on_setting_edited), NULL);

    GtkWidget *scroll_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);

    GtkWidget *g1 = settings_group("Execution engine", "system-run-symbolic");
    gtk_box_append(GTK_BOX(g1),
                   setting_row("Maximum concurrent processes",
                               "Global cap on child processes running at once, across all "
                               "executions.",
                               GTK_WIDGET(g_set.max_conc)));
    gtk_box_append(GTK_BOX(g1),
                   setting_row("Kill grace period (ms)",
                               "How long a cancelled task gets after SIGTERM before SIGKILL.",
                               GTK_WIDGET(g_set.kill_grace)));
    gtk_box_append(GTK_BOX(scroll_box), g1);

    GtkWidget *g2 = settings_group("Task defaults", "preferences-system-symbolic");
    gtk_box_append(GTK_BOX(g2), setting_row("Default task timeout (ms)",
                                            "Applied to tasks without their own timeout. "
                                            "0 disables the timeout.",
                                            GTK_WIDGET(g_set.dflt_timeout)));
    gtk_box_append(GTK_BOX(g2), setting_row("Default retry count",
                                            "Retries for tasks that do not set their own value "
                                            "(0 – 10).",
                                            GTK_WIDGET(g_set.dflt_retries)));
    gtk_box_append(GTK_BOX(scroll_box), g2);

    GtkWidget *g3 = settings_group("Logging and retention", "folder-symbolic");
    gtk_box_append(GTK_BOX(g3), setting_row("Output storage limit per task (bytes)",
                                            "Captured stdout/stderr beyond this is truncated.",
                                            GTK_WIDGET(g_set.out_limit)));
    gtk_box_append(GTK_BOX(g3), setting_row("History retention (days)",
                                            "Older executions are removed when the engine "
                                            "starts. 0 keeps everything.",
                                            GTK_WIDGET(g_set.retention)));
    gtk_box_append(GTK_BOX(scroll_box), g3);

    GtkWidget *g4 = settings_group("Appearance", "display-brightness-symbolic");
    gtk_box_append(GTK_BOX(g4), setting_row("Interface theme",
                                            "Dark or light. Applied once the engine has saved "
                                            "it, and also available from the header toggle.",
                                            GTK_WIDGET(g_set.theme_dd)));
    gtk_box_append(GTK_BOX(scroll_box), g4);

    GtkWidget *g5 = settings_group("Engine connection", "network-server-symbolic");
    g_set.sock_entry = GTK_ENTRY(gtk_entry_new());
    fp_gui_a11y_name(GTK_WIDGET(g_set.sock_entry), "Engine socket path");
    GtkWidget *b_rc = fp_gui_button("view-refresh-symbolic", "Connect / Switch Socket", NULL);
    g_signal_connect(b_rc, "clicked", G_CALLBACK(on_reconnect_socket_clicked), app);
    GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_hexpand(GTK_WIDGET(g_set.sock_entry), TRUE);
    gtk_box_append(GTK_BOX(srow), GTK_WIDGET(g_set.sock_entry));
    gtk_box_append(GTK_BOX(srow), b_rc);
    gtk_box_append(GTK_BOX(g5), labelled("Engine Unix socket path", srow));
    gtk_box_append(GTK_BOX(scroll_box), g5);

    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), scroll_box);
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_box_append(GTK_BOX(root), sc);
    return root;
}
