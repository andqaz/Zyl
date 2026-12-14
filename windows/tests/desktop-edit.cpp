// Проверяет чтение и сохранение одной записи через тот же нативный код, который вызывает просмотрщик.
#include "../Desktop/Desktop.h"
#include <fstream>
#include <winrt/base.h>

int wmain(int count,wchar_t** args){
 // Тест использует настройки установленной версии.
 try{if(count!=4)return 2;winrt::init_apartment();Options o;o.home=fs::absolute(args[1]);
 // Сеанс связывает изменённую копию с исходной записью.
 Session edit;edit.archive=fs::absolute(args[2]);if(*args[3])edit.password=args[3];
 // Запись ищется в реальном каталоге архива.
 auto entries=Catalog(o,edit.archive,edit.password);auto entry=std::find_if(entries.begin(),entries.end(),[](const Entry& e){return e.name==L"тест.txt";});
 if(entry==entries.end())return 3;PrepareEntry(nullptr,o,edit,*entry);
 std::ofstream(edit.file,std::ios::binary|std::ios::trunc)<<"updated by native desktop";
 SaveEntry(nullptr,o,edit);Release(edit);return 0;
 }catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
}
