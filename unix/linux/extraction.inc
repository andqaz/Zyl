// Выборочная распаковка и ответы на коллизии не блокируют архивное ядро:
// окно передаёт решение по каналу и продолжает опрашивать ту же операцию.
static ZylQueue selectionPlan;

static void extract_selection(void) {
    if (job.pid || !archive)
        return;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
    GList *rows = gtk_tree_selection_get_selected_rows(sel, NULL);
    if (!rows)
        return;
    g_autofree char *folder =
        choose(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, tr("ExtractSelected"), NULL, FALSE);
    zyl_clear(&selectionPlan);
    int err = 0;
    if (folder)
        for (GList *p = rows; p; p = p->next) {
            GtkTreeIter it;
            gtk_tree_model_get_iter(GTK_TREE_MODEL(model), &it, p->data);
            g_autofree char *n = NULL;
            gtk_tree_model_get(GTK_TREE_MODEL(model), &it, 1, &n, -1);
            size_t len = strlen(n);
            if (len && n[len - 1] == '/')
                n[len - 1] = 0;
            err = zyl_enqueue(&selectionPlan, "extract", n, "");
            if (err == EEXIST)
                err = 0;
            if (err)
                break;
        }
    g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
    if (!folder)
        return;
    if (!err)
        err = zyl_manifest(&selectionPlan);
    if (err) {
        message(g_strerror(err));
        return;
    }
    start_member("selection", archive, folder, selectionPlan.manifest);
}

static void ask_conflict(void) {
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                          GTK_BUTTONS_NONE, "%s", tr("ConflictCaption"));
    GtkWidget *path=gtk_label_new(job.conflict);
    gtk_label_set_line_wrap(GTK_LABEL(path),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(path),PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(path),64);
    gtk_label_set_selectable(GTK_LABEL(path),TRUE);
    gtk_widget_set_halign(path,GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))),path,FALSE,FALSE,4);
    gtk_widget_show(path);
    const char *choices[] = {"ConflictReplace", "ConflictSkip", "ConflictBoth"};
    for (int i = 0; i < 3; i++)
        gtk_dialog_add_button(GTK_DIALOG(d), tr(choices[i]), i + 1);
    GtkWidget *all = gtk_check_button_new_with_label(tr("ConflictAll"));
    gtk_box_pack_end(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), all, FALSE, FALSE, 4);
    gtk_widget_show(all);
    int answer = gtk_dialog_run(GTK_DIALOG(d));
    if (answer >= 1 && answer <= 3)
        zyl_answer(&job, choices[answer - 1], gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(all)));
    else {
        job.conflict[0] = 0;
        cancelled = TRUE;
        zyl_cancel(&job);
    }
    gtk_widget_destroy(d);
}

static gboolean context_menu(GtkWidget *view, GdkEventButton *event, gpointer unused) {
    if (event->button != 3 || job.pid || !archive)
        return FALSE;
    GtkTreePath *path = NULL;
    if (gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(list), event->x, event->y, &path, NULL, NULL, NULL)) {
        GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
        if (!gtk_tree_selection_path_is_selected(sel, path)) {
            gtk_tree_selection_unselect_all(sel);
            gtk_tree_selection_select_path(sel, path);
        }
        gtk_tree_path_free(path);
    }
    GtkWidget *menu = gtk_menu_new();
    const char *keys[] = {"ExtractSelected", "ToolAdd",       "ToolDelete", "ReplaceEntry",
                          "RenameEntry",     "ReviewChanges", "QueueEdit"};
    const char *ops[] = {"selected", "add", "delete", "replace", "rename", "review", "edited"};
    for (int i = 0; i < 7; i++) {
        GtkWidget *item = gtk_menu_item_new_with_label(tr(keys[i]));
        g_signal_connect(item, "activate", G_CALLBACK(edit_action), (gpointer)ops[i]);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    g_signal_connect_swapped(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), menu);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), (GdkEvent *)event);
    return TRUE;
}
