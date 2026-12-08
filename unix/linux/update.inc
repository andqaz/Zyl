// Проверяет стабильный выпуск, запрашивает согласие и передаёт проверенный
// файл системному обработчику пакетов Debian.
static char *updateDir,*updateFile;

static void show_update(const char *info,gboolean downloaded){
 if(downloaded){
 GError *err=NULL;g_autofree char *uri=g_filename_to_uri(updateFile,NULL,NULL);
 if(!gtk_show_uri_on_window(GTK_WINDOW(window),uri,GDK_CURRENT_TIME,&err)){message(err->message);g_error_free(err);}return;}
 if(!info||!*info){if(!silentUpdate)gtk_label_set_text(GTK_LABEL(status),tr("UpdateCurrent"));return;}
 g_auto(GStrv) parts=g_strsplit(info," ",2);if(!parts[0]||!parts[1])return;
 g_autofree char *offer=g_strdup_printf("%s  %s",parts[0],tr("DownloadInstall"));
 GtkWidget *d=gtk_message_dialog_new(GTK_WINDOW(window),GTK_DIALOG_MODAL,GTK_MESSAGE_QUESTION,GTK_BUTTONS_OK_CANCEL,"%s",offer);
 int answer=gtk_dialog_run(GTK_DIALOG(d));gtk_widget_destroy(d);if(answer!=GTK_RESPONSE_OK)return;
 GError *error=NULL;g_free(updateDir);updateDir=g_dir_make_tmp("zyl-update-XXXXXX",&error);
 if(!updateDir){message(error->message);g_error_free(error);return;}
 g_free(updateFile);updateFile=g_build_filename(updateDir,"Zyl.deb",NULL);start("update-download",parts[0],updateFile);
}
static gboolean daily_update(gpointer unused){
 if(job.pid||queue.count||archive)return G_SOURCE_REMOVE;
 gint64 now=g_get_real_time()/G_USEC_PER_SEC;
 if(now-g_key_file_get_int64(prefs,"Updates","Last",NULL)<86400)return G_SOURCE_REMOVE;
 g_key_file_set_int64(prefs,"Updates","Last",now);
 g_autofree char *dir=g_path_get_dirname(prefsFile);if(g_mkdir_with_parents(dir,0700)==0)g_key_file_save_to_file(prefs,prefsFile,NULL);
 silentUpdate=TRUE;start("update-info","-",NULL);return G_SOURCE_REMOVE;
}
