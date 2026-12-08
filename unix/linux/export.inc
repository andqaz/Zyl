// URI для Nautilus и других получателей готовятся только при запросе данных.
// Содержимое переносится во временный пользовательский кэш, чтобы получатель
// мог дочитать его и после закрытия Zyl. Старые экспорты очищаются при запуске.
static void remove_export_tree(const char *path) {
    if (!g_file_test(path, G_FILE_TEST_IS_SYMLINK) && g_file_test(path, G_FILE_TEST_IS_DIR)) {
        GDir *dir = g_dir_open(path, 0, NULL);
        if (!dir)
            return;
        const char *leaf;
        while ((leaf = g_dir_read_name(dir))) {
            g_autofree char *child = g_build_filename(path, leaf, NULL);
            remove_export_tree(child);
        }
        g_dir_close(dir);
        g_rmdir(path);
    } else
        g_unlink(path);
}

static char *export_cache(void) {
    char *dir = g_build_filename(g_get_user_cache_dir(), "zyl", "drag", NULL);
    if (g_mkdir_with_parents(dir, 0700)) {
        g_free(dir);
        return NULL;
    }
    GDir *cache = g_dir_open(dir, 0, NULL);
    if (cache) {
        const char *entry;
        while ((entry = g_dir_read_name(cache))) {
            if (!g_str_has_prefix(entry, "drag-"))
                continue;
            g_autofree char *old = g_build_filename(dir, entry, NULL);
            GStatBuf st;
            if (!g_lstat(old, &st) && time(NULL) - st.st_mtime > 86400)
                remove_export_tree(old);
        }
        g_dir_close(cache);
    }
    return dir;
}

static void export_files(GtkWidget *w, GdkDragContext *ctx, GtkSelectionData *data, guint info, guint time,
                         gpointer unused) {
    if (job.pid || !archive)
        return;
    ZylQueue items = {0};
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
    GList *paths = gtk_tree_selection_get_selected_rows(sel, NULL);
    int err = 0;
    for (GList *p = paths; p && !err; p = p->next) {
        GtkTreeIter it;
        gtk_tree_model_get_iter(GTK_TREE_MODEL(model), &it, p->data);
        g_autofree char *name = NULL;
        gtk_tree_model_get(GTK_TREE_MODEL(model), &it, 1, &name, -1);
        err = zyl_enqueue(&items, "extract", name, "");
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
    if (!err && items.count)
        err = zyl_manifest(&items);
    g_autofree char *cache = export_cache();
    if (err || !items.count || !cache) {
        if (err)
            message(g_strerror(err));
        zyl_clear(&items);
        return;
    }
    g_autofree char *parent = g_build_filename(cache, "drag-XXXXXX", NULL);
    if (!g_mkdtemp(parent)) {
        message(g_strerror(errno));
        zyl_clear(&items);
        return;
    }
    g_autofree char *folder = g_build_filename(parent, "result", NULL);
    start_member("export", archive, folder, items.manifest);
    // GTK 3 требует URI до возврата из drag-data-get. Главный цикл остаётся
    // активен, в том числе для кнопки отмены и разрешения запроса пароля.
    while (job.pid)
        g_main_context_iteration(NULL, TRUE);
    if (g_file_test(folder, G_FILE_TEST_IS_DIR)) {
        GPtrArray *uris = g_ptr_array_new_with_free_func(g_free);
        for (size_t i = 0; i < items.count; i++) {
            g_autofree char *leaf = g_path_get_basename(items.edits[i].name),
                            *file = g_build_filename(folder, leaf, NULL);
            g_ptr_array_add(uris, g_filename_to_uri(file, NULL, NULL));
        }
        g_ptr_array_add(uris, NULL);
        gtk_selection_data_set_uris(data, (gchar **)uris->pdata);
        g_ptr_array_free(uris, TRUE);
    } else
        g_rmdir(parent);
    zyl_clear(&items);
}
