// Открывает настоящий GTK-контроллер под Xvfb, ставит переименование в очередь
// и проверяет модель окна после фонового сохранения и повторного чтения.
#define main zyl_application_main
#include "../linux/viewer.c"
#undef main

static void supply_export(GtkClipboard *clipboard, GtkSelectionData *data, guint info, gpointer unused) {
    export_files(list, NULL, data, info, 0, NULL);
}

static void capture(const char *name) {
    gtk_container_check_resize(GTK_CONTAINER(window));
    int width = gtk_widget_get_allocated_width(window), height = gtk_widget_get_allocated_height(window);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t *cr = cairo_create(surface);
    gtk_widget_draw(window, cr);
    cairo_destroy(cr);
    g_autofree char *file = g_build_filename("build", "gui", name, NULL);
    cairo_status_t status = cairo_surface_write_to_png(surface, file);
    cairo_surface_destroy(surface);
    if (status != CAIRO_STATUS_SUCCESS)
        exit(5);
}

static unsigned password_prompts;

// Вводит пароль только в появившийся модальный диалог, как при обычном открытии.
static gboolean answer_password(gpointer unused) {
    GList *windows = gtk_window_list_toplevels();
    for (GList *it = windows; it; it = it->next) {
        GtkWidget *d = it->data;
        if (!GTK_IS_DIALOG(d) || !gtk_widget_get_mapped(d) ||
            g_strcmp0(gtk_window_get_title(GTK_WINDOW(d)), tr("Pass"))) continue;
        GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d));
        GList *fields = gtk_container_get_children(GTK_CONTAINER(box));
        for (GList *f = fields; f; f = f->next) {
            if (!GTK_IS_ENTRY(f->data)) continue;
            gtk_entry_set_text(GTK_ENTRY(f->data), "fixture");
            ++password_prompts;
            gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
            break;
        }
        g_list_free(fields);
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

static gboolean verify_queue(gpointer unused) {
    static int saved = 0, attempts = 0;
    if (++attempts > 200)
        exit(2);
    const char *cancelMode = g_getenv("ZYL_TEST_CANCEL");
    if (cancelMode && window) {
        static gboolean shown;
        const char *source = g_getenv("ZYL_TEST_ARCHIVE");
        g_autofree char *out =
            g_strconcat(source, !strcmp(cancelMode, "pack") ? ".out.zip" : ".out", NULL);
        if (!shown) {
            show_quick(cancelMode, !strcmp(cancelMode, "pack") ? out : source);
            shown = TRUE;
        }
        // Дожидаемся раскладки до запуска задания: на быстром диске операция
        // может завершиться, пока оконный менеджер меняет размер окна.
        if (gtk_widget_get_allocated_width(window) > 600)
            return G_SOURCE_CONTINUE;
        start(cancelMode, source, out);
        gtk_container_check_resize(GTK_CONTAINER(window));
        int x, y;
        if (!gtk_widget_get_mapped(quickCancel) || !gtk_widget_get_sensitive(quickCancel) ||
            !gtk_widget_translate_coordinates(quickCancel, window, 0, 0, &x, &y) || y < 0 ||
            y + gtk_widget_get_allocated_height(quickCancel) > gtk_widget_get_allocated_height(window))
            exit(6);
        gtk_button_clicked(GTK_BUTTON(quickCancel));
        capture(!strcmp(cancelMode, "pack") ? "pack-progress.png" : "extract-progress.png");
        if (!cancelled)
            exit(7);
        return G_SOURCE_REMOVE;
    }
    if (!archive && !job.pid && window) {
        capture("welcome.png");
        if (pending) return G_SOURCE_CONTINUE;
        start("catalog", g_getenv("ZYL_TEST_ARCHIVE"), NULL);
    }
    if (!archive || job.pid)
        return G_SOURCE_CONTINUE;
    GtkTreeIter row;
    if (!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &row))
        return G_SOURCE_CONTINUE;
    g_autofree char *entry = NULL;
    gtk_tree_model_get(GTK_TREE_MODEL(model), &row, 1, &entry, -1);
    if (!strcmp(entry, "Құжаттар")) {
        GtkAdjustment *width = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(commandRow));
        if (password_prompts != 1 || gtk_adjustment_get_upper(width) > gtk_adjustment_get_page_size(width) + 1)
            exit(13);
        capture("archive.png");
        open_folder(entry);
        return G_SOURCE_CONTINUE;
    }
    if (saved == 1 && queue.count) {
        saved = 2;
        gtk_button_clicked(GTK_BUTTON(saveButton));
        return G_SOURCE_CONTINUE;
    }
    if (!saved && !strcmp(entry, "Құжаттар/Отчёт.txt")) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(batchToggle), TRUE);
        enqueue_edit("rename", entry, "Құжаттар/Жаңа.txt");
        gtk_button_clicked(GTK_BUTTON(saveButton));
        gtk_button_clicked(GTK_BUTTON(cancel));
        saved = 1;
    } else if (saved && !queue.count && !strcmp(entry, "Құжаттар/Жаңа.txt")) {
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), &row);
        GtkClipboard *clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        GtkTargetEntry targets[] = {{"text/uri-list", 0, 0}};
        gtk_clipboard_set_with_data(clipboard, targets, 1, supply_export, NULL, NULL);
        g_auto(GStrv) uris = gtk_clipboard_wait_for_uris(clipboard);
        if (!uris || !uris[0])
            exit(3);
        g_autofree char *path = g_filename_from_uri(uris[0], NULL, NULL), *bytes = NULL;
        gsize length = 0;
        exit(g_file_get_contents(path, &bytes, &length, NULL) && length == 3 && !memcmp(bytes, "Zyl", 3)
                 ? 0
                 : 4);
    }
    return G_SOURCE_CONTINUE;
}

