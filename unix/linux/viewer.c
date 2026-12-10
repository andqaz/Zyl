// Главное окно GTK 3. Диалоги принадлежат главному окну, а архивный процесс
// опрашивается главным циклом GLib и не блокирует перерисовку.
#include "../../shared/formats.h"
#include "../editor.h"
#include "../queue.h"
#include "../task.h"
#include <errno.h>
#include <gio/gdesktopappinfo.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <json-glib/json-glib.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../update_session.h"

static GtkWidget *window, *bar, *cancel, *password, *progress, *status, *extract, *verify, *openButton,
    *newButton, *addButton, *removeButton, *viewButton, *propertiesButton, *settingsButton;
static GtkListStore *model;
static GtkWidget *commandRow, *navigationRow, *homeTools;
static JsonParser *translations;
static char *currentFolder;
static JsonArray *allRows;
static char *home, *core, *archive, *pending, *operation, *lastTarget, *lastMember;
static gboolean closing, cancelled;
static ZylTask job;
static struct stat archiveStamp;
static ZylCopy *copies, *editing;

static void launch_copy(void) {
    g_autofree char *uri = g_filename_to_uri(editing->path, NULL, NULL);
    GError *err = NULL;
    if (!gtk_show_uri_on_window(GTK_WINDOW(window), uri, GDK_CURRENT_TIME, &err)) {
        g_warning("%s", err->message);
        g_error_free(err);
    }
}

static const char *tr(const char *key) {
    JsonObject *words = json_node_get_object(json_parser_get_root(translations));
    return json_object_has_member(words, key) ? json_object_get_string_member(words, key) : key;
}

static void message(const char *detail) {
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                               GTK_BUTTONS_CLOSE, "%s", detail);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

static void start(const char *, const char *, const char *);
static char *choose(GtkFileChooserAction, const char *, const char *, gboolean);
static void start_member(const char *, const char *, const char *, const char *);
static void extract_selection(void);
#include "password.inc"
#include "draft.inc"
#include "batch.inc"
#include "extraction.inc"
static gboolean silentUpdate;
#include "drop.inc"
#include "export.inc"
#include "navigation.inc"
#include "quick.inc"
#include "settings.inc"
#include "shell.inc"
#include "update.inc"

