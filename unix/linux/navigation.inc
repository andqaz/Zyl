// Строит список непосредственных потомков, включая неявные каталоги ZIP.
// Исходные пути хранятся отдельно от подписи и остаются ключами операций.

static GtkWidget *searchField, *pathLabel, *encoding;
static gboolean changingEncoding;

static gint archive_sort(GtkTreeModel *tree,GtkTreeIter *a,GtkTreeIter *b,gpointer data) {
    int col=GPOINTER_TO_INT(data);
    gint64 asize,bsize;
    gtk_tree_model_get(tree,a,5,&asize,-1);
    gtk_tree_model_get(tree,b,5,&bsize,-1);
    GtkSortType direction=GTK_SORT_ASCENDING;
    gtk_tree_sortable_get_sort_column_id(GTK_TREE_SORTABLE(tree),NULL,&direction);
    if ((asize<0)!=(bsize<0)) return (asize<0?-1:1)*(direction==GTK_SORT_ASCENDING?1:-1);
    if (col==5 && asize!=bsize) return asize<bsize?-1:1;
    if (col==5) col=3;
    g_autofree char *an=NULL,*bn=NULL;
    gtk_tree_model_get(tree,a,col,&an,-1);
    gtk_tree_model_get(tree,b,col,&bn,-1);
    g_autofree char *ak=g_utf8_collate_key_for_filename(an?an:"",-1),*bk=g_utf8_collate_key_for_filename(bn?bn:"",-1);
    return strcmp(ak,bk);
}

static void selection_status(GtkTreeSelection *selection, gpointer unused) {
    if (!archive || job.pid || !status)
        return;
    int count = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(model), NULL);
    int selected = gtk_tree_selection_count_selected_rows(selection);
    gtk_widget_set_sensitive(viewButton, selected == 1);
    gtk_widget_set_sensitive(removeButton, editable_archive() && selected > 0);
    g_autofree char *items = g_strdup_printf("%d", count);
    g_auto(GStrv) parts = g_strsplit(tr("EntryCount"), "{0}", 2);
    g_autofree char *first = g_strjoinv(items, parts), *size = g_format_size(archiveStamp.st_size);
    g_autofree char *line =
        g_strdup_printf("%s · %s: %d · %s", first, tr("SelectionCount"), selected, size);
    gtk_label_set_text(GTK_LABEL(status), line);
}

static void render_folder(void) {
    gtk_list_store_clear(model);
    if (!allRows)
        return;
    const char *folder = currentFolder ? currentFolder : "";
    g_autofree char *prefix = *folder ? g_strconcat(folder, "/", NULL) : g_strdup("");
    const char *query = gtk_entry_get_text(GTK_ENTRY(searchField));
    g_autofree char *needle = g_utf8_casefold(query, -1);
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < json_array_get_length(allRows); i++) {
        JsonObject *row = json_array_get_object_element(allRows, i);
        const char *full = json_object_get_string_member(row, "Name");
        if (!g_str_has_prefix(full, prefix))
            continue;
        const char *rest = full + strlen(prefix);
        if (!*rest)
            continue;
        const char *slash = strchr(rest, '/');
        g_autofree char *leaf = slash ? g_strndup(rest, slash - rest) : g_strdup(rest);
        g_autofree char *fold = g_utf8_casefold(leaf, -1);
        if (!*leaf || !strstr(fold, needle) || g_hash_table_contains(seen, leaf))
            continue;
        g_hash_table_add(seen, g_strdup(leaf));
        gboolean dir = slash || json_object_get_boolean_member(row, "Directory");
        g_autofree char *member = g_strconcat(prefix, leaf, NULL),
                        *size = dir ? NULL : g_format_size(json_object_get_int_member(row, "Size"));
        const ZylFormat *format = dir ? NULL : zylFormatForPath(leaf);
        g_autofree char *asset = format ? g_ascii_strdown(format->asset,-1) : NULL;
        g_autofree char *icon = asset ? g_strconcat("zyl-",asset,NULL) : NULL;
        const char *ext = strrchr(leaf, '.');
        g_autofree char *type = format ? g_ascii_strup(format->ext,-1) : !dir && ext && ext != leaf && ext[1] ? g_utf8_strup(ext + 1, -1) : NULL;
        GtkTreeIter it;
        gtk_list_store_append(model, &it);
        gtk_list_store_set(model, &it, 0, dir ? "folder-symbolic" : icon ? icon : "text-x-generic-symbolic", 1, member, 2,
                           size, 3, leaf, 4,
                           dir    ? tr("Folder")
                           : type ? type
                                  : tr("File"),
                           5, dir ? (gint64)-1 : json_object_get_int_member(row, "Size"), -1);
    }
    g_hash_table_destroy(seen);
    gtk_label_set_text(GTK_LABEL(pathLabel), *folder ? folder : "/");
    selection_status(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), NULL);
}