// Проверяет пользовательский щелчок по кнопке, включая маршрутизацию события через GDK.
static gboolean click_home_button(gpointer unused) {
    if (!window || !gtk_widget_get_mapped(welcomePanel))
        return G_SOURCE_CONTINUE;
    const char *action = g_getenv("ZYL_TEST_HOME");
    GList *rows = gtk_container_get_children(GTK_CONTAINER(welcomePanel));
    GtkContainer *buttons = GTK_CONTAINER(!strcmp(action, "about") ? homeTools : g_list_last(rows)->data);
    GList *children = gtk_container_get_children(buttons);
    GtkWidget *target = g_list_nth_data(children, !strcmp(action, "about") ? 2 : !strcmp(action, "create"));
    int x, y, ox, oy;
    if (!gtk_widget_translate_coordinates(target, window, gtk_widget_get_allocated_width(target)/2,
                                          gtk_widget_get_allocated_height(target)/2, &x, &y))
        exit(10);
    gdk_window_get_origin(gtk_widget_get_window(window), &ox, &oy);
    g_autofree char *command = g_strdup_printf("xdotool mousemove %d %d click 1", ox+x, oy+y);
    g_list_free(rows);
    g_list_free(children);
    if (!g_spawn_command_line_sync(command, NULL, NULL, NULL, NULL))
        exit(11);
    return G_SOURCE_REMOVE;
}

// Диалог должен появиться от нажатия мышью. В «О программе» проверяем загруженный логотип.
static gboolean check_home_dialog(gpointer unused) {
    const char *action = g_getenv("ZYL_TEST_HOME");
    GList *windows = gtk_window_list_toplevels();
    for (GList *it = windows; it; it = it->next) {
        GtkWidget *d = it->data;
        if (!gtk_widget_get_mapped(d) || !GTK_IS_DIALOG(d)) continue;
        if (!strcmp(action, "about") && GTK_IS_ABOUT_DIALOG(d)) {
            GdkPixbuf *logo = gtk_about_dialog_get_logo(GTK_ABOUT_DIALOG(d));
            exit(logo && gdk_pixbuf_get_width(logo) == 64 ? 0 : 12);
        }
        if (!strcmp(action, "open") && GTK_IS_FILE_CHOOSER(d)) exit(0);
        if (!strcmp(action, "create") && !g_strcmp0(gtk_window_get_title(GTK_WINDOW(d)), tr("NewArchive"))) exit(0);
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    g_setenv("ZYL_TEST_ARCHIVE", argv[1], TRUE);
    if (g_getenv("ZYL_TEST_HOME")) {
        g_timeout_add(150, click_home_button, NULL);
        g_timeout_add(100, check_home_dialog, NULL);
    } else {
        g_timeout_add(50, answer_password, NULL);
        g_timeout_add(100, verify_queue, NULL);
    }
    argv[1] = NULL;
    return zyl_application_main(1, argv);
}
