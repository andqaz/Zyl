// Команды GTK над очередью. Сохранение передаёт снимок в фоновое задание;
// при отмене и ошибке операции остаются в окне для повторной попытки.
static ZylQueue queue;
static GtkWidget *batchbar, *saveButton, *undoButton, *list;
static gboolean closeAfterSave;
static GtkWidget *batchToggle;
static guint immediateSave;
static void save_queue(GtkWidget *, gpointer);

static gboolean commit_idle(gpointer unused) {
    immediateSave = 0;
    if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(batchToggle)))
        save_queue(NULL, NULL);
    return G_SOURCE_REMOVE;
}

static void toggle_batch(GtkToggleButton *b, gpointer unused) {
    if (!gtk_toggle_button_get_active(b) && queue.count) {
        gtk_toggle_button_set_active(b, TRUE);
        message(tr("SaveBeforeEncoding"));
    }
}

static gboolean editable_archive(void) {
    const ZylFormat *type = archive ? zylFormatForPath(archive) : NULL;
    return type && !strcmp(type->role, "edit");
}

static void sync_queue(void) {
    int selected = gtk_tree_selection_count_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)));
    gtk_widget_set_sensitive(batchbar, editable_archive() && !job.pid);
    gtk_widget_set_sensitive(addButton, editable_archive() && !job.pid);
    gtk_widget_set_sensitive(removeButton, editable_archive() && !job.pid && selected);
    gtk_widget_set_sensitive(viewButton, archive && !job.pid && selected == 1);
    gtk_widget_set_sensitive(propertiesButton, archive && !job.pid);
    gtk_widget_set_sensitive(settingsButton, !job.pid && !queue.count);
    gtk_widget_set_sensitive(undoButton, queue.count > 0);
    gtk_widget_set_sensitive(saveButton, queue.count > 0);
    g_autofree char *caption = g_strdup_printf("%s (%zu)", tr("ToolSave"), queue.count);
    gtk_widget_set_tooltip_text(saveButton, caption);
    atk_object_set_name(gtk_widget_get_accessible(saveButton), caption);
    gtk_widget_set_sensitive(openButton, !job.pid && !queue.count);
}

static void enqueue_edit(const char *op, const char *name, const char *target) {
    if (!editable_archive()) return;
    if (!strcmp(op, "add") && allRows) {
        size_t n = strlen(name);
        for (guint i = 0; i < json_array_get_length(allRows); i++) {
            const char *entry =
                json_object_get_string_member(json_array_get_object_element(allRows, i), "Name");
            if (strncmp(entry, name, n) || (entry[n] && entry[n] != '/'))
                continue;
            GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL,
                                                  GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", name);
            gtk_dialog_add_buttons(GTK_DIALOG(d), tr("ConflictSkip"), GTK_RESPONSE_CANCEL,
                                   tr("ConflictReplace"), GTK_RESPONSE_OK, NULL);
            int result = gtk_dialog_run(GTK_DIALOG(d));
            gtk_widget_destroy(d);
            if (result != GTK_RESPONSE_OK)
                return;
            op = g_file_test(target, G_FILE_TEST_IS_DIR) ? "merge" : "replace";
            break;
        }
    }
    int err = zyl_enqueue(&queue, op, name, target);
    if (err)
        message(err == EEXIST ? tr("BatchOverlap") : g_strerror(err));
    if (!err && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(batchToggle)) && !immediateSave)
        immediateSave = g_idle_add(commit_idle, NULL);
    if (err && immediateSave) {
        g_source_remove(immediateSave);
        immediateSave = 0;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(batchToggle), TRUE);
    }
    sync_queue();
}

static void save_queue(GtkWidget *b, gpointer unused) {
    if (!queue.count || job.pid)
        return;
    struct stat st;
    if (stat(archive, &st) || st.st_dev != archiveStamp.st_dev || st.st_ino != archiveStamp.st_ino ||
        st.st_size != archiveStamp.st_size || st.st_mtim.tv_sec != archiveStamp.st_mtim.tv_sec ||
        st.st_mtim.tv_nsec != archiveStamp.st_mtim.tv_nsec) {
        message(tr("UpdateLocked"));
        return;
    }
    int err = zyl_manifest(&queue);
    if (err) {
        message(g_strerror(err));
        return;
    }
    start("batch", archive, queue.manifest);
}

