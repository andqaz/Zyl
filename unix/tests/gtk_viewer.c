// Открывает настоящий GTK-контроллер под Xvfb, ставит переименование в очередь
// и проверяет модель окна после фонового сохранения и повторного чтения.
#define main zyl_application_main
#include "../linux/viewer.c"
#undef main

static gboolean verify_queue(gpointer unused) {
    static int saved = 0, attempts = 0;
    if (++attempts > 200)
        exit(2);
    if (!archive && !job.pid && window) {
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
    } else if (saved && !queue.count && !strcmp(entry, "Құжаттар/Жаңа.txt"))
        exit(0);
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