static gboolean tick(gpointer unused) {
    gboolean catalog = !strcmp(operation, "catalog");
    int done = zyl_poll(&job, !catalog);
    if (compact) {
        if (job.percent < 0)
            gtk_progress_bar_pulse(GTK_PROGRESS_BAR(quickBar));
        else {
            char text[96];
            zyl_progress_text(&job, text, sizeof(text));
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(quickBar), job.percent / 100.);
            gtk_label_set_text(GTK_LABEL(quickValue),text);
        }
    }
    if (job.conflict[0])
        ask_conflict();
    if (job.percent >= 0) {
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), job.percent / 100.);
        char label[96];
        zyl_progress_text(&job, label, sizeof(label));
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(progress), label);
    } else
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(progress));
    if (!done)
        return G_SOURCE_CONTINUE;
    gboolean ok = job.status == 0;
    if (ok && catalog && !cancelled) {
        char *json = zyl_text(job.output, G_MAXSIZE - 1);
        ok = populate(json);
        free(json);
        if (ok) {
            g_free(archive);
            archive = g_strdup(pending);
            gtk_widget_hide(welcomePanel);
            gtk_widget_hide(homeTools);
            gtk_widget_show(commandRow);
            gtk_widget_show(batchbar);
            gtk_widget_show(navigationRow);
            gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(list), TRUE);
            gtk_widget_queue_draw(dropOverlay);
            stat(archive, &archiveStamp);
            g_autofree char *name = g_path_get_basename(archive);
            gtk_header_bar_set_subtitle(GTK_HEADER_BAR(bar), name);
            gtk_window_set_title(GTK_WINDOW(window), name);
        }
    }
    gboolean checked = !strcmp(operation, "update-info"),
             downloaded = !strcmp(operation, "update-download");
    char *releaseInfo = ok && checked ? zyl_text(job.output, 512) : NULL;
    char *details = ok ? NULL : zyl_text(job.errors, 65536);
    zyl_dispose(&job);
    if (ok || cancelled)
        zyl_clear(&selectionPlan);
    gtk_widget_set_sensitive(openButton, TRUE);
    gtk_widget_set_sensitive(newButton, TRUE);
    gtk_widget_set_sensitive(verify, archive != NULL);
    gtk_widget_set_sensitive(password, TRUE);
    gtk_widget_set_sensitive(extract, archive != NULL);
    gtk_widget_hide(progress);
    gtk_widget_hide(cancel);
    if (ok && !cancelled && !strcmp(operation, "save-entry") && editing) {
        zyl_record_copy(editing);
        launch_copy();
    }
    gtk_label_set_text(GTK_LABEL(status), ok && !cancelled ? tr("Done") : "");
    if (ok && catalog)
        selection_status(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), NULL);
    if (!strcmp(operation, "batch")) {
        if (ok) {
            for (ZylCopy *c = copies; c; c = c->next)
                for (size_t i = 0; i < queue.count; i++)
                    if (!strcmp(c->path, queue.edits[i].target))
                        zyl_record_copy(c);
            zyl_clear(&queue);
            if (closeAfterSave)
                closing = TRUE;
            else
                start("catalog", archive, NULL);
        }
        closeAfterSave = FALSE;
    }
    if (cancelled || !ok)
        g_queue_clear_full(&shellArchives, g_free);
    else if (!strcmp(operation, "extract") && !closing)
        next_archive();
    zyl_clear(&packFiles);
    sync_queue();
    if (closing || (compact && !job.pid && (ok || cancelled)))
        gtk_widget_destroy(window);
    else if (ok && !cancelled && (checked || downloaded))
        show_update(releaseInfo, downloaded);
    else if (!ok && !cancelled && !(checked && silentUpdate)) {
        g_autofree char *errText = g_ascii_strdown(details ? details : "", -1);
        if (strstr(errText, "password") || strstr(errText, "encrypted") || strstr(errText, "checksum")) {
            GtkWidget *d =
                gtk_dialog_new_with_buttons(tr("PasswordHint"), GTK_WINDOW(window), GTK_DIALOG_MODAL,
                                            tr("Cancel"), GTK_RESPONSE_CANCEL, "OK", GTK_RESPONSE_OK, NULL);
            GtkWidget *field = password_field();
            gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))), field);
            gtk_entry_set_activates_default(GTK_ENTRY(field), TRUE);
            gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
            gtk_widget_show(field);
            if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
                gtk_entry_set_text(GTK_ENTRY(password), gtk_entry_get_text(GTK_ENTRY(field)));
                g_autofree char *m = g_strdup(operation), *src = g_strdup(pending),
                                *dest = g_strdup(lastTarget), *member = g_strdup(lastMember);
                start_member(m, src, dest, member);
            }
            gtk_widget_destroy(d);
        } else
            message(details && *details ? details : tr("Error"));
    }
    free(releaseInfo);
    free(details);
    return G_SOURCE_REMOVE;
}

static void start_member(const char *mode, const char *source, const char *target, const char *member) {
    if (job.pid)
        return;
    int err = zyl_start(&job, core, mode, source, target, member, gtk_entry_get_text(GTK_ENTRY(password)));
    if (err) {
        message(g_strerror(err));
        return;
    }
    g_free(lastTarget);
    lastTarget = g_strdup(target);
    g_free(lastMember);
    lastMember = g_strdup(member);
    g_free(pending);
    pending = g_strdup(source);
    g_free(operation);
    operation = g_strdup(mode);
    cancelled = FALSE;
    gtk_label_set_text(GTK_LABEL(status), tr("Busy"));
    gtk_widget_set_sensitive(openButton, FALSE);
    gtk_widget_set_sensitive(newButton, FALSE);
    gtk_widget_set_sensitive(extract, FALSE);
    gtk_widget_set_sensitive(verify, FALSE);
    gtk_widget_set_sensitive(password, FALSE);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(progress), "");
    gtk_widget_show(progress);
    gtk_widget_show(cancel);
    sync_queue();
    g_timeout_add(75, tick, NULL);
}