static void open_folder(const char *name) {
    g_free(currentFolder);
    currentFolder = g_strdup(name);
    gtk_entry_set_text(GTK_ENTRY(searchField), "");
    render_folder();
}

static void go_up(GtkWidget *b, gpointer unused) {
    if (currentFolder && *currentFolder) {
        g_autofree char *parent = g_path_get_dirname(currentFolder);
        open_folder(strcmp(parent, ".") ? parent : "");
    }
}

static gboolean populate(const char *json) {
    g_autoptr(JsonParser) parser = json_parser_new();
    if (!json || !json_parser_load_from_data(parser, json, -1, NULL) ||
        !JSON_NODE_HOLDS_ARRAY(json_parser_get_root(parser)))
        return FALSE;
    JsonArray *rows = json_node_get_array(json_parser_get_root(parser));
    if (!*password_for(pending)) {
        for (guint i = 0; i < json_array_get_length(rows); ++i) {
            JsonObject *row = json_array_get_object_element(rows, i);
            if (!json_object_get_boolean_member_with_default(row, "Encrypted", FALSE))
                continue;
            if (!request_password(pending)) {
                cancelled = TRUE;
                return FALSE;
            }
            break;
        }
    }
    if (g_strcmp0(pending, password_path)) {
        g_clear_object(&archive_password);
        g_clear_pointer(&password_path, g_free);
    }
    if (allRows)
        json_array_unref(allRows);
    allRows = json_array_ref(json_node_get_array(json_parser_get_root(parser)));
    if (!archive || g_strcmp0(archive, pending))
        open_folder("");
    else
        render_folder();
    changingEncoding = TRUE;
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(encoding));
    const char *detected = NULL;
    if (json_array_get_length(allRows)) {
        JsonObject *first = json_array_get_object_element(allRows, 0);
        if (json_object_has_member(first, "AutoEncoding"))
            detected = json_object_get_string_member(first, "AutoEncoding");
    }
    g_autofree char *automatic =
        detected ? g_strdup_printf("%s (%s)", tr("AutoEncoding"), detected) : g_strdup(tr("AutoEncoding"));
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(encoding), "0", automatic);
    const char *pages[] = {"866",  "1251", "437", "850", "1250", "1252", "1253", "1254",
                           "1255", "1256", "932", "936", "949",  "950",  NULL};
    for (int i = 0; pages[i]; i++) {
        g_autofree char *label = g_strconcat("CP", pages[i], NULL);
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(encoding), pages[i], label);
    }
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(encoding), g_getenv("ZYL_ENCODING"));
    changingEncoding = FALSE;
    g_autofree char *lower = g_ascii_strdown(pending, -1);
    gtk_widget_set_visible(encoding, g_str_has_suffix(lower, ".zip"));
    return TRUE;
}

static void encoding_changed(GtkComboBox *b, gpointer unused) {
    if (changingEncoding || job.pid || !archive)
        return;
    const char *v = gtk_combo_box_get_active_id(b);
    if (!v)
        return;
    if (queue.count) {
        changingEncoding = TRUE;
        gtk_combo_box_set_active_id(b, g_getenv("ZYL_ENCODING"));
        changingEncoding = FALSE;
        message(tr("SaveBeforeEncoding"));
        return;
    }
    g_setenv("ZYL_ENCODING", v, TRUE);
    start("catalog", archive, NULL);
}

static void search_changed(GtkWidget *b, gpointer unused) { render_folder(); }

static GtkWidget *navigation(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5),
              *up = gtk_button_new_from_icon_name("go-up-symbolic", GTK_ICON_SIZE_BUTTON);
    g_signal_connect(up, "clicked", G_CALLBACK(go_up), NULL);
    gtk_box_pack_start(GTK_BOX(box), up, FALSE, FALSE, 0);
    pathLabel = gtk_label_new("/");
    gtk_label_set_ellipsize(GTK_LABEL(pathLabel), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(box), pathLabel, TRUE, TRUE, 0);
    searchField = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(searchField), tr("Search"));
    g_signal_connect(searchField, "search-changed", G_CALLBACK(search_changed), NULL);
    gtk_box_pack_end(GTK_BOX(box), searchField, FALSE, FALSE, 0);
    encoding = gtk_combo_box_text_new();
    gtk_widget_set_no_show_all(encoding, TRUE);
    g_signal_connect(encoding, "changed", G_CALLBACK(encoding_changed), NULL);

    return box;
}
