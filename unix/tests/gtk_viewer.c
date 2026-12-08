// Открывает настоящий GTK-контроллер под Xvfb, ставит переименование в очередь
// и проверяет модель окна после фонового сохранения и повторного чтения.
#define main zyl_application_main
#include "../linux/viewer.c"
#undef main

static void supply_export(GtkClipboard *clipboard, GtkSelectionData *data, guint info, gpointer unused) {
    export_files(list, NULL, data, info, 0, NULL);
}

static void capture(const char *name) {
    GdkWindow *surface = gtk_widget_get_window(window);
    g_autoptr(GdkPixbuf) image = gdk_pixbuf_get_from_window(surface, 0, 0, gdk_window_get_width(surface),
                                                            gdk_window_get_height(surface));
    g_autofree char *file = g_build_filename("build", "gui", name, NULL);
    if (!image || !gdk_pixbuf_save(image, file, "png", NULL, NULL))
        exit(5);
}

static gboolean verify_queue(gpointer unused) {
    static int saved = 0, attempts = 0;
    if (++attempts > 200)
        exit(2);
    if (!archive && !job.pid && window) {
        capture("welcome.png");
        gtk_entry_set_text(GTK_ENTRY(password), "fixture");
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

int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    g_setenv("ZYL_TEST_ARCHIVE", argv[1], TRUE);
    g_timeout_add(100, verify_queue, NULL);
    argv[1] = NULL;
    return zyl_application_main(1, argv);
}
