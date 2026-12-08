// Изолирует одноимённые документы из разных архивов и каталогов. Внешнему
// приложению передаётся только локальный файл после успешного извлечения.
#include "editor.h"
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
void zyl_free_copies(ZylCopy **head){while(*head){
 ZylCopy *c=*head;*head=c->next;if(c->path)unlink(c->path);if(c->dir)rmdir(c->dir);
 free(c->archive);free(c->member);free(c->dir);free(c->path);free(c);
}}
ZylCopy *zyl_working_copy(ZylCopy **head,const char *archive,const char *member){
 for(ZylCopy *c=*head;c;c=c->next)if(!strcmp(c->archive,archive)&&!strcmp(c->member,member))return c;
 const char *leaf=strrchr(member,'/');leaf=leaf?leaf+1:member;
 if(!*leaf||!strcmp(leaf,".")||!strcmp(leaf,"..")){errno=EINVAL;return NULL;}
 ZylCopy *c=calloc(1,sizeof(*c));if(!c)return NULL;
 c->archive=strdup(archive);c->member=strdup(member);c->dir=strdup("/tmp/zyl-edit-XXXXXX");
 if(!c->archive||!c->member||!c->dir||!mkdtemp(c->dir)){int e=errno;free(c->dir);c->dir=NULL;zyl_free_copies(&c);errno=e;return NULL;}
 size_t n=strlen(c->dir)+strlen(leaf)+2;c->path=malloc(n);
 if(!c->path){zyl_free_copies(&c);errno=ENOMEM;return NULL;}
 snprintf(c->path,n,"%s/%s",c->dir,leaf);c->next=*head;*head=c;return c;
}
