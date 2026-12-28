param([string]$Deps)
$ErrorActionPreference='Stop'
foreach($name in @("ctranslate2","onnxruntime")) {
    $symbols = & dumpbin.exe /nologo /exports "$Deps\bin\$name.dll" | ForEach-Object {
        if($_ -match '^\s+\d+\s+[A-Fa-f0-9]+\s+[A-Fa-f0-9]+\s+(\S+)') { $Matches[1] }
    }
    if (!$symbols) { throw "No exports in $name.dll" }
    @("LIBRARY $name.dll","EXPORTS") + $symbols | Set-Content "$Deps\lib\$name.def" -Encoding ascii
    & lib.exe /nologo /machine:x64 "/def:$Deps\lib\$name.def" "/out:$Deps\lib\$name.lib"
    if ($LASTEXITCODE -ne 0) { throw "Import library failed for $name" }
}
