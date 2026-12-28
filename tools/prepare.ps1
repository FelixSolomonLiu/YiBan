#Requires -Version 7.2
# Run from build.ps1 after loading the Visual Studio x64 environment.
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$cache=Join-Path $root '.cache'
$deps=Join-Path $root '.deps'
$files=Get-Content "$PSScriptRoot\artifacts.json" -Raw | ConvertFrom-Json -AsHashtable
function Ensure-Directory([string]$Path) { [void][IO.Directory]::CreateDirectory($Path) }
function Test-InputHash([string]$Path,[string]$Hash) {
    return ((Test-Path -LiteralPath $Path -PathType Leaf) -and (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -eq $Hash)
}
foreach($entry in $files.GetEnumerator()){
    $key=$entry.Key
    $item=$entry.Value
    $path=Join-Path $cache $key
    if(Test-InputHash $path $item.sha256){continue}
    Ensure-Directory (Split-Path $path)
    Write-Host "Downloading $key"
    $urls=@($item.url)
    if($key -like 'onnxruntime*.h'){
        $urls+="https://cdn.jsdelivr.net/gh/microsoft/onnxruntime@v1.31.1/include/onnxruntime/core/session/$key"
    }
    foreach($url in $urls){
        try{
            Invoke-WebRequest -Uri $url -OutFile "$path.part" -MaximumRetryCount 2 -RetryIntervalSec 3 -UserAgent 'YiBan-Build/2.0'
            if(Test-InputHash "$path.part" $item.sha256) {
                [IO.File]::Move("$path.part",$path,$true)
                break
            }
        }catch{ Write-Warning $_.Exception.Message }
    }
    if(!(Test-InputHash $path $item.sha256)){throw "Download or SHA-256 check failed for $key"}
}
function Expand-SelectedFiles([string]$Archive,[hashtable]$Selection) {
    $zip=[IO.Compression.ZipFile]::OpenRead((Join-Path $cache $Archive))
    try {
        foreach($item in $Selection.GetEnumerator()){
            $member=$zip.GetEntry($item.Key)
            if(!$member){throw "Missing archive member $($item.Key)"}
            Ensure-Directory (Split-Path $item.Value)
            [IO.Compression.ZipFileExtensions]::ExtractToFile($member,$item.Value,$true)
        }
    }finally{$zip.Dispose()}
}
Ensure-Directory "$deps\lib"
Ensure-Directory "$deps\Qt"
foreach($archive in @('qtbase','qtsvg')){
    if(!(Test-Path "$deps\$archive.ready")){
        & "$cache\7z.exe" x -y "-o$deps\Qt" "$cache\$archive.7z" | Out-Null
        if($LASTEXITCODE){throw "Unable to extract Qt $archive"}
        Set-Content "$deps\$archive.ready" '6.9.3'
    }
}
foreach($archive in @('ct','sp')){
    if(!(Test-Path "$deps\$archive.ready")){
        [IO.Compression.ZipFile]::ExtractToDirectory("$cache\$archive.zip",$deps,$true)
        Set-Content "$deps\$archive.ready" 'ok'
    }
}
foreach($name in $files.Keys | Where-Object {$_ -like 'onnxruntime*.h'}){
    Copy-Item -LiteralPath "$cache\$name" -Destination "$deps\$name" -Force
}
Expand-SelectedFiles 'ctranslate2-4.9.0-cp312-cp312-win_amd64.whl' @{
    'ctranslate2/ctranslate2.dll'="$deps\bin\ctranslate2.dll"
    'ctranslate2/libiomp5md.dll'="$deps\bin\libiomp5md.dll"
}
Expand-SelectedFiles 'onnxruntime-1.31.1-cp312-cp312-win_amd64.whl' @{
    'onnxruntime/capi/onnxruntime.dll'="$deps\bin\onnxruntime.dll"
    'onnxruntime/capi/onnxruntime_providers_shared.dll'="$deps\bin\onnxruntime_providers_shared.dll"
    'onnxruntime/LICENSE'="$deps\licenses\ONNXRuntime.txt"
    'onnxruntime/ThirdPartyNotices.txt'="$deps\licenses\ONNXRuntime-ThirdPartyNotices.txt"
}
Expand-SelectedFiles 'faster_whisper-1.2.1-py3-none-any.whl' @{
    'faster_whisper/assets/silero_vad_v6.onnx'="$deps\models\silero_vad_v6.onnx"
}
foreach($folder in @('base.en','small.en')){
    Ensure-Directory "$deps\models\$folder"
    foreach($file in @('model.bin','vocabulary.txt','config.json')){
        Copy-Item -LiteralPath "$cache\$folder\$file" -Destination "$deps\models\$folder\$file" -Force
    }
}
$argos=@{}
foreach($name in @('README.md','metadata.json','sentencepiece.model','model/config.json','model/model.bin','model/shared_vocabulary.json')){
    $argos["translate-en_zh-1_9/$name"]="$deps\models\en-zh\$name"
}
Expand-SelectedFiles 'en-zh.argosmodel' $argos
& "$PSScriptRoot\import-libs.ps1" -Deps $deps
cmake -S "$deps\sentencepiece-0.2.1" -B "$deps\spbuild" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSPM_ENABLE_SHARED=OFF -DSPM_ENABLE_TCMALLOC=OFF '-DCMAKE_POLICY_VERSION_MINIMUM=3.5'
if($LASTEXITCODE){throw 'SentencePiece configuration failed'}
cmake --build "$deps\spbuild" --target sentencepiece-static -j 3
if($LASTEXITCODE){throw 'SentencePiece compilation failed'}
