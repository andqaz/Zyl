# Проверяет единственный архитектурно-независимый EXE комплекта. Принимает
# только IL-сборку Zyl.Sfx без обязательного или предпочтительного x86.
function Test-ZylAnyCpuSfx([IO.FileInfo]$File) {
    if ($File.Name -cne 'Zyl.Sfx.exe') { return $false }
    if ($PSVersionTable.PSEdition -eq 'Desktop') {
        return [Reflection.AssemblyName]::GetAssemblyName($File.FullName).ProcessorArchitecture -eq 'MSIL'
    }
    $stream = $File.OpenRead()
    try {
        $reader = [Reflection.PortableExecutable.PEReader]::new($stream)
        try {
            $headers = $reader.PEHeaders
            return $headers.CoffHeader.Machine -eq 'I386' -and $headers.CorHeader -and
                ($headers.CorHeader.Flags -band 0x20003) -eq 1
        } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}