static void start(const char *mode, const char *source, const char *target) {
    start_member(mode, source, target, NULL);
}

static char *choose(GtkFileChooserAction action, const char *title, const char *suggested,
                    gboolean archives) {
    GtkFileChooserNative *native =
        gtk_file_chooser_native_new(title, GTK_WINDOW(window), action, NULL, NULL);
    GtkFileChooser *panel = GTK_FILE_CHOOSER(native);
    if (suggested)
        gtk_file_chooser_set_current_name(panel, suggested);
    if (archives) {
        GtkFileFilter *filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "Zyl");
        for (size_t i = 0; i < ZYL_FORMAT_COUNT; i++) {
            GString *pattern = g_string_new("*.");
            for (const char *c = zylFormats[i].ext; *c; c++) {
                if (g_ascii_isalpha(*c)) g_string_append_printf(pattern, "[%c%c]", *c, g_ascii_toupper(*c));
                else g_string_append_c(pattern, *c);
            }
            gtk_file_filter_add_pattern(filter, pattern->str);
            g_string_free(pattern, TRUE);
        }
        gtk_file_chooser_add_filter(panel, filter);
    }
    char *path = gtk_native_dialog_run(GTK_NATIVE_DIALOG(native)) == GTK_RESPONSE_ACCEPT
                     ? gtk_file_chooser_get_filename(panel)
                     : NULL;
    g_object_unref(native);
    return path;
}

static void open_archive(GtkWidget *button, gpointer unused) {
    g_autofree char *path = choose(GTK_FILE_CHOOSER_ACTION_OPEN, tr("Open"), NULL, TRUE);
    if (path)
        start("catalog", path, NULL);
}

static void create(GtkWidget *item, gpointer folder) {
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    if (draft_sources(paths)) {
        g_autofree char *parent = g_path_get_dirname(paths->pdata[0]),
                        *name = g_path_get_basename(paths->len == 1 ? paths->pdata[0] : parent);
        GtkWidget *dialog = gtk_dialog_new_with_buttons(tr("Format"), GTK_WINDOW(window), GTK_DIALOG_MODAL,
            tr("Cancel"), GTK_RESPONSE_CANCEL, tr("Create"), GTK_RESPONSE_ACCEPT, NULL);
        GtkWidget *combo = gtk_combo_box_text_new();
        gboolean single = paths->len == 1 && g_file_test(paths->pdata[0], G_FILE_TEST_IS_REGULAR);
        for (size_t i = 0; i < ZYL_FORMAT_COUNT; i++) {
            const ZylFormat *type = &zylFormats[i];
            if (!strcmp(type->role,"alias") || !strcmp(type->role,"view") ||
                (!single && !strcmp(type->role,"single"))) continue;
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), type->ext, type->ext);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), g_getenv("ZYL_FORMAT"));
        GtkWidget *grid=gtk_grid_new(), *level=gtk_combo_box_text_new(), *secret=password_field();
        gtk_container_set_border_width(GTK_CONTAINER(grid),12);
        gtk_grid_set_row_spacing(GTK_GRID(grid),8);
        gtk_grid_set_column_spacing(GTK_GRID(grid),12);
        const char *levels[]={"1","5","9"};
        for (int i=0;i<3;i++) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(level),levels[i],levels[i]);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(level),g_getenv("ZYL_LEVEL"));
        GtkWidget *icon=gtk_image_new();
        gtk_grid_attach(GTK_GRID(grid),icon,0,0,1,1);
        gtk_grid_attach(GTK_GRID(grid),gtk_label_new(tr("SaveArchiveHint")),1,0,1,1);
        GtkWidget *fields[]={combo,level,secret,icon};
        g_signal_connect(combo,"changed",G_CALLBACK(draft_format_changed),fields);
        draft_format_changed(GTK_COMBO_BOX(combo),fields);
        const char *labels[]={"Format","Level","OptionalPassword"};
        for (int i=0;i<3;i++) {
            GtkWidget *label=gtk_label_new(tr(labels[i]));
            gtk_widget_set_halign(label,GTK_ALIGN_START);
            gtk_grid_attach(GTK_GRID(grid),label,0,i+1,1,1);
            gtk_grid_attach(GTK_GRID(grid),fields[i],1,i+1,1,1);
        }
        gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),grid);
        gtk_widget_show_all(dialog);
        if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
            const char *ext = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));
            g_autofree char *suggested = g_strconcat(name, ".", ext, NULL);
            g_autofree char *target = choose(GTK_FILE_CHOOSER_ACTION_SAVE, tr("Create"), suggested, FALSE);
            if (target) {
                g_autofree char *oldLevel=g_strdup(g_getenv("ZYL_LEVEL"));
                g_autofree char *oldPass=g_strdup(gtk_entry_get_text(GTK_ENTRY(password)));
                g_setenv("ZYL_LEVEL",gtk_combo_box_get_active_id(GTK_COMBO_BOX(level)),TRUE);
                gtk_entry_set_text(GTK_ENTRY(password),gtk_entry_get_text(GTK_ENTRY(secret)));
                show_quick("pack",target);
                pack_paths((char **)paths->pdata, paths->len, target);
                gtk_entry_set_text(GTK_ENTRY(password),oldPass);
                g_setenv("ZYL_LEVEL",oldLevel,TRUE);
            }
        }
        gtk_widget_destroy(dialog);
    }
    g_ptr_array_free(paths, TRUE);
}

