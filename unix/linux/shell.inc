// Запускает команды файлового менеджера и обрабатывает перетаскивание URI.
// Несколько архивов извлекаются последовательно; одна отмена снимает всю очередь.
static GQueue shellArchives = G_QUEUE_INIT;
static ZylQueue packFiles;
static const char *shellAction;

static gboolean is_archive(const char *file) {
    return !g_file_test(file, G_FILE_TEST_IS_DIR) && zylFormatForPath(file);
}

static void next_archive(void) {
    if (g_queue_is_empty(&shellArchives))
        return;
    g_autofree char *file = g_queue_pop_head(&shellArchives), *target = g_strdup(file);
    char *ext = strrchr(target, '.');
    if (ext)
        *ext = 0;
    show_quick("extract", file);
    start("extract", file, target);
}

static void pack_paths(char **paths, int count, const char *target, const char *secret) {
    zyl_clear(&packFiles);
    if (count == 1) {
        start_with_password("pack", paths[0], target, NULL, secret);
        return;
    }
    int err = 0;
    for (int i = 0; i < count && !err; i++) {
        g_autofree char *leaf = g_path_get_basename(paths[i]);
        err = zyl_enqueue(&packFiles, "add", leaf, paths[i]);
    }
    if (!err)
        err = zyl_manifest(&packFiles);
    if (err) {
        message(g_strerror(err));
        return;
    }
    start_with_password("pack-list", packFiles.manifest, target, NULL, secret);
}

static void handle_paths(char **paths, int count, const char *action) {
    if (job.pid || !count)
        return;
    if (!strcmp(action, "view")) {
        if (!queue.count)
            start("catalog", paths[0], NULL);
        return;
    }
    if (!strcmp(action, "add")) {
        for (int i = 0; i < count; i++) {
            g_autofree char *leaf = g_path_get_basename(paths[i]);
            g_autofree char *member = currentFolder && *currentFolder
                                          ? g_build_filename(currentFolder, leaf, NULL)
                                          : g_strdup(leaf);
            enqueue_edit("add", member, paths[i]);
        }
        return;
    }
    if (!strcmp(action, "extract")) {
        for (int i = 0; i < count; i++) {
            if (!is_archive(paths[i])) {
                message(tr("Invalid"));
                return;
            }
        }
        for (int i = 0; i < count; i++)
            g_queue_push_tail(&shellArchives, g_strdup(paths[i]));
        next_archive();
        return;
    }
    zyl_clear(&packFiles);
    g_autofree char *dir = g_path_get_dirname(paths[0]);
    g_autofree char *name = g_path_get_basename(count == 1 ? paths[0] : dir);
    if (count > 1) {
        g_autoptr(GFile) parent = g_file_new_for_path(dir);
        g_autoptr(GMount) mount = g_file_find_enclosing_mount(parent, NULL, NULL);
        g_autoptr(GFile) root = mount ? g_mount_get_root(mount) : NULL;
        if (!strcmp(dir, "/") || (root && g_file_equal(parent, root))) {
            g_free(name);
            name = g_strdup(tr("ArchiveBaseName"));
        }
    }
    g_autofree char *base = g_build_filename(dir, name, NULL), *target = NULL;
    for (int i = 1;; i++) {
        g_free(target);
        target = i == 1 ? g_strdup_printf("%s.%s", base, g_getenv("ZYL_FORMAT"))
                        : g_strdup_printf("%s (%d).%s", base, i, g_getenv("ZYL_FORMAT"));
        if (!g_file_test(target, G_FILE_TEST_EXISTS))
            break;
    }
    show_quick("pack", target);
    pack_paths(paths, count, target, "");
}

static void received(GtkWidget *w, GdkDragContext *ctx, gint x, gint y, GtkSelectionData *data, guint info,
                     guint time, gpointer unused) {
    if (gtk_drag_get_source_widget(ctx) == list) {
        gtk_drag_finish(ctx, FALSE, FALSE, time);
        return;
    }
    g_auto(GStrv) uris = gtk_selection_data_get_uris(data);
    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    gboolean archives = TRUE;
    for (int i = 0; uris && uris[i]; i++) {
        char *path = g_filename_from_uri(uris[i], NULL, NULL);
        if (path) {
            g_ptr_array_add(files, path);
            if (!is_archive(path))
                archives = FALSE;
        }
    }
    dropKnown = TRUE;
    dropArchives = archives;
    gtk_widget_queue_draw(contentStack);
    if (!dropRequested) {
        g_ptr_array_free(files, TRUE);
        return;
    }
    dropRequested = FALSE;
    overDrop = FALSE;
    gtk_widget_set_visible(welcomePanel, !archive);
    if (files->len)
        handle_paths((char **)files->pdata, files->len,
                     archive                                                 ? "add"
                     : archives && x < gtk_widget_get_allocated_width(w) / 2 ? "extract"
                                                                             : "pack");
    gtk_drag_finish(ctx, files->len > 0, FALSE, time);
    g_ptr_array_free(files, TRUE);
}
