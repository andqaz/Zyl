// Проверяет стабильный выпуск, запрашивает согласие и передаёт проверенный
// файл системному обработчику пакетов Debian.
static char *updateDir, *updateFile;

static gboolean installing;

static void installed(GObject *process, GAsyncResult *result, gpointer unused) {
    GError *error = NULL;
    installing = FALSE;
    if (!g_subprocess_wait_check_finish(G_SUBPROCESS(process), result, &error)) {
        message(error->message);
        g_error_free(error);
    } else
        gtk_label_set_text(GTK_LABEL(status), tr("Done"));
    if (updateFile)
        g_unlink(updateFile);
    if (updateDir)
        g_rmdir(updateDir);
    g_object_unref(process);
}

static void show_update(const char *info, gboolean downloaded) {
    if (downloaded) {
        GError *err = NULL;
        GSubprocess *installer = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &err, "/usr/bin/pkexec",
                                                  "/usr/bin/apt-get", "-y", "install", updateFile, NULL);
        if (!installer) {
            message(err->message);
            g_error_free(err);
        } else {
            installing = TRUE;
            gtk_label_set_text(GTK_LABEL(status), tr("UpdateDownload"));
            g_subprocess_wait_check_async(installer, NULL, installed, NULL);
        }
        return;
    }
    if (!info || !*info) {
        if (!silentUpdate)
            gtk_label_set_text(GTK_LABEL(status), tr("UpdateCurrent"));
        return;
    }
    g_auto(GStrv) parts = g_strsplit(info, " ", 2);
    if (!parts[0] || !parts[1])
        return;
    g_autofree char *offer = g_strdup_printf("%s  %s", parts[0], tr("DownloadInstall"));
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                          GTK_BUTTONS_OK_CANCEL, "%s", offer);
    int answer = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (answer != GTK_RESPONSE_OK)
        return;
    GError *error = NULL;
    g_free(updateDir);
    updateDir = g_dir_make_tmp("zyl-update-XXXXXX", &error);
    if (!updateDir) {
        message(error->message);
        g_error_free(error);
        return;
    }
    g_free(updateFile);
    updateFile = g_build_filename(updateDir, "Zyl.deb", NULL);
    start("update-download", parts[0], updateFile);
}

static gboolean daily_update(gpointer unused) {
    if (job.pid || queue.count || archive)
        return G_SOURCE_REMOVE;
    gint64 now = g_get_real_time() / G_USEC_PER_SEC;
    if (now - g_key_file_get_int64(prefs, "Updates", "Last", NULL) < 86400)
        return G_SOURCE_REMOVE;
    g_key_file_set_int64(prefs, "Updates", "Last", now);
    g_autofree char *dir = g_path_get_dirname(prefsFile);
    if (g_mkdir_with_parents(dir, 0700) == 0)
        g_key_file_save_to_file(prefs, prefsFile, NULL);
    silentUpdate = TRUE;
    start("update-info", "-", NULL);
    return G_SOURCE_REMOVE;
}
