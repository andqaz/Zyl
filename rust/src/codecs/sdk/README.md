# LZMA SDK 25.01

Igor Pavlov, public domain. Взяты только исходники SDK из
[пакета lzma-sdk-sys 0.1.2+25.01](https://crates.io/crates/lzma-sdk-sys/0.1.2+25.01),
каталоги 7z/C, 7z/Asm/arm64 и 7z/Asm/x86. SHA-256 загруженного пакета
8987c682b5ec272c76797989fbc1dfbd6fd8979409128129cf7f2c98ee420870.
Файлы SDK сохраняют исходные уведомления. Обёртка crate и bindgen не используются.

Сборка через cc с Z7_ST. На Windows x64 MSVC и macOS ARM64
функцию LzmaDec_DecodeReal_3 предоставляет ассемблер того же SDK.
При обновлении меняйте файлы C, заголовки и ассемблер вместе и
повторите тесты границ, повреждений и обмена.
