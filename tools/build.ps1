#Requires -Version 7.2
param([switch]$SkipPrepare,[switch]$Installer,[switch]$DesktopTest)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$deps="$root\.deps"
$out="$root\build"
$run="$out\run"
$bundle="$out\YiBan"
. "$PSScriptRoot\dev.ps1"
if(!$SkipPrepare){ & "$PSScriptRoot\prepare.ps1" }
if(!(Test-Path "$deps\spbuild\src\sentencepiece.lib")){throw 'Missing native libraries. Run without -SkipPrepare.'}
$configureArgs=@()
$buildArgs=@()
if($Installer){
    # Release packaging must also work with an older compiler/dependency cache.
    $configureArgs+='--fresh'
    $buildArgs+='--clean-first'
}
$originalOutput=[Console]::OutputEncoding
$originalInput=[Console]::InputEncoding
try{
    # Ninja must see the same localized /showIncludes prefix CMake detected.
    [Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
    [Console]::InputEncoding=[Text.UTF8Encoding]::new($false)
    cmake @configureArgs -S $root -B $out -G Ninja -DCMAKE_BUILD_TYPE=Release "-DDEPS=$deps"
    if($LASTEXITCODE){throw 'CMake configuration failed'}
    cmake --build $out @buildArgs -j 2
    if($LASTEXITCODE){throw 'YiBan compilation failed'}
}finally{
    [Console]::OutputEncoding=$originalOutput
    [Console]::InputEncoding=$originalInput
}
$crt=Join-Path $env:VCToolsRedistDir 'x64\Microsoft.VC143.CRT'
$runtime=@()
foreach($file in @('msvcp140*.dll','vcruntime140*.dll','concrt140.dll')){
    $runtime+=Get-ChildItem "$crt\$file" -File
}
$runtime+=Get-ChildItem "$deps\bin\*.dll" -File
foreach($name in @('Core','Gui','Widgets','Svg','Network')){
    $runtime+=Get-Item "$deps\Qt\bin\Qt6$name.dll"
}
function Copy-Runtime([string]$Target){
    [void][IO.Directory]::CreateDirectory($Target)
    foreach($dll in $runtime){Copy-Item -LiteralPath $dll.FullName -Destination $Target -Force}
    foreach($name in @('platforms\qwindows.dll','imageformats\qico.dll','imageformats\qsvg.dll')){
        if(Test-Path "$deps\Qt\plugins\$name"){
            [void][IO.Directory]::CreateDirectory((Split-Path "$Target\$name"))
            Copy-Item -LiteralPath "$deps\Qt\plugins\$name" -Destination "$Target\$name" -Force
        }
    }
    foreach($folder in @("$root\assets","$deps\models","$root\licenses")){
        Copy-Item -LiteralPath $folder -Destination $Target -Recurse -Force
    }
    if(Test-Path "$root\extension"){
        $extDst="$Target\浏览器插件"
        [void][IO.Directory]::CreateDirectory($extDst)
        Copy-Item "$root\extension\*" $extDst -Recurse -Force
    }
    foreach($opt in @('cuda','llm')){
        if(Test-Path "$deps\$opt"){
            if($opt -eq 'llm'){
                $dst="$Target\llm"
                [void][IO.Directory]::CreateDirectory($dst)
                $keep='^(llama-server|llama\.dll|llama-common\.dll|mtmd\.dll|ggml\.dll|ggml-base\.dll|ggml-vulkan\.dll|libomp\.dll|LICENSE-LLVM-OpenMP|ggml-cpu-(x64|sse42|sandybridge|haswell|alderlake|zen4)\.dll)'
                Get-ChildItem "$deps\llm" -File | Where-Object { $_.Extension -eq '.gguf' -or $_.Name -match $keep } | Copy-Item -Destination $dst -Force
            }else{
                Copy-Item -LiteralPath "$deps\$opt" -Destination $Target -Recurse -Force
            }
        }
    }
    Copy-Item "$deps\licenses\*.txt" "$Target\licenses" -Force
    Copy-Item "$root\LICENSE" "$Target\LICENSE.txt" -Force
    Copy-Item "$root\docs\guide.html" "$Target\快速上手.html" -Force
}
Copy-Runtime $run
ctest --test-dir $out --output-on-failure
if($LASTEXITCODE){throw 'Native tests failed'}
if($DesktopTest){
    & "$run\desktop_tests.exe"
    if($LASTEXITCODE){throw 'Interactive desktop tests failed'}
}
if(Test-Path $bundle){throw 'Please move the existing build\YiBan folder before packaging.'}
Copy-Runtime $bundle
Copy-Item "$run\YiBan.exe" "$bundle\译伴.exe"
Write-Host "Ready $bundle\译伴.exe"
if($Installer){
    $iscc="$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
    if(!(Test-Path $iscc)){$iscc=(Get-Command ISCC.exe).Source}
    & $iscc /Qp "$PSScriptRoot\setup.iss"
    if($LASTEXITCODE){throw 'Inno Setup failed'}
}