static void unpack(GtkWidget *button, gpointer unused) {
    if (!archive)
        return;
    g_autofree char *folder = choose(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, tr("Extract"), NULL, FALSE);
    if (!folder)
        return;
    g_autofree char *name = g_path_get_basename(archive);
    char *dot = strrchr(name, '.');
    if (dot && dot != name)
        *dot = 0;
    g_autofree char *target = g_build_filename(folder, name, NULL);
    start("extract", archive, target);
}

static void test_archive(GtkWidget *button, gpointer unused) {
    if (archive)
        start("test", archive, NULL);
}

static void save_entry(GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column, gpointer unused) {
    if (job.pid || !archive)
        return;
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(model), &iter, path))
        return;
    g_autofree char *member = NULL, *size = NULL;
    gtk_tree_model_get(GTK_TREE_MODEL(model), &iter, 1, &member, 2, &size, -1);
    if (!size) {
        open_folder(member);
        return;
    }
    editing = zyl_working_copy(&copies, archive, member);
    if (!editing) {
        message(g_strerror(errno));
        return;
    }
    if (!access(editing->path, F_OK)) {
        launch_copy();
        return;
    }
    start_member("save-entry", archive, editing->path, member);
}

static void stop(GtkWidget *button, gpointer unused) {
    cancelled = TRUE;
    zyl_cancel(&job);
}

static gboolean close_window(GtkWidget *widget, GdkEvent *event, gpointer unused) {
    if (installing)
        return TRUE;
    if (!job.pid && archive) {
        for (ZylCopy *c = copies; c; c = c->next) {
            if (!strcmp(c->archive, archive) && zyl_copy_changed(c)) {
                int err = zyl_enqueue(&queue, "replace", c->member, c->path);
                if (err && err != EEXIST) {
                    message(g_strerror(err));
                    return TRUE;
                }
            }
        }
    }
    if (queue.count) {
        if (job.pid) {
            stop(NULL, NULL);
            return TRUE;
        }
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                              GTK_BUTTONS_NONE, "%s", tr("SaveOnClose"));
        gtk_dialog_add_buttons(GTK_DIALOG(d), tr("Cancel"), GTK_RESPONSE_CANCEL, tr("DiscardEdits"),
                               GTK_RESPONSE_NO, tr("ToolSave"), GTK_RESPONSE_YES, NULL);
        int answer = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (answer == GTK_RESPONSE_YES) {
            closeAfterSave = TRUE;
            save_queue(NULL, NULL);
            return TRUE;
        }
        if (answer != GTK_RESPONSE_NO)
            return TRUE;
        zyl_clear(&queue);
    }
    if (!job.pid)
        return FALSE;
    closing = TRUE;
    stop(NULL, NULL);
    return TRUE;
}

