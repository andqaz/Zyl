# Собирает объектные файлы SDK для загрузчика Windows без линковки DLL.
# Запускается из каталога Format7zF через build.ps1.
!include "makefile"

images: $O $O/asm $(OBJS)
