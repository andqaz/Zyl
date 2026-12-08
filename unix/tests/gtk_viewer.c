// Открывает настоящий GTK-контроллер под Xvfb, ставит переименование в очередь
// и проверяет модель окна после фонового сохранения и повторного чтения.
#define main zyl_application_main
#include "../linux/viewer.c"
#undef main
static gboolean verify_queue(gpointer unused){
 static int saved=0,attempts=0;
 if(++attempts>200)exit(2);
 if(!archive || job.pid)return G_SOURCE_CONTINUE;
 GtkTreeIter row;
 if(!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model),&row))return G_SOURCE_CONTINUE;
 g_autofree char *entry=NULL;gtk_tree_model_get(GTK_TREE_MODEL(model),&row,1,&entry,-1);
 if(!strcmp(entry,"Құжаттар")){open_folder(entry);return G_SOURCE_CONTINUE;}
 if(!saved && !strcmp(entry,"Құжаттар/Отчёт.txt")){
 enqueue_edit("rename",entry,"Құжаттар/Жаңа.txt");save_queue(NULL,NULL);saved=1;
 }else if(saved && !queue.count && !strcmp(entry,"Құжаттар/Жаңа.txt"))exit(0);
 return G_SOURCE_CONTINUE;
}
int main(int argc,char **argv){g_timeout_add(100,verify_queue,NULL);return zyl_application_main(argc,argv);}