static GtkWidget *action(const char *icon, const char *key, GCallback callback) {
    GtkWidget *button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(button, tr(key));
    atk_object_set_name(gtk_widget_get_accessible(button), tr(key));
    g_signal_connect(button, "clicked", callback, NULL);
    return button;
}

static gboolean shortcuts(GtkWidget *w, GdkEventKey *e, gpointer unused) {
    if (job.pid)
        return FALSE;
    if (e->keyval == GDK_KEY_F1) {
        utility(NULL, "HelpGuide");
        return TRUE;
    }
    if ((e->state & GDK_CONTROL_MASK) && e->keyval == GDK_KEY_f) {
        gtk_widget_grab_focus(searchField);
        return TRUE;
    }
    if ((e->state & GDK_CONTROL_MASK) && e->keyval == GDK_KEY_s) {
        save_queue(NULL, NULL);
        return TRUE;
    }
    if (gtk_window_get_focus(GTK_WINDOW(window)) != list || !archive)
        return FALSE;
    if (e->keyval == GDK_KEY_F2) {
        edit_action(NULL, "rename");
        return TRUE;
    }
    if (e->keyval == GDK_KEY_Delete) {
        edit_action(NULL, "delete");
        return TRUE;
    }
    if (e->keyval == GDK_KEY_BackSpace) {
        go_up(NULL, NULL);
        return TRUE;
    }
    return FALSE;
}

#include "toolbar.inc"
#include "welcome.inc"

