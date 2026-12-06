param(
    [string]$GradleVersion = "9.2.0",
    [switch]$SkipNative,
    [switch]$SkipApk
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA "Android\Sdk" }
$Ndk = if ($env:ANDROID_NDK_HOME) { $env:ANDROID_NDK_HOME } else { Get-ChildItem (Join-Path $Sdk "ndk") -Directory | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName }
$Cmake = Join-Path $Sdk "cmake\3.22.1\bin\cmake.exe"
$Readelf = Join-Path $Ndk "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-readelf.exe"

$NativeBuild = Join-Path $Root "native\build"
$JniLibs = Join-Path $Root "app\src\main\jniLibs\arm64-v8a"
$Stage = Join-Path $Root "dist\stage"
$Version = "0.0.9"
$OutZip = Join-Path $Root "PicoQuestBridge-v$Version.zip"
$OutApk = Join-Path $Root "PicoQuestBridge-v$Version.apk"
$HelperDex = Join-Path $Root "dist\pico_helpers.dex"
$OvrportVersion = if ($env:OVRPORT_VERSION) { $env:OVRPORT_VERSION } else { "3.3.0" }

function Find-OvrportLibs {
    if ($env:OVRPORT_LIBS -and (Test-Path $env:OVRPORT_LIBS)) { return $env:OVRPORT_LIBS }
    foreach ($refroot in @((Join-Path $Root "refs"), (Join-Path $Root "..\_refs"))) {
        foreach ($cand in @(
            (Join-Path $refroot "ovrport-libs\$OvrportVersion\lib\arm64-v8a"),
            (Join-Path $refroot "ovrport-libs\extracted\lib\arm64-v8a")
        )) {
            if (Test-Path $cand) { return (Resolve-Path $cand).Path }
        }
    }
    throw "OVRPort libs not found. Set OVRPORT_LIBS."
}

if (-not $SkipNative) {
    Write-Host "=== [1/4] Building native libraries (arm64-v8a) ==="
    $env:ANDROID_NDK_HOME = $Ndk
    & $Cmake -S (Join-Path $Root "native") -B $NativeBuild -G Ninja `
        "-DCMAKE_TOOLCHAIN_FILE=$Ndk\build\cmake\android.toolchain.cmake" `
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
    & $Cmake --build $NativeBuild -- -j8
    if ($LASTEXITCODE -ne 0) { throw "native build failed" }

    Write-Host "=== [2/4] Undefined symbol check (nm -D -u) ==="
    $llvmNm = Join-Path $Ndk "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe"
    foreach ($lib in @("libzygisk_pico_quest.so", "libpico_vrapi_shim.so")) {
        Write-Host "--- $lib ---"
        & $llvmNm -D -u (Join-Path $NativeBuild $lib) | Select-Object -First 20
    }
}

Write-Host "=== [3/4] Staging OVRPort shims + PicoXR (SONAMEs) and building APK ==="
$ovrportLibs = Find-OvrportLibs
Write-Host "OVRPort libs: $ovrportLibs"

if (Test-Path $JniLibs) { Remove-Item -Recurse -Force $JniLibs }
New-Item -ItemType Directory -Force -Path $JniLibs | Out-Null

$sonameMap = [ordered]@{
    "libopenxr_loader.so"             = "libpqb_ovrport_openxr.so"
    "libopenxr_loader_pico.so"        = "libpqb_openxr_pico.so"
    "libovrplatformloader.so"         = "libpqb_ovrplatform.so"
    "libovrplatformloader_meta.so"    = "libpqb_ovrplatform_meta.so"
    "libovrplatformloader_meta_q1.so" = "libpqb_ovrplatform_meta_q1.so"
    "libpxrplatformloader.so"         = "libpqb_pxrplatform.so"
    "libOVRPlugin.so"                 = "libpqb_ovrplugin.so"
}
$neededMap = @("libopenxr_loader.so=libpqb_ovrport_openxr.so", "libopenxr_loader_pico.so=libpqb_openxr_pico.so", "libovrplatformloader.so=libpqb_ovrplatform.so", "libovrplatformloader_meta.so=libpqb_ovrplatform_meta.so", "libovrplatformloader_meta_q1.so=libpqb_ovrplatform_meta_q1.so", "libpxrplatformloader.so=libpqb_pxrplatform.so", "libvrapi.so=libpico_vrapi_shim.so", "libpxr_api.so=libpqb_pxr_api.so")

