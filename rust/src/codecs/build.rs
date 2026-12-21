//! Собирает однопоточные модули SDK для Rust. Параллелизм задаёт контейнер.
fn main() {
    #[cfg(feature = "alternate-codecs")]
    {
        println!("cargo:rerun-if-changed=sdk");
        println!("cargo:rerun-if-changed=bridge.c");
        let mut build = cc::Build::new();
        for file in [
            "LzmaEnc", "LzmaDec", "Lzma2Enc", "Lzma2Dec", "LzFind", "CpuArch",
        ] {
            build.file(format!("sdk/{file}.c"));
        }
        // Состояние и функция DecodeReal должны быть из одной редакции SDK.
        match std::env::var("TARGET").as_deref() {
            Ok("aarch64-apple-darwin") => {
                build
                    .file("sdk/LzmaDecOpt.S")
                    .define("Z7_LZMA_DEC_OPT", None);
            }
            Ok("x86_64-pc-windows-msvc") => {
                build
                    .include("sdk")
                    .file("sdk/LzmaDecOpt.asm")
                    .define("Z7_LZMA_DEC_OPT", None);
            }
            _ => {}
        }
        build
            .file("bridge.c")
            .define("Z7_ST", None)
            .warnings(false)
            .compile("zyl_lzma");
    }
}