static void activate(GtkApplication *app, gpointer unused) {
    if (window) {
        gtk_window_present(GTK_WINDOW(window));
        return;
    }
    window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(window), 1020, 520);
    g_autofree char *icon = g_build_filename(home, "Zyl.png", NULL);
    if (gtk_icon_theme_has_icon(gtk_icon_theme_get_default(), "zyl")) {
        gtk_window_set_default_icon_name("zyl");
    } else {
        gtk_window_set_icon_from_file(GTK_WINDOW(window), icon, NULL);
    }
    bar = gtk_header_bar_new();
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(bar), TRUE);
    gtk_header_bar_set_title(GTK_HEADER_BAR(bar), "Zyl");
    gtk_window_set_titlebar(GTK_WINDOW(window), bar);
    openButton = action("document-open-symbolic", "Open", G_CALLBACK(open_archive));

    utility_menu();
    homeTools = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    const char *utilityKeys[] = {"Settings", "HelpGuide", "About"};
    const char *utilityIcons[] = {"preferences-system-symbolic", "help-browser-symbolic", "help-about-symbolic"};
    for (guint i = 0; i < G_N_ELEMENTS(utilityKeys); i++) {
        GtkWidget *b = command_button(utilityIcons[i], G_CALLBACK(utility), (gpointer)utilityKeys[i]);
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        gtk_widget_set_tooltip_text(b, tr(utilityKeys[i]));
        atk_object_set_name(gtk_widget_get_accessible(b), tr(utilityKeys[i]));
        gtk_box_pack_start(GTK_BOX(homeTools), b, FALSE, FALSE, 0);
    }
    theme();
    newButton = action("list-add-symbolic", "Create", G_CALLBACK(create));

    verify = action("emblem-ok-symbolic", "TestArchive", G_CALLBACK(test_archive));
    gtk_widget_set_sensitive(verify, FALSE);

    extract = action("go-down-symbolic", "Extract", G_CALLBACK(unpack));
    gtk_button_set_label(GTK_BUTTON(extract), tr("Extract"));
    gtk_widget_set_sensitive(extract, FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    pages = gtk_stack_new();
    quickPage = make_quick();
    gtk_stack_add_named(GTK_STACK(pages), box, "viewer");
    gtk_stack_add_named(GTK_STACK(pages), quickPage, "progress");
    gtk_stack_set_hhomogeneous(GTK_STACK(pages), FALSE);
    gtk_stack_set_vhomogeneous(GTK_STACK(pages), FALSE);
    gtk_container_add(GTK_CONTAINER(window), pages);
    model = gtk_list_store_new(6, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                               G_TYPE_INT64);
    list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(model));
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), GTK_SELECTION_MULTIPLE);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), "changed",
                     G_CALLBACK(selection_status), NULL);
    commandRow = archive_toolbar();
    gtk_box_pack_start(GTK_BOX(box), commandRow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), batch_bar(), FALSE, FALSE, 0);
    navigationRow = navigation();
    gtk_box_pack_start(GTK_BOX(box), navigationRow, FALSE, FALSE, 0);
    GtkTreeViewColumn *names = gtk_tree_view_column_new();
    gtk_tree_view_column_set_title(names, tr("Name"));
    gtk_tree_view_column_set_expand(names, TRUE);
    GtkCellRenderer *image = gtk_cell_renderer_pixbuf_new(), *name = gtk_cell_renderer_text_new();
    gtk_tree_view_column_pack_start(names, image, FALSE);
    gtk_tree_view_column_add_attribute(names, image, "icon-name", 0);
    gtk_tree_view_column_pack_start(names, name, TRUE);
    gtk_tree_view_column_add_attribute(names, name, "text", 3);
    gtk_tree_view_append_column(GTK_TREE_VIEW(list), names);
    gtk_tree_view_column_set_sort_column_id(names, 3);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(list), -1, tr("EntryType"),
                                                gtk_cell_renderer_text_new(), "text", 4, NULL);
    gtk_tree_view_column_set_sort_column_id(gtk_tree_view_get_column(GTK_TREE_VIEW(list), 1), 4);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(list), -1, tr("Size"),
                                                gtk_cell_renderer_text_new(), "text", 2, NULL);
    gtk_tree_view_column_set_sort_column_id(gtk_tree_view_get_column(GTK_TREE_VIEW(list), 2), 5);
    for (int col=3;col<=5;col++) gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(model),col,archive_sort,GINT_TO_POINTER(col),NULL);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(model), 3, GTK_SORT_ASCENDING);
    GtkTargetEntry targets[] = {{"text/uri-list", 0, 0}};
    gtk_drag_source_set(list, GDK_BUTTON1_MASK, targets, 1, GDK_ACTION_COPY);
    g_signal_connect(list, "drag-data-get", G_CALLBACK(export_files), NULL);
    gtk_drag_dest_set(list, 0, targets, 1, GDK_ACTION_COPY);
    g_signal_connect(list, "drag-motion", G_CALLBACK(hover_drop), NULL);
    g_signal_connect(list, "drag-drop", G_CALLBACK(accept_drop), NULL);
    g_signal_connect(list, "drag-leave", G_CALLBACK(leave_drop), NULL);
    g_signal_connect(list, "drag-data-received", G_CALLBACK(received), NULL);
    g_signal_connect(list, "button-press-event", G_CALLBACK(context_menu), NULL);
    g_signal_connect(list, "row-activated", G_CALLBACK(save_entry), NULL);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(list), 1);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), list);
    GtkWidget *overlay = gtk_overlay_new();
    dropOverlay = gtk_drawing_area_new();
    gtk_container_add(GTK_CONTAINER(overlay), scroll);
    welcomePanel = welcome_panel(icon);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), welcomePanel);
    gtk_widget_set_halign(homeTools, GTK_ALIGN_START);
    gtk_widget_set_valign(homeTools, GTK_ALIGN_END);
    gtk_widget_set_margin_start(homeTools, 8);
    gtk_widget_set_margin_bottom(homeTools, 6);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), homeTools);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), dropOverlay);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(overlay), dropOverlay, TRUE);
    g_signal_connect(dropOverlay, "draw", G_CALLBACK(draw_drop), NULL);
    gtk_box_pack_start(GTK_BOX(box), overlay, TRUE, TRUE, 0);
    GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(footer), 8);
    gtk_box_pack_end(GTK_BOX(box), footer, FALSE, FALSE, 0);
    password = password_field();
    gtk_entry_set_placeholder_text(GTK_ENTRY(password), tr("OptionalPassword"));
    gtk_box_pack_start(GTK_BOX(footer), password, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(footer), encoding, FALSE, FALSE, 0);
    status = gtk_label_new(tr("Choose"));
    gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(footer), status, TRUE, TRUE, 0);
    progress = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(progress), TRUE);
    gtk_box_pack_start(GTK_BOX(footer), progress, TRUE, TRUE, 0);
    cancel = gtk_button_new_with_label(tr("Cancel"));
    g_signal_connect(cancel, "clicked", G_CALLBACK(stop), NULL);
    gtk_box_pack_end(GTK_BOX(footer), cancel, FALSE, FALSE, 0);
    g_signal_connect(window, "key-press-event", G_CALLBACK(shortcuts), NULL);
    g_signal_connect(window, "delete-event", G_CALLBACK(close_window), NULL);
    gtk_widget_show_all(window);
    gtk_widget_hide(commandRow);
    gtk_widget_hide(batchbar);
    gtk_widget_hide(navigationRow);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(list), FALSE);
    gtk_widget_hide(progress);
    gtk_widget_hide(cancel);
    g_timeout_add_seconds(3, daily_update, NULL);
}