static void edit_action(GtkWidget *b, gpointer key) {
    const char *op = key;
    if (!strcmp(op, "edited")) {
        if (editing && archive && !strcmp(editing->archive, archive) && !access(editing->path, F_OK))
            enqueue_edit("replace", editing->member, editing->path);
        return;
    }
    if (!strcmp(op, "selected")) {
        extract_selection();
        return;
    }
    if (!strcmp(op, "undo")) {
        zyl_undo(&queue);
        sync_queue();
        return;
    }
    if (!strcmp(op, "review")) {
        GString *lines = g_string_new(NULL);
        for (size_t i = 0; i < queue.count; i++) {
            ZylEdit e = queue.edits[i];
            const char *label = !strcmp(e.op, "rename")    ? "RenameEntry"
                                : !strcmp(e.op, "delete")  ? "ToolDelete"
                                : !strcmp(e.op, "replace") ? "ConflictReplace"
                                                           : "ToolAdd";
            g_string_append_printf(lines, "%s  %s%s%s\n", tr(label), e.name,
                                   !strcmp(e.op, "rename") ? " → " : "",
                                   !strcmp(e.op, "rename") ? e.target : "");
        }
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                                              GTK_BUTTONS_CLOSE, "%s", lines->str);
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        g_string_free(lines, TRUE);
        return;
    }
    GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
    GList *paths = gtk_tree_selection_get_selected_rows(selection, NULL);
    g_autofree char *name = NULL, *size = NULL;
    if (paths) {
        GtkTreeIter iter;
        gtk_tree_model_get_iter(GTK_TREE_MODEL(model), &iter, paths->data);
        gtk_tree_model_get(GTK_TREE_MODEL(model), &iter, 1, &name, 2, &size, -1);
    }
    if (name) {
        size_t n = strlen(name);
        if (n && name[n - 1] == '/')
            name[n - 1] = 0;
    }
    if (!strcmp(op, "delete")) {
        if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(batchToggle)) && paths) {
            GtkWidget *d =
                gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                       GTK_BUTTONS_OK_CANCEL, "%s", tr("ConfirmRemove"));
            int answer = gtk_dialog_run(GTK_DIALOG(d));
            gtk_widget_destroy(d);
            if (answer != GTK_RESPONSE_OK) {
                g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
                return;
            }
        }
        for (GList *p = paths; p; p = p->next) {
            GtkTreeIter it;
            gtk_tree_model_get_iter(GTK_TREE_MODEL(model), &it, p->data);
            g_autofree char *entry = NULL;
            gtk_tree_model_get(GTK_TREE_MODEL(model), &it, 1, &entry, -1);
            size_t n = strlen(entry);
            if (n && entry[n - 1] == '/')
                entry[n - 1] = 0;
            enqueue_edit(op, entry, "");
        }
    } else if (!strcmp(op, "add")) {
        g_autofree char *dest =
            name ? (size ? g_path_get_dirname(name) : g_strdup(name)) : g_strdup(currentFolder);
        GtkFileChooserNative *picker = gtk_file_chooser_native_new(
            tr("AddFiles"), GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_OPEN, NULL, NULL);
        gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(picker), TRUE);
        if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(picker)) == GTK_RESPONSE_ACCEPT) {
            GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(picker));
            for (GSList *i = files; i; i = i->next) {
                g_autofree char *leaf = g_path_get_basename(i->data);
                g_autofree char *member =
                    dest && strcmp(dest, ".") ? g_build_filename(dest, leaf, NULL) : g_strdup(leaf);
                enqueue_edit(op, member, i->data);
            }
            g_slist_free_full(files, g_free);
        }
        g_object_unref(picker);
    } else if (name && paths && !paths->next) {
        if (!strcmp(op, "replace") && size) {
            g_autofree char *file = choose(GTK_FILE_CHOOSER_ACTION_OPEN, tr("ReplaceEntry"), NULL, FALSE);
            if (file)
                enqueue_edit(op, name, file);
        } else if (!strcmp(op, "rename")) {
            GtkWidget *d = gtk_dialog_new_with_buttons(tr("RenameEntry"), GTK_WINDOW(window),
                                                       GTK_DIALOG_MODAL, tr("Cancel"), GTK_RESPONSE_CANCEL,
                                                       tr("RenameEntry"), GTK_RESPONSE_OK, NULL);
            GtkWidget *field = gtk_entry_new();
            gtk_container_set_border_width(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))),10);
            g_autofree char *leaf = g_path_get_basename(name);
            gtk_entry_set_text(GTK_ENTRY(field), leaf);
            gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))), field);
            gtk_widget_show(field);
            if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
                const char *value = gtk_entry_get_text(GTK_ENTRY(field));
                if (!*value || strchr(value, '/') || !strcmp(value, ".") || !strcmp(value, ".."))
                    message(tr("Invalid"));
                else {
                    g_autofree char *parent = g_path_get_dirname(name);
                    g_autofree char *to =
                        strcmp(parent, ".") ? g_build_filename(parent, value, NULL) : g_strdup(value);
                    enqueue_edit(op, name, to);
                }
            }
            gtk_widget_destroy(d);
        }
    }
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
}

static GtkWidget *batch_bar(void) {
    batchbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    batchToggle = gtk_check_button_new_with_label(tr("BatchMode"));
    gtk_widget_set_tooltip_text(batchToggle, tr("BatchHint"));
    gtk_box_pack_start(GTK_BOX(batchbar), batchToggle, FALSE, FALSE, 0);
    g_signal_connect(batchToggle, "toggled", G_CALLBACK(toggle_batch), NULL);
    const char *labels[] = {"ToolAdd",     "ToolDelete",    "ConflictReplace",
                            "RenameEntry", "ReviewChanges", "UndoEdit"};
    const char *ops[] = {"add", "delete", "replace", "rename", "review", "undo"};
    for (int i = 2; i < 6; i++) {
        const char *icons[] = {"list-add-symbolic",    "edit-delete-symbolic", "document-revert-symbolic",
                               "edit-rename-symbolic", "view-list-symbolic",   "edit-undo-symbolic"};
        GtkWidget *b = gtk_button_new_from_icon_name(icons[i], GTK_ICON_SIZE_BUTTON);
        gtk_widget_set_tooltip_text(b, tr(labels[i]));
        atk_object_set_name(gtk_widget_get_accessible(b), tr(labels[i]));
        gtk_box_pack_start(GTK_BOX(batchbar), b, FALSE, FALSE, 0);
        g_signal_connect(b, "clicked", G_CALLBACK(edit_action), (gpointer)ops[i]);
        if (i == 5)
            undoButton = b;
    }
    sync_queue();
    return batchbar;
}