foreach ($src in $sonameMap.Keys) {
    $srcPath = Join-Path $ovrportLibs $src
    if (-not (Test-Path $srcPath)) { throw "missing $src in $ovrportLibs" }
    $dest = $sonameMap[$src]
    $destPath = Join-Path $JniLibs $dest
    Copy-Item $srcPath $destPath -Force
    python (Join-Path $Root "tools\patch_soname.py") $destPath $dest @neededMap | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "SONAME patch failed for $destPath" }
}

Copy-Item (Join-Path $NativeBuild "libpico_vrapi_shim.so") (Join-Path $JniLibs "libpico_vrapi_shim.so") -Force
python (Join-Path $Root "tools\patch_soname.py") (Join-Path $JniLibs "libpico_vrapi_shim.so") "libpico_vrapi_shim.so" @neededMap | Out-Null
Copy-Item (Join-Path $Root "native\vrapi_shim\libpxr_api.so") (Join-Path $JniLibs "libpqb_pxr_api.so") -Force
python (Join-Path $Root "tools\patch_soname.py") (Join-Path $JniLibs "libpqb_pxr_api.so") "libpqb_pxr_api.so" | Out-Null
if ($LASTEXITCODE -ne 0) { throw "SONAME patch failed for libpqb_pxr_api.so" }

python (Join-Path $Root "tools\build_helpers.py") (Join-Path $Root "tools\helpers_src") $HelperDex
if ($LASTEXITCODE -ne 0) { throw "helper dex build failed" }

Write-Host "--- SONAME validation ---"
foreach ($f in Get-ChildItem (Join-Path $JniLibs "*.so")) {
    $soname = (& $Readelf -d $f.FullName | Select-String "SONAME") -replace '.*\[|\]', ''
    Write-Host ("{0}: {1}" -f $f.Name, $soname)
}

if (-not $SkipApk) {
    $gradleBat = Get-ChildItem (Join-Path $env:USERPROFILE ".gradle\wrapper\dists\gradle-$GradleVersion-*") -Recurse -Filter "gradle.bat" -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
    if (-not $gradleBat) { throw "gradle $GradleVersion not found in ~/.gradle/wrapper/dists" }
    Push-Location $Root
    try {
        & $gradleBat assembleRelease --offline --console=plain
        if ($LASTEXITCODE -ne 0) { throw "gradle assembleRelease failed" }
    } finally {
        Pop-Location
    }
}

$apkPath = Join-Path $Root "app\build\outputs\apk\release\app-release.apk"
if (-not (Test-Path $apkPath)) { throw "APK not found at $apkPath" }

Write-Host "=== [4/4] Packing Magisk/KernelSU module with /system/lib64 overlay (+ zygisk) ==="
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
if (Test-Path $OutZip) { Remove-Item -Force $OutZip }
New-Item -ItemType Directory -Force -Path (Join-Path $Stage "zygisk") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $Stage "system\lib64") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $Stage "system\framework") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $Stage "system\etc") | Out-Null

Copy-Item (Join-Path $Root "magisk\*") $Stage -Recurse -Force
Copy-Item (Join-Path $NativeBuild "libzygisk_pico_quest.so") (Join-Path $Stage "zygisk\arm64-v8a.so") -Force
Copy-Item $apkPath (Join-Path $Stage "PicoQuestBridge.apk") -Force
Copy-Item $apkPath $OutApk -Force
Copy-Item (Join-Path $JniLibs "*.so") (Join-Path $Stage "system\lib64") -Force
Copy-Item $HelperDex (Join-Path $Stage "system\framework\pico_quest_helpers.dex") -Force

python (Join-Path $Root "tools\make_zip.py") $OutZip $Stage `
    "module.prop" "customize.sh" "post-fs-data.sh" "service.sh" `
    "META-INF" "zygisk" "system" "PicoQuestBridge.apk"
if ($LASTEXITCODE -ne 0) { throw "zip creation failed" }

Write-Host ""
Write-Host "=== Done ==="
Write-Host "  $OutZip"
Write-Host "  $OutApk"