static void opened(GtkApplication *app, GFile **files, gint count, const gchar *hint, gpointer unused) {
    activate(app, NULL);
    if (count && !job.pid) {
        GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
        for (int i = 0; i < count; i++) {
            char *path = g_file_get_path(files[i]);
            if (path)
                g_ptr_array_add(paths, path);
        }
        handle_paths((char **)paths->pdata, paths->len, shellAction ? shellAction : "view");
        g_ptr_array_free(paths, TRUE);
    }
}

int main(int argc, char **argv) {
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe)
        return 1;
    home = g_path_get_dirname(exe);
    core = g_build_filename(home, "zyl", NULL);
    load_settings();
    g_autofree char *updateDirPath = g_build_filename(g_get_user_cache_dir(),"zyl-updates",NULL);
    if (g_mkdir_with_parents(updateDirPath,0700)==0) begin_update_session(updateDirPath);
    const char *lang = "en", *locale = g_get_language_names()[0];
    if (g_str_has_prefix(locale, "ru"))
        lang = "ru";
    else if (g_str_has_prefix(locale, "kk"))
        lang = "kk";
    if (strcmp(g_getenv("ZYL_LANGUAGE"), "System"))
        lang = g_getenv("ZYL_LANGUAGE");
    language = g_intern_string(lang);
    g_autofree char *file = g_strdup_printf("%s/Languages/%s.json", home, lang);
    translations = json_parser_new();
    if (!json_parser_load_from_file(translations, file, NULL))
        return 1;
    if (argc > 1 &&
        (!strcmp(argv[1], "--extract") || !strcmp(argv[1], "--pack") || !strcmp(argv[1], "--view"))) {
        shellAction = argv[1] + 2;
        memmove(argv + 1, argv + 2, (argc - 1) * sizeof(char *));
        argc--;
    }
    GtkApplication *app =
        gtk_application_new("io.github.andqaz.Zyl", G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    g_signal_connect(app, "open", G_CALLBACK(opened), NULL);
    int code = g_application_run(G_APPLICATION(app), argc, argv);
    zyl_clear(&queue);
    zyl_clear(&selectionPlan);
    zyl_free_copies(&copies);
    daily_update(NULL);
    g_object_unref(app);
    return code;
}
