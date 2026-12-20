#ifndef FP_GUI_H
#define FP_GUI_H

#include <gtk/gtk.h>
#include <json-glib/json-glib.h>
#include <stdbool.h>
#include <stdint.h>

#include "flowpilot/model.h"
#include "flowpilot/protocol.h"

/* Async non-blocking IPC connection integrated into the GLib main loop. */
typedef struct fp_gui_conn fp_gui_conn;
typedef void (*fp_gui_resp_cb)(void *user_data, bool ok, JsonObject *data_or_err);
typedef void (*fp_gui_event_cb)(void *user_data, const char *event_name, JsonObject *payload);
typedef void (*fp_gui_state_cb)(void *user_data, bool connected, const char *detail);

fp_gui_conn *fp_gui_conn_new(const char *socket_path, fp_gui_event_cb on_event,
                             fp_gui_state_cb on_state, void *user_data);
void fp_gui_conn_free(fp_gui_conn *c);
bool fp_gui_conn_is_connected(const fp_gui_conn *c);
const char *fp_gui_conn_path(const fp_gui_conn *c);
void fp_gui_conn_set_path(fp_gui_conn *c, const char *socket_path);
bool fp_gui_conn_try_connect(fp_gui_conn *c, char *err, size_t errsz);
void fp_gui_conn_disconnect(fp_gui_conn *c);
void fp_gui_conn_call(fp_gui_conn *c, const char *type, JsonNode *payload /* consumed */,
                      fp_gui_resp_cb cb, void *user_data);

/* Shared application state across all 10 screens. */
typedef struct fp_gui_app {
    GtkApplication *gtk_app;
    GtkWindow *win;
    GtkCssProvider *css;
    GtkStack *stack;
    GtkLabel *conn_badge;
    GtkLabel *status_bar;
    GtkWidget *reconnect_banner;
    GtkLabel *banner_label;

    fp_gui_conn *conn;
    char engine_bin[512];
    int64_t active_exec_id;   /* currently inspected execution in Executions / Logs */
    int64_t designer_wf_id;   /* 0 = new unsaved workflow */
    fp_workflow *designer_wf; /* in-memory workflow edited in Workflow Designer */
    int selected_task_idx;    /* -1 = none */
    int connect_from_idx;     /* -1 = not connecting dependency edge */

    /* screen refresh hooks */
    void (*refresh_dashboard)(struct fp_gui_app *);
    void (*refresh_workflows)(struct fp_gui_app *);
    void (*refresh_designer)(struct fp_gui_app *);
    void (*refresh_executions)(struct fp_gui_app *);
    void (*refresh_monitor)(struct fp_gui_app *);
    void (*refresh_logs)(struct fp_gui_app *);
    void (*refresh_history)(struct fp_gui_app *);
    void (*refresh_settings)(struct fp_gui_app *);
    void (*refresh_about)(struct fp_gui_app *);
    void (*on_live_event)(struct fp_gui_app *, const char *ev, JsonObject *payload);
} fp_gui_app;

/* Styling & theme ("dark", "light", "system") */
void fp_gui_apply_theme(fp_gui_app *app, const char *mode);
void fp_gui_toast(fp_gui_app *app, const char *msg, bool is_error);
GtkWidget *fp_gui_make_badge(const char *text, const char *css_class);
/* Design-system components (gui_style.c) */
bool fp_gui_is_light(void);
GtkWidget *fp_gui_icon(const char *icon_name, int px);
/* Embedded FlowPilot logo (gui_logo.c): full=true -> logo with wordmark, else the mark only. */
GtkWidget *fp_gui_logo_picture(bool full, int width, int height);
/* Accessibility (gui_a11y.c): explicit accessible name, and a pass that names every entry, spin
 * button and drop-down below `root` from its caption label / placeholder / tooltip. */
void fp_gui_a11y_name(GtkWidget *w, const char *name);
void fp_gui_a11y_label_fields(GtkWidget *root);
GtkWidget *fp_gui_button(const char *icon_name, const char *label, const char *css_class);
const char *fp_gui_button_label(GtkWidget *button); /* label of text or icon+text buttons */
GtkWidget *fp_gui_card_new(void);
GtkWidget *fp_gui_wrap_row(void); /* wraps onto several lines when narrow */
GtkWidget *fp_gui_tile_row(void); /* equal-width tiles that wrap */
GtkWidget *fp_gui_empty_state(const char *icon_name, const char *title, const char *hint);
void fp_gui_update_state_badge(GtkWidget *label, const char *state);
void fp_gui_format_ts(int64_t wall_ms, char *buf, size_t sz);
void fp_gui_confirm(GtkWindow *parent, const char *title, const char *body, void (*on_yes)(void *),
                    void *ud);

/* Screen constructors (each registers its refresh hook on `app` and returns root widget) */
GtkWidget *fp_screen_dashboard_new(fp_gui_app *app);
GtkWidget *fp_screen_workflows_new(fp_gui_app *app);
GtkWidget *fp_screen_designer_new(fp_gui_app *app);
GtkWidget *fp_screen_command_new(fp_gui_app *app);
/* Feeds engine events (task_log / execution_finished) to the Command Runner screen. */
void fp_command_handle_event(const char *ev, JsonObject *payload);
/* Screenshot/demo support (FLOWPILOT_GUI_SCREENSHOT_DIR): fills the command box and runs it. */
void fp_command_prefill_and_run(const char *cmdline);
GtkWidget *fp_screen_executions_new(fp_gui_app *app);
GtkWidget *fp_screen_monitor_new(fp_gui_app *app);
GtkWidget *fp_screen_logs_new(fp_gui_app *app);
GtkWidget *fp_screen_history_new(fp_gui_app *app);
GtkWidget *fp_screen_settings_new(fp_gui_app *app);
GtkWidget *fp_screen_about_new(fp_gui_app *app);

/* Cross-screen navigation helpers */
void fp_gui_open_workflow_in_designer(fp_gui_app *app, int64_t wf_id);
void fp_gui_new_workflow_in_designer(fp_gui_app *app);
void fp_gui_show_screen(fp_gui_app *app, const char *screen_name);
/* verification-mode hooks (used only by FLOWPILOT_GUI_SCREENSHOT_DIR scripted sessions) */
void fp_designer_script_connect(int from_idx, int to_idx);
void fp_designer_script_show_tab(int page);
void fp_designer_script_select(int idx);
void fp_designer_script_key(unsigned keyval, bool shift);
/* Live run overlay: feeds engine events (task_state / task_log / task_metrics /
 * execution_*) to the Workflow Designer for the workflow it has open. */
void fp_designer_handle_event(const char *ev, JsonObject *payload);
void fp_designer_print_probe(GtkWidget *window); /* window-relative node centres (stdout) */
void fp_logs_script_show(fp_gui_app *app, int exec_id, const char *query);
void fp_settings_script_set_concurrency(int n);
void fp_gui_inspect_execution(fp_gui_app *app, int64_t exec_id, const char *screen_name);

#endif
